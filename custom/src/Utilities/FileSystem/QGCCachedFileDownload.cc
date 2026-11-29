/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#include "QGCCachedFileDownload.h"
#include "QGCFileDownload.h"
#include "QGCLoggingCategory.h"
#include "FileDownloadPolicy.h"
#include "ComponentMetadataCache.h"

#include <QtCore/QDateTime>
#include <QtNetwork/QNetworkDiskCache>

QGC_LOGGING_CATEGORY(QGCCachedFileDownloadLog, "qgc.utilities.qgccachedfiledownload");

namespace {
QList<QPair<QNetworkRequest::Attribute, QVariant>> requestAttributes(QNetworkRequest::CacheLoadControl cacheControl)
{
    return {{QNetworkRequest::CacheLoadControlAttribute, cacheControl},
            {CustomFileDownloadPolicy::totalTimeoutAttribute,
             CustomFileDownloadPolicy::componentDownloadTimeoutMs}};
}
}

QGCCachedFileDownload::QGCCachedFileDownload(const QString &cacheDirectory, QObject *parent)
    : QObject(parent)
    , _fileDownload(new QGCFileDownload(this))
    , _diskCache(new QNetworkDiskCache(this))
{
    _diskCache->setCacheDirectory(cacheDirectory);
    _fileDownload->setCache(_diskCache);
    auto *resourceCache = new ComponentMetadataCache(cacheDirectory, _fileDownload, this);
    connect(resourceCache, &ComponentMetadataCache::downloadComplete, this, &QGCCachedFileDownload::downloadComplete);
    connect(_fileDownload, &QGCFileDownload::downloadProgress, this, &QGCCachedFileDownload::downloadProgress);
    connect(_fileDownload, &QGCFileDownload::downloadComplete, this, &QGCCachedFileDownload::_onDownloadCompleted);
}

QGCCachedFileDownload::~QGCCachedFileDownload() = default;

bool QGCCachedFileDownload::download(const QString &url, int maxCacheAgeSec)
{
    auto *resourceCache = findChild<ComponentMetadataCache *>(QString(), Qt::FindDirectChildrenOnly);
    if (resourceCache->inFlight()) return false;
    if (resourceCache->hasContext()) return resourceCache->download(url);
    _downloadFromNetwork = false;
    if (ComponentMetadataCache::forceRefresh(this)) {
        return _fileDownload->download(url, requestAttributes(QNetworkRequest::AlwaysNetwork));
    }
    // A CRC-addressed metadata file missed its native cache. Its URL may now
    // serve another firmware version; HTTP cache fallback cannot establish
    // that the old bytes belong to the newly advertised CRC.
    if (maxCacheAgeSec == 0) {
        return _fileDownload->download(url, requestAttributes(QNetworkRequest::AlwaysNetwork));
    }
    const QNetworkCacheMetaData metadata = _diskCache->metaData(QUrl::fromUserInput(url));
    if (metadata.isValid() && metadata.attributes().contains(QNetworkRequest::User)) {
        const QDateTime created = metadata.attributes().value(QNetworkRequest::User).toDateTime();
        if (created.addSecs(maxCacheAgeSec) < QDateTime::currentDateTime()) {
            _downloadFromNetwork = true;
            return _fileDownload->download(url, requestAttributes(QNetworkRequest::AlwaysNetwork));
        }
        return _fileDownload->download(url, requestAttributes(QNetworkRequest::PreferCache));
    }
    return _fileDownload->download(url, requestAttributes(QNetworkRequest::PreferNetwork));
}

void QGCCachedFileDownload::_onDownloadCompleted(const QString &remoteFile, const QString &localFile, const QString &errorMsg)
{
    auto *resourceCache = findChild<ComponentMetadataCache *>(QString(), Qt::FindDirectChildrenOnly);
    if (resourceCache->inFlight()) {
        resourceCache->networkCompleted(remoteFile, localFile, errorMsg);
        return;
    }
    if (_downloadFromNetwork && !errorMsg.isEmpty()) {
        _downloadFromNetwork = false;
        qCInfo(QGCCachedFileDownloadLog) << "Network metadata unavailable; trying cached copy" << remoteFile;
        // AlwaysCache must not retry the inaccessible network during fallback.
        if (!_fileDownload->download(remoteFile, requestAttributes(QNetworkRequest::AlwaysCache))) {
            emit downloadComplete(remoteFile, localFile, errorMsg);
        }
        return;
    }

    QNetworkCacheMetaData metadata = _diskCache->metaData(QUrl::fromUserInput(remoteFile));
    if (errorMsg.isEmpty() && metadata.isValid()
        && (_downloadFromNetwork || !metadata.attributes().contains(QNetworkRequest::User))) {
        auto attributes = metadata.attributes();
        attributes.insert(QNetworkRequest::User, QDateTime::currentDateTime());
        metadata.setAttributes(attributes);
        _diskCache->updateMetaData(metadata);
    }
    _downloadFromNetwork = false;
    emit downloadComplete(remoteFile, localFile, errorMsg);
}
