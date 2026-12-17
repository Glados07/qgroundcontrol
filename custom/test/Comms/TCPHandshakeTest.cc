#include "TCPLink.h"

#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <QtTest/QtTest>

class TCPHandshakeTest : public QObject
{
    Q_OBJECT

private slots:
    void loopback_data()
    {
        QTest::addColumn<bool>("cellular");
        QTest::newRow("native") << false;
        QTest::newRow("cellular") << true;
    }

    void loopback()
    {
        QFETCH(bool, cellular);
        QTcpServer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost));
        TCPConfiguration config(QStringLiteral("loopback"));
        config.setHost(QStringLiteral("127.0.0.1"));
        config.setPort(peer.serverPort());
        if (cellular) {
            config.setProperty("customConnectTimeoutMs", 5000);
        }
        TCPWorker worker(&config);
        worker.setupSocket();
        QSignalSpy connected(&worker, &TCPWorker::connected);
        QSignalSpy disconnected(&worker, &TCPWorker::disconnected);
        QSignalSpy errors(&worker, &TCPWorker::errorOccurred);
        worker.connectToHost();
        if (!cellular) {
            QVERIFY(worker.isConnected());
        }
        QTRY_COMPARE(connected.size(), 1);
        QTRY_VERIFY(peer.hasPendingConnections());
        if (cellular) {
            auto *timer = worker.findChild<QTimer*>();
            QVERIFY(timer && !timer->isActive());
            QCOMPARE(timer->interval(), 5000);
        }
        auto *socket = peer.nextPendingConnection();
        worker.writeData("hello");
        QTRY_COMPARE(socket->bytesAvailable(), qint64(5));
        QCOMPARE(socket->readAll(), QByteArray("hello"));
        QSignalSpy received(&worker, &TCPWorker::dataReceived);
        QCOMPARE(socket->write("x"), qint64(1));
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.first().first().toByteArray(), QByteArray("x"));
        worker.disconnectFromHost();
        QTRY_COMPARE(disconnected.size(), 1);
        worker.disconnectFromHost();
        QCOMPARE(disconnected.size(), 1);
        QVERIFY(errors.isEmpty());
    }

    void refusedConnection()
    {
        QTcpServer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost));
        TCPConfiguration config(QStringLiteral("refused"));
        config.setHost(QStringLiteral("127.0.0.1"));
        config.setPort(peer.serverPort());
        config.setProperty("customConnectTimeoutMs", 5000);
        peer.close();
        TCPWorker worker(&config);
        worker.setupSocket();
        QSignalSpy disconnected(&worker, &TCPWorker::disconnected);
        QSignalSpy errors(&worker, &TCPWorker::errorOccurred);
        worker.connectToHost();
        QTRY_COMPARE(disconnected.size(), 1);
        worker.disconnectFromHost();
        QCOMPARE(errors.size(), 1);
        QCOMPARE(disconnected.size(), 1);
        QVERIFY(!worker.isConnected());
    }

    void pendingHandshake_data()
    {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("cancel") << true;
        QTest::newRow("timeout") << false;
    }

    void pendingHandshake()
    {
        QFETCH(bool, cancel);
        QTcpServer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost));
        TCPConfiguration config(QStringLiteral("pending"));
        config.setHost(QStringLiteral("127.0.0.1"));
        config.setPort(peer.serverPort());
        config.setProperty("customConnectTimeoutMs", 50);
        TCPWorker worker(&config);
        worker.setupSocket();
        QSignalSpy connected(&worker, &TCPWorker::connected);
        QSignalSpy disconnected(&worker, &TCPWorker::disconnected);
        QSignalSpy errors(&worker, &TCPWorker::errorOccurred);
        // Hold the socket's connected notification so the deadline is deterministic on loopback.
        auto *socket = worker.findChild<QTcpSocket*>();
        QVERIFY(socket);
        {
            const QSignalBlocker blocker(socket);
            worker.connectToHost();
            if (cancel) {
                worker.disconnectFromHost();
                QCOMPARE(disconnected.size(), 1);
            }
            QTRY_COMPARE(disconnected.size(), 1);
        }
        QTest::qWait(100);
        worker.disconnectFromHost();
        QCOMPARE(socket->state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(disconnected.size(), 1);
        QCOMPARE(errors.size(), cancel ? 0 : 1);
        QVERIFY(connected.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TCPHandshakeTest)
#include "TCPHandshakeTest.moc"
