#include "FileDownloadPolicy.h"
#include "ComponentMetadataCache.h"
#include "QGCCachedFileDownload.h"
#include "QGCFileDownload.h"

#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QSettings>
#include <QtCore/QStandardPaths>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtNetwork/QNetworkDiskCache>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include <functional>

namespace {
class HttpFixture : public QObject
{
public:
    using Handler = std::function<void(QTcpSocket *, const QByteArray &)>;

    explicit HttpFixture(Handler handler)
        : _handler(std::move(handler))
    {
        connect(&_server, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = _server.nextPendingConnection()) {
                socket->setParent(this);
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
                    QByteArray request = socket->property("requestBytes").toByteArray();
                    request += socket->readAll();
                    socket->setProperty("requestBytes", request);
                    if (socket->property("requestHandled").toBool()
                        || !request.contains("\r\n\r\n")) {
                        return;
                    }
                    socket->setProperty("requestHandled", true);
                    ++requestCount;
                    const QList<QByteArray> firstLine = request.left(request.indexOf("\r\n")).split(' ');
                    _handler(socket, firstLine.size() > 1 ? firstLine.at(1) : QByteArray());
                });
            }
        });
        listening = _server.listen(QHostAddress::LocalHost, 0);
        _port = _server.serverPort();
    }

    QString url(const QString &path = QStringLiteral("/metadata.json")) const
    {
        return QStringLiteral("http://127.0.0.1:%1%2").arg(_port).arg(path);
    }

    void closeListener() { _server.close(); }

    static void respond(QTcpSocket *socket, int status, const QByteArray &body,
                        const QByteArray &extraHeaders = {})
    {
        socket->write("HTTP/1.1 " + QByteArray::number(status) + " Test\r\n"
                      "Content-Length: " + QByteArray::number(body.size()) + "\r\n"
                      "Connection: close\r\n" + extraHeaders + "\r\n" + body);
        socket->disconnectFromHost();
    }

    bool listening = false;
    int requestCount = 0;

private:
    QTcpServer _server;
    quint16 _port = 0;
    Handler _handler;
};

QList<QPair<QNetworkRequest::Attribute, QVariant>> deadline(int milliseconds)
{
    return {{CustomFileDownloadPolicy::totalTimeoutAttribute, milliseconds}};
}

QString uniquePath()
{
    return QStringLiteral("/qgc-download-test-%1.json")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
}

QByteArray readDownloadedFile(const QList<QVariant> &completion)
{
    QFile file(completion.at(1).toString());
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray result = file.readAll();
    file.close();
    file.remove();
    return result;
}
}

class FileDownloadRecoveryTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // These tests exercise only local sockets, independently of a host VPN.
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        QVERIFY(!ComponentMetadataRefreshController::instance()->pending());
        QCoreApplication::setOrganizationName(QStringLiteral("QGCMetadataCacheTest"));
        QCoreApplication::setApplicationName(QUuid::createUuid().toString(QUuid::WithoutBraces));
        QStandardPaths::setTestModeEnabled(true);
    }

    void init()
    {
        ComponentMetadataRefreshController::instance()->setPending(false);
    }

    void cleanupTestCase()
    {
        QSettings settings;
        settings.clear();
        settings.sync();
        QFile::remove(QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
            .filePath(QStringLiteral("QGCComponentMetadataRefresh")));
    }

    void successAndImmediateNextRequest()
    {
        HttpFixture server([](QTcpSocket *socket, const QByteArray &path) {
            HttpFixture::respond(socket, 200, path);
        });
        QVERIFY(server.listening);
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        const QString firstPath = uniquePath();
        const QString secondPath = uniquePath();
        const QString first = server.url(firstPath);
        const QString second = server.url(secondPath);
        bool nextStarted = false;
        connect(&downloader, &QGCFileDownload::downloadComplete, this,
                [&](const QString &remote, const QString &, const QString &error) {
            if (remote == first && error.isEmpty()) {
                nextStarted = downloader.download(second, deadline(1000));
            }
        });
        QVERIFY(downloader.download(first, deadline(1000)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 2, 3000);
        QVERIFY(nextStarted);
        QCOMPARE(completed.at(0).at(0).toString(), first);
        QCOMPARE(completed.at(1).at(0).toString(), second);
        QVERIFY(completed.at(0).at(2).toString().isEmpty());
        QVERIFY(completed.at(1).at(2).toString().isEmpty());
        QCOMPARE(readDownloadedFile(completed.at(0)), firstPath.toUtf8());
        QCOMPARE(readDownloadedFile(completed.at(1)), secondPath.toUtf8());
        QTest::qWait(100);
        QCOMPARE(completed.count(), 2);
    }

    void connectedWithoutResponseHasTotalDeadline()
    {
        HttpFixture server([](QTcpSocket *, const QByteArray &) {});
        QVERIFY(server.listening);
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        QElapsedTimer elapsed;
        elapsed.start();
        const QString url = server.url();
        QVERIFY(downloader.download(url, deadline(180)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
        QCOMPARE(server.requestCount, 1);
        QVERIFY(elapsed.elapsed() < 3000);
        QCOMPARE(completed.first().at(0).toString(), url);
        QVERIFY(!completed.first().at(2).toString().isEmpty());
        QTest::qWait(100);
        QCOMPARE(completed.count(), 1);
    }

    void continuousDataDoesNotExtendTotalDeadline()
    {
        int writes = 0;
        HttpFixture server([this, &writes](QTcpSocket *socket, const QByteArray &) {
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: 100000\r\n\r\nx");
            auto *timer = new QTimer(socket);
            QObject::connect(timer, &QTimer::timeout, socket, [socket, &writes]() {
                socket->write("x");
                ++writes;
            });
            timer->start(20);
        });
        QVERIFY(server.listening);
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        QElapsedTimer elapsed;
        elapsed.start();
        QVERIFY(downloader.download(server.url(), deadline(300)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
        QVERIFY(writes >= 3);
        QVERIFY(elapsed.elapsed() < 3000);
        QVERIFY(!completed.first().at(2).toString().isEmpty());
        QTest::qWait(100);
        QCOMPARE(completed.count(), 1);
    }

    void httpFailureCompletesExactlyOnce_data()
    {
        QTest::addColumn<int>("status");
        QTest::newRow("not-found") << 404;
        QTest::newRow("redirect-without-location") << 302;
        QTest::newRow("not-modified-without-cache") << 304;
        QTest::newRow("server-error") << 503;
    }

    void httpFailureCompletesExactlyOnce()
    {
        QFETCH(int, status);
        HttpFixture server([status](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, status, {});
        });
        QVERIFY(server.listening);
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        const QString url = server.url();
        QVERIFY(downloader.download(url, deadline(1000)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
        QCOMPARE(completed.first().at(0).toString(), url);
        QVERIFY(!completed.first().at(2).toString().isEmpty());
        QTest::qWait(100);
        QCOMPARE(completed.count(), 1);
    }

    void relativeRedirectKeepsOriginalUrl()
    {
        const QString finalPath = uniquePath();
        HttpFixture server([finalPath](QTcpSocket *socket, const QByteArray &path) {
            if (path == "/start") {
                HttpFixture::respond(socket, 302, {}, "Location: " + finalPath.toUtf8() + "\r\n");
            } else {
                HttpFixture::respond(socket, 200, "redirected-body");
            }
        });
        QVERIFY(server.listening);
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        const QString original = server.url(QStringLiteral("/start"));
        QVERIFY(downloader.download(original, deadline(1000)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
        QCOMPARE(server.requestCount, 2);
        QCOMPARE(completed.first().at(0).toString(), original);
        QVERIFY(completed.first().at(2).toString().isEmpty());
        QCOMPARE(readDownloadedFile(completed.first()), QByteArray("redirected-body"));
    }

    void redirectChainCannotRestartTotalDeadline()
    {
        HttpFixture server([](QTcpSocket *socket, const QByteArray &) {
            QTimer::singleShot(80, socket, [socket]() {
                HttpFixture::respond(socket, 302, {}, "Location: /again\r\n");
            });
        });
        QVERIFY(server.listening);
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        QElapsedTimer elapsed;
        elapsed.start();
        QVERIFY(downloader.download(server.url(), deadline(260)));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
        QVERIFY(server.requestCount >= 2);
        QVERIFY(server.requestCount < 10);
        QVERIFY(elapsed.elapsed() < 1000);
        QVERIFY(!completed.first().at(2).toString().isEmpty());
    }

    void expiredCacheFallsBackWithoutAnotherNetworkRequest()
    {
        bool fail = false;
        HttpFixture server([&fail](QTcpSocket *socket, const QByteArray &) {
            if (fail) {
                HttpFixture::respond(socket, 503, {});
            } else {
                HttpFixture::respond(socket, 200, "cached-metadata",
                                     "Cache-Control: public, max-age=3600\r\n");
            }
        });
        QVERIFY(server.listening);
        QTemporaryDir cacheDirectory;
        QVERIFY(cacheDirectory.isValid());
        QGCCachedFileDownload downloader(cacheDirectory.path());
        QSignalSpy completed(&downloader, &QGCCachedFileDownload::downloadComplete);
        const QString url = server.url(uniquePath());
        QVERIFY(downloader.download(url, 3600));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
        QVERIFY(completed.first().at(2).toString().isEmpty());
        QCOMPARE(readDownloadedFile(completed.first()), QByteArray("cached-metadata"));
        QNetworkDiskCache *cache = downloader.findChild<QNetworkDiskCache *>();
        QVERIFY(cache);
        QVERIFY(cache->metaData(QUrl(url)).isValid());
        fail = true;
        // Negative maximum age expires the application timestamp immediately.
        QVERIFY(downloader.download(url, -1));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 2, 3000);
        QCOMPARE(completed.last().at(0).toString(), url);
        QVERIFY2(completed.last().at(2).toString().isEmpty(),
                 qPrintable(completed.last().at(2).toString()));
        QCOMPARE(readDownloadedFile(completed.last()), QByteArray("cached-metadata"));
        QCOMPARE(server.requestCount, 2);
        QTest::qWait(100);
        QCOMPARE(completed.count(), 2);
    }

    void localFileStillDownloads()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString source = directory.path() + uniquePath();
        QFile file(source);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("local-metadata"), qint64(14));
        file.close();
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        QVERIFY(downloader.download(source));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
        QVERIFY(completed.first().at(2).toString().isEmpty());
        QCOMPARE(readDownloadedFile(completed.first()), QByteArray("local-metadata"));
    }

    void resourceFileStillDownloads()
    {
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        const QString resource = QStringLiteral(":/download-tests/qgc-recovery-test-resource.json");
        QFile expected(resource);
        QVERIFY(expected.open(QIODevice::ReadOnly));
        const QByteArray bytes = expected.readAll();
        QVERIFY(downloader.download(resource));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 3000);
        QCOMPARE(completed.first().at(0).toString(), resource);
        QVERIFY2(completed.first().at(2).toString().isEmpty(),
                 qPrintable(completed.first().at(2).toString()));
        QCOMPARE(readDownloadedFile(completed.first()), bytes);
    }

    void persistentResourcesSurviveRecreationAndIgnoreHttpExpiry()
    {
        HttpFixture server([](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, "{\"event\":1}", "Cache-Control: no-store\r\n");
        });
        QVERIFY(server.listening);
        QTemporaryDir directory;
        const QString url = server.url();
        const QString scope = QStringLiteral("events:crc1:zh_CN:index1");
        {
            QGCCachedFileDownload downloader(directory.path() + "/http");
            ComponentMetadataCache::setContext(&downloader, scope);
            QSignalSpy spy(&downloader, &QGCCachedFileDownload::downloadComplete);
            QVERIFY(downloader.download(url, 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QVERIFY(spy.first().at(2).toString().isEmpty());
            QCOMPARE(readDownloadedFile(spy.first()), QByteArray("{\"event\":1}"));
        }
        server.closeListener();
        QGCCachedFileDownload next(directory.path() + "/http");
        ComponentMetadataCache::setContext(&next, scope);
        QSignalSpy spy(&next, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(next.download(url, -999999));
        QCOMPARE(spy.count(), 0); // Cache hits retain the asynchronous API.
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
        QVERIFY(spy.first().at(2).toString().isEmpty());
        QCOMPARE(readDownloadedFile(spy.first()), QByteArray("{\"event\":1}"));
        QCOMPARE(server.requestCount, 1);
    }

    void resourceScopesAndUrlsAreIndependent()
    {
        HttpFixture server([](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, "{\"event\":1}", "Cache-Control: no-store\r\n");
        });
        QVERIFY(server.listening);
        QTemporaryDir directory;
        QGCCachedFileDownload downloader(directory.path() + "/http");
        QSignalSpy spy(&downloader, &QGCCachedFileDownload::downloadComplete);
        const QStringList scopes {"events:crc1:zh_CN:index1", "events:crc2:zh_CN:index1",
                                  "events:crc1:en_US:index1", "events:crc1:zh_CN:index2"};
        for (const QString &scope : scopes) {
            ComponentMetadataCache::setContext(&downloader, scope);
            const int expected = spy.count() + 1;
            QVERIFY(downloader.download(server.url(), 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), expected, 3000);
            QVERIFY(spy.last().at(2).toString().isEmpty());
            readDownloadedFile(spy.last());
        }
        QCOMPARE(server.requestCount, scopes.size());
        ComponentMetadataCache::setContext(&downloader, scopes.first());
        QVERIFY(downloader.download(server.url("/new-language.json"), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 5, 3000);
        readDownloadedFile(spy.last());
        QCOMPARE(server.requestCount, 5);
        QVERIFY(downloader.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 6, 3000);
        readDownloadedFile(spy.last());
        QCOMPARE(server.requestCount, 5);
    }

    void explicitRefreshStartsNextSessionAndRetainsMatchingFallback()
    {
        bool fail = false;
        HttpFixture server([&fail](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, fail ? 503 : 200, fail ? QByteArray() : QByteArray("{\"old\":1}"),
                                 "Cache-Control: no-store\r\n");
        });
        QVERIFY(server.listening);
        QTemporaryDir directory;
        const QString scope = QStringLiteral("events:crc1:zh_CN:index1");
        QGCCachedFileDownload existing(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&existing));
        ComponentMetadataCache::setContext(&existing, scope);
        QSignalSpy existingSpy(&existing, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(existing.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(existingSpy.count(), 1, 3000);
        readDownloadedFile(existingSpy.last());
        ComponentMetadataRefreshController::instance()->setPending(true);
        fail = true;
        QVERIFY(existing.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(existingSpy.count(), 2, 3000);
        QCOMPARE(readDownloadedFile(existingSpy.last()), QByteArray("{\"old\":1}"));
        QCOMPARE(server.requestCount, 1);
        {
            QGCCachedFileDownload next(directory.path() + "/http");
            QVERIFY(ComponentMetadataCache::beginVehicleSession(&next));
            ComponentMetadataCache::setContext(&next, scope);
            QSignalSpy spy(&next, &QGCCachedFileDownload::downloadComplete);
            QVERIFY(next.download(server.url(), 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QVERIFY(spy.last().at(2).toString().isEmpty());
            QCOMPARE(readDownloadedFile(spy.last()), QByteArray("{\"old\":1}"));
            QCOMPARE(server.requestCount, 2);
        }
        QGCCachedFileDownload again(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&again));
        ComponentMetadataCache::setContext(&again, scope);
        QSignalSpy spy(&again, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(again.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
        QCOMPARE(readDownloadedFile(spy.last()), QByteArray("{\"old\":1}"));
        QCOMPARE(server.requestCount, 2); // Failed explicit refresh was consumed.
        ComponentMetadataCache::setContext(&again, QStringLiteral("events:crc2:zh_CN:index1"));
        QVERIFY(again.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 3000);
        QVERIFY(!spy.last().at(2).toString().isEmpty());
        QVERIFY(spy.last().at(1).toString().isEmpty());
        QCOMPARE(server.requestCount, 3); // Never fall back to another firmware.
    }

    void successfulRefreshReplacesPersistentResource()
    {
        QByteArray body("{\"version\":1}");
        HttpFixture server([&body](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, body, "Cache-Control: no-store\r\n");
        });
        QVERIFY(server.listening);
        QTemporaryDir directory;
        const QString scope = QStringLiteral("events:crc1:zh_CN:index1");
        {
            QGCCachedFileDownload first(directory.path() + "/http");
            QVERIFY(ComponentMetadataCache::beginVehicleSession(&first));
            ComponentMetadataCache::setContext(&first, scope);
            QSignalSpy spy(&first, &QGCCachedFileDownload::downloadComplete);
            QVERIFY(first.download(server.url(), 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QCOMPARE(readDownloadedFile(spy.last()), body);
        }
        ComponentMetadataRefreshController::instance()->setPending(true);
        body = "{\"version\":2}";
        {
            QGCCachedFileDownload next(directory.path() + "/http");
            QVERIFY(ComponentMetadataCache::beginVehicleSession(&next));
            ComponentMetadataCache::setContext(&next, scope);
            QSignalSpy spy(&next, &QGCCachedFileDownload::downloadComplete);
            QVERIFY(next.download(server.url(), 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QCOMPARE(readDownloadedFile(spy.last()), body);
        }
        server.closeListener();
        QGCCachedFileDownload last(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&last));
        ComponentMetadataCache::setContext(&last, scope);
        QSignalSpy spy(&last, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(last.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
        QCOMPARE(readDownloadedFile(spy.last()), body);
        QCOMPARE(server.requestCount, 2);
    }

    void corruptedPersistentEntryIsFetchedAgain()
    {
        HttpFixture server([](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, "{\"valid\":1}");
        });
        QVERIFY(server.listening);
        QTemporaryDir directory;
        QGCCachedFileDownload downloader(directory.path() + "/http");
        ComponentMetadataCache::setContext(&downloader, QStringLiteral("events:crc1:zh_CN:index1"));
        QSignalSpy spy(&downloader, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(downloader.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
        readDownloadedFile(spy.last());
        QDir entries(directory.path() + "/http-resources-v1");
        const QStringList files = entries.entryList({"*.json"}, QDir::Files);
        QCOMPARE(files.size(), 1);
        QFile broken(entries.filePath(files.first()));
        QVERIFY(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
        broken.write("broken cache");
        broken.close();
        QVERIFY(downloader.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 3000);
        QCOMPARE(readDownloadedFile(spy.last()), QByteArray("{\"valid\":1}"));
        QCOMPARE(server.requestCount, 2);
    }

    void oldSessionUsesNewGenerationWithoutDowngradingIt()
    {
        QByteArray body("{\"version\":1}");
        HttpFixture server([&body](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, body, "Cache-Control: no-store\r\n");
        });
        QTemporaryDir directory;
        const QString scope("events:crc1:zh_CN:index1");
        QGCCachedFileDownload old(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&old));
        ComponentMetadataCache::setContext(&old, scope);
        QSignalSpy oldSpy(&old, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(old.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(oldSpy.count(), 1, 3000);
        readDownloadedFile(oldSpy.last());
        ComponentMetadataRefreshController::instance()->setPending(true);
        body = "{\"version\":2}";
        QGCCachedFileDownload newer(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&newer));
        ComponentMetadataCache::setContext(&newer, scope);
        QSignalSpy spy(&newer, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(newer.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
        QCOMPARE(readDownloadedFile(spy.last()), body);
        QVERIFY(old.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(oldSpy.count(), 2, 3000);
        QCOMPARE(readDownloadedFile(oldSpy.last()), body);
        QCOMPARE(server.requestCount, 2);
        QSettings().clear();
        ComponentMetadataRefreshController::instance()->setPending(true);
        QGCCachedFileDownload afterSettingsReset(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&afterSettingsReset));
        ComponentMetadataCache::setContext(&afterSettingsReset, scope);
        QSignalSpy afterSpy(&afterSettingsReset, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(afterSettingsReset.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(afterSpy.count(), 1, 3000);
        readDownloadedFile(afterSpy.last());
        QCOMPARE(server.requestCount, 3);
    }

    void invalidResourcesAreNotPersisted_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("path");
        QTest::addColumn<bool>("index");
        QTest::newRow("html-index") << QByteArray("<html>error</html>") << QString("/index.json") << true;
        QTest::newRow("json-error-index") << QByteArray("{\"error\":\"unavailable\"}") << QString("/index.json") << true;
        QTest::newRow("wrong-role-ts-index") << QByteArray("<TS><context><name>a</name><message><translation>b</translation></message></context></TS>") << QString("/index.json") << true;
        QTest::newRow("empty-ts") << QByteArray("<TS/>") << QString("/language.ts") << false;
        QTest::newRow("cross-context-ts") << QByteArray("<TS><context><name>a</name></context><context><message><translation>b</translation></message></context></TS>") << QString("/language.ts") << false;
        QTest::newRow("bad-xz") << QByteArray("corrupt-compressed-data") << QString("/language.ts.xz") << false;
    }

    void invalidResourcesAreNotPersisted()
    {
        QFETCH(QByteArray, body);
        QFETCH(QString, path);
        QFETCH(bool, index);
        HttpFixture server([&body](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, body, "Cache-Control: no-store\r\n");
        });
        QTemporaryDir directory;
        QGCCachedFileDownload downloader(directory.path() + "/http");
        ComponentMetadataCache::setContext(&downloader, QString::fromUtf8(QJsonDocument(QJsonObject {
            {"translationUri", index ? server.url(path) : server.url("/index.json")}, {"locale", "zh_CN"}
        }).toJson(QJsonDocument::Compact)));
        QSignalSpy spy(&downloader, &QGCCachedFileDownload::downloadComplete);
        for (int i = 1; i <= 2; ++i) {
            QVERIFY(downloader.download(server.url(path), 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), i, 3000);
            QVERIFY(!spy.last().at(2).toString().isEmpty());
            QVERIFY(spy.last().at(1).toString().isEmpty());
        }
        QCOMPARE(server.requestCount, 2);
    }

    void redirectedCompressedLanguageRetainsFormatOffline()
    {
        const QByteArray compressed = QByteArray::fromBase64("/Td6WFoAAATm1rRGAgAhARYAAAB0L+Wj4ABdAENdAB4VBmPg98elcPqqQXfydbCI/12hHF1aXDDCWd0DI6famQBe58xUXDaeJVO4Yc4Ag0UkmuRVtf2lkqpHdeAAGW3Bg+AAAChluAXz4pluAAFfXkOIdpEftvN9AQAAAAAEWVo=");
        HttpFixture server([&compressed](QTcpSocket *socket, const QByteArray &path) {
            if (path == "/language") {
                HttpFixture::respond(socket, 302, {}, "Location: /zh_CN.ts.xz\r\n");
            } else {
                HttpFixture::respond(socket, 200, compressed, "Cache-Control: no-store\r\n");
            }
        });
        QTemporaryDir directory;
        const QString scope = QString::fromUtf8(QJsonDocument(QJsonObject {
            {"translationUri", server.url("/index.json")}, {"locale", "zh_CN"}
        }).toJson(QJsonDocument::Compact));
        {
            QGCCachedFileDownload downloader(directory.path() + "/http");
            ComponentMetadataCache::setContext(&downloader, scope);
            QSignalSpy spy(&downloader, &QGCCachedFileDownload::downloadComplete);
            QVERIFY(downloader.download(server.url("/language"), 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QVERIFY2(spy.last().at(2).toString().isEmpty(), qPrintable(spy.last().at(2).toString()));
            QCOMPARE(readDownloadedFile(spy.last()), compressed);
        }
        server.closeListener();
        QGCCachedFileDownload next(directory.path() + "/http");
        ComponentMetadataCache::setContext(&next, scope);
        QSignalSpy spy(&next, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(next.download(server.url("/language"), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
        QVERIFY(spy.last().at(2).toString().isEmpty());
        QVERIFY(spy.last().at(1).toString().endsWith(".xz"));
        QCOMPARE(readDownloadedFile(spy.last()), compressed);
        QCOMPARE(server.requestCount, 2);
    }

    void invalidIndexRefreshRetainsPreviousIndexAndBomTsIsAccepted()
    {
        QByteArray body;
        HttpFixture server([&body](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, body, "Cache-Control: no-store\r\n");
        });
        QTemporaryDir directory;
        const QString scope = QString::fromUtf8(QJsonDocument(QJsonObject {
            {"translationUri", server.url("/index.json")}, {"locale", "zh_CN"}
        }).toJson(QJsonDocument::Compact));
        body = QJsonDocument(QJsonObject {{"zh_CN", QJsonObject {{"url", server.url("/language.ts")}}}}).toJson();
        const QByteArray oldIndex = body;
        {
            QGCCachedFileDownload first(directory.path() + "/http");
            QVERIFY(ComponentMetadataCache::beginVehicleSession(&first));
            ComponentMetadataCache::setContext(&first, scope);
            QSignalSpy spy(&first, &QGCCachedFileDownload::downloadComplete);
            QVERIFY(first.download(server.url("/index.json"), 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QCOMPARE(readDownloadedFile(spy.last()), oldIndex);
        }
        ComponentMetadataRefreshController::instance()->setPending(true);
        body = "{\"error\":\"not an index\"}";
        QGCCachedFileDownload next(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&next));
        ComponentMetadataCache::setContext(&next, scope);
        QSignalSpy spy(&next, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(next.download(server.url("/index.json"), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
        QVERIFY(spy.last().at(2).toString().isEmpty());
        QCOMPARE(readDownloadedFile(spy.last()), oldIndex);
        body = QByteArray::fromHex("efbbbf") + "<TS><context><name>a</name><message><translation>b</translation></message></context></TS>";
        QVERIFY(next.download(server.url("/language.ts"), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 3000);
        QVERIFY(spy.last().at(2).toString().isEmpty());
        QCOMPARE(readDownloadedFile(spy.last()), body);
    }

    void changedCrcCannotFallbackToUrlOnlyHttpCache()
    {
        bool fail = false;
        HttpFixture server([&fail](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, fail ? 503 : 200, fail ? QByteArray() : QByteArray("old-firmware"),
                                 "Cache-Control: public, max-age=3600\r\n");
        });
        QVERIFY(server.listening);
        QTemporaryDir directory;
        QGCCachedFileDownload downloader(directory.path());
        QSignalSpy spy(&downloader, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(downloader.download(server.url(), 3600));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
        QCOMPARE(readDownloadedFile(spy.last()), QByteArray("old-firmware"));
        fail = true;
        // Manager passes max age 0 when a new CRC misses the native CRC cache.
        QVERIFY(downloader.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 3000);
        QVERIFY(!spy.last().at(2).toString().isEmpty());
        QVERIFY(spy.last().at(1).toString().isEmpty());
        QCOMPARE(server.requestCount, 2);
    }

    void compressedIndexUsesDistinctReadableTemporaryFiles()
    {
        const QByteArray compressed = QByteArray::fromBase64("/Td6WFoAAATm1rRGAgAhARYAAAB0L+WjAQAseyJ6aF9DTiI6eyJ1cmwiOiJodHRwOi8vMTI3LjAuMC4xL3poX0NOLnRzIn19AAAAAPhVapN+P3dgAAFFLR5SV+gftvN9AQAAAAAEWVo=");
        HttpFixture server([&compressed](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, compressed, "Cache-Control: no-store\r\n");
        });
        QTemporaryDir directory;
        QGCCachedFileDownload downloader(directory.path() + "/http");
        const QString url = server.url("/index.json.xz");
        ComponentMetadataCache::setContext(&downloader, QString::fromUtf8(QJsonDocument(QJsonObject {
            {"translationUri", url}, {"locale", "zh_CN"}
        }).toJson(QJsonDocument::Compact)));
        QSignalSpy spy(&downloader, &QGCCachedFileDownload::downloadComplete);
        QString previous;
        for (int i = 1; i <= 2; ++i) {
            QVERIFY(downloader.download(url, 0));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), i, 3000);
            QVERIFY2(spy.last().at(2).toString().isEmpty(), qPrintable(spy.last().at(2).toString()));
            const QString source = spy.last().at(1).toString();
            const QString decoded = ComponentMetadataCache::decompressTranslationIndex(source);
            QVERIFY(!decoded.isEmpty());
            QVERIFY(decoded != previous);
            QFile file(decoded);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(QJsonDocument::fromJson(file.readAll()).object().value("zh_CN").toObject()
                         .value("url").toString(), QString("http://127.0.0.1/zh_CN.ts"));
            file.close();
            QVERIFY(file.remove());
            QFile::remove(source);
            previous = decoded;
            server.closeListener();
        }
        QCOMPARE(server.requestCount, 1);
    }

    void pendingRefreshIsCancelledOrConsumedOnlyByNextVehicleSession()
    {
        QByteArray body("{\"version\":1}");
        HttpFixture server([&body](QTcpSocket *socket, const QByteArray &) {
            HttpFixture::respond(socket, 200, body, "Cache-Control: no-store\r\n");
        });
        QVERIFY(server.listening);
        QTemporaryDir directory;
        const QString scope("events:crc1:zh_CN:index1");
        auto *controller = ComponentMetadataRefreshController::instance();
        QSignalSpy changed(controller, &ComponentMetadataRefreshController::pendingChanged);
        QVERIFY(!controller->pending());
        QGCCachedFileDownload existing(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&existing));
        ComponentMetadataCache::setContext(&existing, scope);
        QSignalSpy oldSpy(&existing, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(existing.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(oldSpy.count(), 1, 3000);
        QCOMPARE(readDownloadedFile(oldSpy.last()), body);

        // Both objects exist before the request; construction is not a connection.
        QGCCachedFileDownload ordinary(directory.path() + "/http");
        QGCCachedFileDownload nextVehicle(directory.path() + "/http");
        ComponentMetadataCache::setContext(&ordinary, scope);
        ComponentMetadataCache::setContext(&nextVehicle, scope);
        controller->setPending(true);
        controller->setPending(true);
        QCOMPARE(changed.count(), 1);
        QSignalSpy ordinarySpy(&ordinary, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(ordinary.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(ordinarySpy.count(), 1, 3000);
        QCOMPARE(readDownloadedFile(ordinarySpy.last()), body);
        QCOMPARE(server.requestCount, 1);
        QVERIFY(controller->pending());
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&existing));
        QVERIFY(controller->pending()); // An already initialized vehicle cannot consume it.

        body = "{\"version\":2}";
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&nextVehicle));
        QVERIFY(!controller->pending());
        QCOMPARE(changed.count(), 2);
        QSignalSpy nextSpy(&nextVehicle, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(nextVehicle.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(nextSpy.count(), 1, 3000);
        QCOMPARE(readDownloadedFile(nextSpy.last()), body);
        QCOMPARE(server.requestCount, 2); // begin refreshed the earlier constructor snapshot.

        controller->setPending(true);
        controller->setPending(false);
        QCOMPARE(changed.count(), 4);
        QGCCachedFileDownload afterCancellation(directory.path() + "/http");
        QVERIFY(ComponentMetadataCache::beginVehicleSession(&afterCancellation));
        ComponentMetadataCache::setContext(&afterCancellation, scope);
        QSignalSpy cancelSpy(&afterCancellation, &QGCCachedFileDownload::downloadComplete);
        QVERIFY(afterCancellation.download(server.url(), 0));
        QTRY_COMPARE_WITH_TIMEOUT(cancelSpy.count(), 1, 3000);
        QCOMPARE(readDownloadedFile(cancelSpy.last()), body);
        QCOMPARE(server.requestCount, 2);
    }

    void unsuccessfulRefreshPersistenceKeepsPendingEnabled()
    {
        const QString markerPath = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
            .filePath(QStringLiteral("QGCComponentMetadataRefresh"));
        QFile marker(markerPath);
        const bool existed = marker.open(QIODevice::ReadOnly);
        const QByteArray previous = existed ? marker.readAll() : QByteArray();
        marker.close();
        if (existed) QVERIFY(marker.remove());
        QVERIFY(QDir().mkpath(markerPath)); // Force the atomic file commit to fail.
        QTemporaryDir directory;
        QGCCachedFileDownload downloader(directory.path() + "/http");
        auto *controller = ComponentMetadataRefreshController::instance();
        controller->setPending(true);
        QSignalSpy changed(controller, &ComponentMetadataRefreshController::pendingChanged);
        const bool started = ComponentMetadataCache::beginVehicleSession(&downloader);
        const bool remainedPending = controller->pending();
        QVERIFY(QDir().rmdir(markerPath));
        if (existed) {
            QVERIFY(marker.open(QIODevice::WriteOnly));
            QCOMPARE(marker.write(previous), qint64(previous.size()));
            marker.close();
        }
        QVERIFY(!started);
        QVERIFY(remainedPending);
        QCOMPARE(changed.count(), 0);
    }

    void genericDownloadHasIdleTimeout()
    {
        HttpFixture server([](QTcpSocket *, const QByteArray &) {});
        QVERIFY(server.listening);
        QGCFileDownload downloader;
        QSignalSpy completed(&downloader, &QGCFileDownload::downloadComplete);
        QElapsedTimer elapsed;
        elapsed.start();
        QVERIFY(downloader.download(server.url()));
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1,
                                 CustomFileDownloadPolicy::networkIdleTimeoutMs + 5000);
        QVERIFY(elapsed.elapsed() >= CustomFileDownloadPolicy::networkIdleTimeoutMs - 2000);
        QVERIFY(!completed.first().at(2).toString().isEmpty());
        QTest::qWait(100);
        QCOMPARE(completed.count(), 1);
    }
};

QTEST_GUILESS_MAIN(FileDownloadRecoveryTest)
#include "FileDownloadRecoveryTest.moc"
