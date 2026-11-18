#include "ComponentMetadataCache.h"
#include "FileDownloadPolicy.h"
#include "QGCCachedFileDownload.h"
#include "QGCFileDownload.h"
#include "QGCLoggingCategory.h"
#include "QGCLZMA.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryFile>
#include <QtCore/QTimer>
#include <QtCore/QXmlStreamReader>
#include <limits>

QGC_LOGGING_CATEGORY(ComponentMetadataCacheLog, "gcs.custom.utilities.componentmetadatacache")

namespace {
QString refreshMarkerPath()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
        .filePath(QStringLiteral("QGCComponentMetadataRefresh"));
}
quint64 refreshGeneration()
{
    QFile marker(refreshMarkerPath());
    return marker.open(QIODevice::ReadOnly) ? marker.read(64).trimmed().toULongLong() : 0;
}
constexpr qint64 maximumResourceSize = 64 * 1024 * 1024;

QString digest(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

bool resourceIsValid(const QString &path, const QString &url, const QString &context)
{
    QString decodedPath = path;
    QTemporaryFile decoded;
    if (path.endsWith(QStringLiteral(".xz"), Qt::CaseInsensitive)
        || path.endsWith(QStringLiteral(".lzma"), Qt::CaseInsensitive)) {
        if (!decoded.open()) return false;
        decodedPath = decoded.fileName();
        decoded.close();
        if (!QGCLZMA::inflateLZMAFile(path, decodedPath)) return false;
    }
    QFile file(decodedPath);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maximumResourceSize) return false;
    const QByteArray bytes = file.readAll();
    const QJsonDocument json = QJsonDocument::fromJson(bytes);
    const QJsonObject scope = QJsonDocument::fromJson(context.toUtf8()).object();
    if (scope.contains(QStringLiteral("translationUri"))) {
        if (url == scope.value(QStringLiteral("translationUri")).toString()) {
            const QString target = json.object().value(scope.value(QStringLiteral("locale")).toString())
                .toObject().value(QStringLiteral("url")).toString();
            const QUrl targetUrl(target);
            return !target.isEmpty() && targetUrl.isValid()
                && (targetUrl.scheme() == QLatin1String("http") || targetUrl.scheme() == QLatin1String("https"));
        }
    } else if (json.isObject()) {
        return true;
    }
    QXmlStreamReader reader(bytes); // Accept UTF-8 BOM and XML declarations.
    if (!reader.readNextStartElement() || reader.name() != QLatin1String("TS")) return false;
    bool hasUsableContext = false;
    while (reader.readNextStartElement()) {
        if (reader.name() != QLatin1String("context")) {
            reader.skipCurrentElement();
            continue;
        }
        bool hasName = false;
        bool hasTranslation = false;
        while (reader.readNextStartElement()) {
            if (reader.name() == QLatin1String("name")) {
                hasName |= !reader.readElementText().isEmpty();
            } else if (reader.name() == QLatin1String("message")) {
                while (reader.readNextStartElement()) {
                    if (reader.name() == QLatin1String("translation")) {
                        hasTranslation |= !reader.readElementText(QXmlStreamReader::IncludeChildElements).isEmpty();
                    } else {
                        reader.skipCurrentElement();
                    }
                }
            } else {
                reader.skipCurrentElement();
            }
        }
        hasUsableContext |= hasName && hasTranslation;
    }
    while (!reader.atEnd()) reader.readNext();
    return !reader.hasError() && hasUsableContext;
}
}

ComponentMetadataCache::ComponentMetadataCache(const QString &directory,
                                             QGCFileDownload *downloader, QObject *parent)
    : QObject(parent)
    , _directory(directory + QStringLiteral("-resources-v1"))
    , _generation(refreshGeneration())
    , _downloader(downloader)
{
}

ComponentMetadataCache::~ComponentMetadataCache()
{
    for (const QString &file : _temporaryFiles) {
        QFile::remove(file);
    }
}

ComponentMetadataRefreshController *ComponentMetadataRefreshController::instance()
{
    static ComponentMetadataRefreshController controller;
    return &controller;
}

