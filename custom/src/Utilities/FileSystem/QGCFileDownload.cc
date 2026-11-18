/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#include "QGCFileDownload.h"
#include "QGCLoggingCategory.h"
#include "FileDownloadPolicy.h"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QSslSocket>

QGC_LOGGING_CATEGORY(QGCFileDownloadLog, "qgc.utilities.qgcfiledownload");

namespace {
constexpr const char* originalUrlProperty = "qgcOriginalDownloadUrl";
constexpr const char* timeoutErrorProperty = "qgcDownloadTimeoutError";
}

QGCFileDownload::QGCFileDownload(QObject *parent)
    : QObject(parent)
    , _networkManager(new QNetworkAccessManager(this))
{
}

QGCFileDownload::~QGCFileDownload() = default;

void QGCFileDownload::setCache(QAbstractNetworkCache *cache)
{
    _networkManager->setCache(cache);
}

void QGCFileDownload::setIgnoreSSLErrorsIfNeeded(QNetworkReply &networkReply)
{
    const bool sslLibraryBuildIs1x = ((QSslSocket::sslLibraryBuildVersionNumber() & 0xf0000000) == 0x10000000);
    const bool sslLibraryIs3x = ((QSslSocket::sslLibraryVersionNumber() & 0xf0000000) == 0x30000000);
    if (sslLibraryBuildIs1x && sslLibraryIs3x) {
        qCWarning(QGCFileDownloadLog) << "Ignoring ssl certificates due to OpenSSL version mismatch";
        QList<QSslError> errorsThatCanBeIgnored;
        errorsThatCanBeIgnored << QSslError(QSslError::NoPeerCertificate);
        networkReply.ignoreSslErrors(errorsThatCanBeIgnored);
    }
}

bool QGCFileDownload::download(const QString &remoteFile, const QList<QPair<QNetworkRequest::Attribute,QVariant>> &requestAttributes, bool redirect)
{
    if (!redirect) {
        _requestAttributes = requestAttributes;
        _originalRemoteFile = remoteFile;
    }
    if (remoteFile.isEmpty()) {
        qCWarning(QGCFileDownloadLog) << "downloadFile empty";
        return false;
    }

    const QUrl remoteUrl = (remoteFile.startsWith("http:") || remoteFile.startsWith("https:"))
        ? QUrl(remoteFile) : QUrl::fromLocalFile(remoteFile);
    if (!remoteUrl.isValid()) {
        qCWarning(QGCFileDownloadLog) << "Remote URL is invalid" << remoteFile;
        return false;
    }

    QNetworkRequest networkRequest(remoteUrl);
    for (const auto &attribute : requestAttributes) {
        networkRequest.setAttribute(attribute.first, attribute.second);
    }
    // Qt follows redirects on the same reply, preserving both deadlines.
    networkRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                                QNetworkRequest::NoLessSafeRedirectPolicy);
    networkRequest.setMaximumRedirectsAllowed(CustomFileDownloadPolicy::maximumRedirects);

#if !defined(Q_OS_IOS) && !defined(Q_OS_ANDROID)
    QNetworkProxy proxy = _networkManager->proxy();
    proxy.setType(QNetworkProxy::DefaultProxy);
    _networkManager->setProxy(proxy);
#endif

    QNetworkReply *const reply = _networkManager->get(networkRequest);
    if (!reply) {
        qCWarning(QGCFileDownloadLog) << "QNetworkAccessManager::get failed";
        return false;
    }
    // A completion slot may immediately start another download. Keep request
    // identity on the reply instead of reading the mutable member at finish.
    reply->setProperty(originalUrlProperty, _originalRemoteFile);
    setIgnoreSSLErrorsIfNeeded(*reply);

    if (!remoteUrl.isLocalFile()) {
        auto *idleTimer = new QTimer(reply);
        idleTimer->setSingleShot(true);
        idleTimer->setInterval(CustomFileDownloadPolicy::networkIdleTimeoutMs);
        connect(reply, &QIODevice::readyRead, idleTimer, [idleTimer]() { idleTimer->start(); });
        connect(reply, &QNetworkReply::finished, idleTimer, &QTimer::stop);
        const auto abortTimedOut = [reply](const QString &error) {
            if (!reply->isFinished()) {
                reply->setProperty(timeoutErrorProperty, error);
                qCWarning(QGCFileDownloadLog) << error << reply->url();
                reply->abort();
            }
        };
        connect(idleTimer, &QTimer::timeout, reply, [abortTimedOut]() {
            abortTimedOut(QStringLiteral("Download timed out waiting for data."));
        });
        idleTimer->start();

        const int totalTimeoutMs = networkRequest.attribute(
            CustomFileDownloadPolicy::totalTimeoutAttribute).toInt();
        if (totalTimeoutMs > 0) {
            auto *deadline = new QTimer(reply);
            deadline->setSingleShot(true);
            connect(reply, &QNetworkReply::finished, deadline, &QTimer::stop);
            connect(deadline, &QTimer::timeout, reply, [abortTimedOut]() {
                abortTimedOut(QStringLiteral("Download exceeded its time limit."));
            });
            deadline->start(totalTimeoutMs);
        }
    }

    connect(reply, &QNetworkReply::downloadProgress, this, &QGCFileDownload::downloadProgress);
    connect(reply, &QNetworkReply::finished, this, &QGCFileDownload::_downloadFinished);
    connect(reply, &QNetworkReply::errorOccurred, this, &QGCFileDownload::_downloadError);
    return true;
}

void QGCFileDownload::_downloadFinished()
{
    QNetworkReply *const reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) {
        return;
    }
    reply->deleteLater();
    const QString remoteFile = reply->property(originalUrlProperty).toString();
    QString error = reply->property(timeoutErrorProperty).toString();
    if (error.isEmpty() && reply->error() != QNetworkReply::NoError) {
        error = QStringLiteral("Error during download: %1").arg(reply->errorString());
    }
    if (error.isEmpty() && !reply->isOpen()) {
        error = QStringLiteral("Download finished without readable data.");
    }
    if (error.isEmpty() && !reply->url().isLocalFile()) {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status < HTTP_Response::SUCCESS_OK || status >= HTTP_Response::REDIRECTION_MULTIPLE_CHOICES) {
            error = QStringLiteral("Download failed with HTTP status %1.").arg(status);
        }
    }
    if (!error.isEmpty()) {
        qCWarning(QGCFileDownloadLog) << "Download failed" << remoteFile << error;
        emit downloadComplete(remoteFile, QString(), error);
        return;
    }

    QString name = QFileInfo(reply->url().path()).fileName();
    if (name.isEmpty()) {
        name = QStringLiteral("DownloadedFile");
    }
    QString directory = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    if (directory.isEmpty()) {
        directory = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    }
    if (directory.isEmpty()) {
        emit downloadComplete(remoteFile, QString(), tr("Unabled to find writable download location. Tried downloads and temp directory."));
        return;
    }

    const QString output = QDir(directory).filePath(name);
    const QByteArray bytes = reply->readAll();
    QSaveFile file(output);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        emit downloadComplete(remoteFile, QString(), tr("Could not save downloaded file to %1. Error: %2").arg(output, file.errorString()));
        return;
    }
    emit downloadComplete(remoteFile, output, QString());
}

void QGCFileDownload::_downloadError(QNetworkReply::NetworkError code)
{
    // finished() is the sole completion source, including aborts and failures.
    qCDebug(QGCFileDownloadLog) << "Download network error" << code;
}