void ComponentMetadataRefreshController::setPending(bool pending)
{
    if (_pending == pending) return;
    _pending = pending;
    emit pendingChanged();
}

bool ComponentMetadataCache::beginVehicleSession(QGCCachedFileDownload *downloader)
{
    auto *cache = downloader->findChild<ComponentMetadataCache *>(QString(), Qt::FindDirectChildrenOnly);
    if (!cache || cache->_inFlight) return false;
    if (cache->_vehicleSessionStarted) return true;
    cache->_vehicleSessionStarted = true;
    cache->_generation = refreshGeneration();
    auto *controller = ComponentMetadataRefreshController::instance();
    if (!controller->pending()) return true;

    const auto advanceGeneration = [cache]() {
        if (cache->_generation == std::numeric_limits<quint64>::max()) return false;
        const QString path = refreshMarkerPath();
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
        const QByteArray next = QByteArray::number(cache->_generation + 1);
        QSaveFile marker(path);
        return marker.open(QIODevice::WriteOnly) && marker.write(next) == next.size() && marker.commit();
    };
    if (!advanceGeneration()) {
        qCWarning(ComponentMetadataCacheLog) << "Could not schedule metadata resource refresh for this vehicle";
        return false;
    }
    ++cache->_generation;
    controller->setPending(false);
    return true;
}

QString ComponentMetadataCache::decompressTranslationIndex(const QString &sourceFile)
{
    QTemporaryFile output(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                              .filePath(QStringLiteral("qgc_translation_index_XXXXXX.json")));
    if (!output.open()) return {};
    const QString path = output.fileName();
    output.close();
    if (!QGCLZMA::inflateLZMAFile(sourceFile, path)) return {};
    output.setAutoRemove(false);
    return path;
}

void ComponentMetadataCache::setContext(QGCCachedFileDownload *downloader, const QString &context)
{
    if (auto *cache = downloader->findChild<ComponentMetadataCache *>(QString(), Qt::FindDirectChildrenOnly)) {
        cache->_context = context;
    }
}

bool ComponentMetadataCache::readEntry(const QString &key, Entry &entry) const
{
    QFile file(QDir(_directory).filePath(key + QStringLiteral(".json")));
    if (!file.open(QIODevice::ReadOnly) || file.size() > maximumResourceSize * 2) {
        return false;
    }
    const auto object = QJsonDocument::fromJson(file.readAll()).object();
    if (object.value(QStringLiteral("version")).toInt() != 2
        || object.value(QStringLiteral("key")).toString() != key) {
        return false;
    }
    entry.bytes = QByteArray::fromBase64(object.value(QStringLiteral("data")).toString().toLatin1());
    if (entry.bytes.isEmpty() || entry.bytes.size() > maximumResourceSize
        || digest(entry.bytes) != object.value(QStringLiteral("sha256")).toString()) {
        return false;
    }
    entry.generation = object.value(QStringLiteral("generation")).toString().toULongLong();
    entry.suffix = object.value(QStringLiteral("suffix")).toString();
    if (entry.suffix.size() > 16) return false;
    for (const QChar c : entry.suffix) {
        if (!c.isLetterOrNumber()) return false;
    }
    return true;
}

bool ComponentMetadataCache::writeEntry(const QString &key, const QByteArray &bytes, const QString &suffix) const
{
    Entry current;
    if (readEntry(key, current) && current.generation > _generation) return true;
    if (bytes.isEmpty() || bytes.size() > maximumResourceSize || !QDir().mkpath(_directory)) {
        return false;
    }
    const QJsonObject entry {
        {QStringLiteral("version"), 2},
        {QStringLiteral("key"), key},
        {QStringLiteral("generation"), QString::number(_generation)},
        {QStringLiteral("suffix"), suffix},
        {QStringLiteral("sha256"), digest(bytes)},
        {QStringLiteral("data"), QString::fromLatin1(bytes.toBase64())}
    };
    const QByteArray serialized = QJsonDocument(entry).toJson(QJsonDocument::Compact);
    QSaveFile file(QDir(_directory).filePath(key + QStringLiteral(".json")));
    return file.open(QIODevice::WriteOnly) && file.write(serialized) == serialized.size() && file.commit();
}

QString ComponentMetadataCache::materialize(const QString &fileSuffix, const QByteArray &bytes)
{
    QString suffix = fileSuffix;
    if (suffix.isEmpty()) suffix = QStringLiteral("json");
    QTemporaryFile file(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                            .filePath(QStringLiteral("qgc_metadata_XXXXXX.") + suffix));
    if (!file.open() || file.write(bytes) != bytes.size() || !file.flush()) {
        return {};
    }
    file.setAutoRemove(false);
    _temporaryFiles.append(file.fileName());
    return file.fileName();
}

bool ComponentMetadataCache::download(const QString &url)
{
    if (_inFlight || url.isEmpty()) return false;
    _activeUrl = url;
    _activeContext = _context;
    // JSON framing makes scope and URL unambiguous even with embedded separators.
    _activeKey = digest(QJsonDocument(QJsonObject {{QStringLiteral("scope"), _context},
                                                  {QStringLiteral("url"), url}}).toJson(QJsonDocument::Compact));
    _inFlight = true;
    Entry entry;
    if (readEntry(_activeKey, entry)
        && (entry.generation >= _generation || _refreshAttempted.contains(_activeKey))) {
        const QString file = materialize(entry.suffix, entry.bytes);
        if (!file.isEmpty()) {
            qCDebug(ComponentMetadataCacheLog) << "Using persistent metadata resource" << url;
            QTimer::singleShot(0, this, [this, file]() { complete(file, {}); });
            return true;
        }
    }
    _refreshAttempted.insert(_activeKey);
    const QList<QPair<QNetworkRequest::Attribute, QVariant>> attributes {
        {QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork},
        {CustomFileDownloadPolicy::totalTimeoutAttribute, CustomFileDownloadPolicy::componentDownloadTimeoutMs}
    };
    if (_downloader->download(url, attributes)) return true;
    QTimer::singleShot(0, this, [this]() {
        networkCompleted(_activeUrl, {}, QStringLiteral("Could not start metadata resource download."));
    });
    return true;
}

void ComponentMetadataCache::networkCompleted(const QString &remoteFile, const QString &localFile,
                                            const QString &error)
{
    if (!_inFlight || remoteFile != _activeUrl) return;
    QString failure = error;
    if (failure.isEmpty() && resourceIsValid(localFile, remoteFile, _activeContext)) {
        QFile file(localFile);
        if (file.open(QIODevice::ReadOnly) && file.size() <= maximumResourceSize) {
            if (!writeEntry(_activeKey, file.readAll(), QFileInfo(localFile).suffix())) {
                qCWarning(ComponentMetadataCacheLog) << "Could not persist metadata resource" << remoteFile;
            }
        }
        complete(localFile, {});
        return;
    }
    if (failure.isEmpty()) {
        failure = QStringLiteral("Downloaded metadata resource is not valid JSON or TS XML.");
        QFile::remove(localFile);
        qCWarning(ComponentMetadataCacheLog) << failure << remoteFile;
    }
    Entry entry;
    if (readEntry(_activeKey, entry)) {
        const QString file = materialize(entry.suffix, entry.bytes);
        if (!file.isEmpty()) {
            qCInfo(ComponentMetadataCacheLog) << "Metadata refresh failed; using matching cached resource" << remoteFile;
            // The explicit refresh was attempted for this resource. Retain its
            // bytes and consume the request so later connections stay offline.
            if (!writeEntry(_activeKey, entry.bytes, entry.suffix)) {
                qCWarning(ComponentMetadataCacheLog) << "Could not record metadata refresh attempt" << remoteFile;
            }
            complete(file, {});
            return;
        }
    }
    complete({}, failure);
}

void ComponentMetadataCache::complete(const QString &file, const QString &error)
{
    const QString url = _activeUrl;
    _inFlight = false;
    _activeUrl.clear();
    _activeContext.clear();
    _activeKey.clear();
    emit downloadComplete(url, file, error);
}
