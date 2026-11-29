/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#include "ComponentInformationCache.h"
#include "QGCLoggingCategory.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <cstring>
#include <limits>

QGC_LOGGING_CATEGORY(ComponentInformationCacheLog, "ComponentInformationCacheLog")

namespace {
constexpr quint32 integrityVersion = 1;
constexpr qint64 digestSize = 32;
constexpr qint64 maximumFileSize = 64 * 1024 * 1024;

QByteArray digest(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

bool readBytes(const QString &path, QByteArray &bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > maximumFileSize) return false;
    bytes = file.readAll();
    return file.error() == QFileDevice::NoError && bytes.size() == file.size();
}

// Keep the native Meta prefix and append a digest of the stored bytes. The
// vehicle's file_crc names a download (possibly compressed); it must never be
// compared to this digest of the decoded file.
template<typename Meta>
QByteArray metadataBytes(Meta meta, const QByteArray &bytes)
{
    meta.version = integrityVersion;
    return QByteArray(reinterpret_cast<const char *>(&meta), sizeof(meta)) + digest(bytes);
}

bool atomicWrite(const QString &path, const QByteArray &bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

template<typename Meta>
bool readEntry(const QString &metaPath, const QString &dataPath, Meta &meta, QByteArray &bytes, bool &legacy)
{
    QFile file(metaPath);
    const Meta expected;
    if (!file.open(QIODevice::ReadOnly)
        || (file.size() != sizeof(Meta) && file.size() != sizeof(Meta) + digestSize)
        || file.read(reinterpret_cast<char *>(&meta), sizeof(meta)) != sizeof(meta)
        || meta.magic != expected.magic
        || meta.accessCounter == std::numeric_limits<quint64>::max()) return false;

    legacy = meta.version == expected.version && file.size() == sizeof(Meta);
    if (!legacy && (meta.version != integrityVersion || file.size() != sizeof(Meta) + digestSize)) return false;
    if (!readBytes(dataPath, bytes)) return false;
    return legacy || file.read(digestSize) == digest(bytes);
}

template<typename Map>
void forgetTag(Map &entries, const QString &tag)
{
    for (auto it = entries.begin(); it != entries.end();) {
        if (it.value() == tag) it = entries.erase(it);
        else ++it;
    }
}
}

ComponentInformationCache::ComponentInformationCache(const QDir &path, int maxNumFiles)
    : _path(path), _maxNumFiles(maxNumFiles)
{
    initializeDirectory();
}

ComponentInformationCache &ComponentInformationCache::defaultInstance()
{
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QLatin1String("/QGCCompInfoCache");
    static ComponentInformationCache instance(directory, 50);
    return instance;
}

QString ComponentInformationCache::metaFileName(const QString &fileTag)
{
    return _path.filePath(fileTag + _metaExtension);
}

QString ComponentInformationCache::dataFileName(const QString &fileTag)
{
    return _path.filePath(fileTag + _cacheExtension);
}

QString ComponentInformationCache::access(const QString &fileTag)
{
    Meta meta;
    QByteArray bytes;
    bool legacy = false;
    if (!readEntry(metaFileName(fileTag), dataFileName(fileTag), meta, bytes, legacy)) {
        forgetTag(_cachedFiles, fileTag);
        _numFiles = _cachedFiles.size();
        qCDebug(ComponentInformationCacheLog) << "Cache miss or invalid entry" << fileTag;
        return {};
    }

    meta.accessCounter = _nextAccessCounter++;
    if (!atomicWrite(metaFileName(fileTag), metadataBytes(meta, bytes))) {
        // Readable legacy files remain usable offline even when the directory
        // cannot be written. The metadata consumer still validates its JSON.
        qCWarning(ComponentInformationCacheLog) << "Could not update cache integrity/access metadata" << fileTag;
    }
    forgetTag(_cachedFiles, fileTag);
    _cachedFiles[meta.accessCounter] = fileTag;
    _numFiles = _cachedFiles.size();
    qCDebug(ComponentInformationCacheLog) << "Cache hit" << fileTag;
    return dataFileName(fileTag);
}

QString ComponentInformationCache::insert(const QString &fileTag, const QString &fileName)
{
    QByteArray bytes;
    if (!readBytes(fileName, bytes) || !QDir().mkpath(_path.path())) return {};

    const QString metaPath = metaFileName(fileTag);
    const QString dataPath = dataFileName(fileTag);
    Meta oldMeta;
    QByteArray oldBytes;
    bool legacy = false;
    if (readEntry(metaPath, dataPath, oldMeta, oldBytes, legacy)) {
        // Promote a legacy entry before replacing its data so an interrupted
        // two-file update cannot later accept new bytes under an old record.
        if (legacy && !atomicWrite(metaPath, metadataBytes(oldMeta, oldBytes))) return {};
    } else if (QFile::exists(metaPath) && !QFile::remove(metaPath)) {
        return {};
    }

    Meta meta;
    meta.accessCounter = _nextAccessCounter;
    const QByteArray serializedMeta = metadataBytes(meta, bytes);
    QSaveFile data(dataPath);
    QSaveFile metadata(metaPath);
    // Prepare both writes before committing either. An interrupted pair is
    // detected by its digest on the next read; it is never a successful hit.
    if (!data.open(QIODevice::WriteOnly) || data.write(bytes) != bytes.size()
        || !metadata.open(QIODevice::WriteOnly) || metadata.write(serializedMeta) != serializedMeta.size()
        || !data.commit() || !metadata.commit()) {
        qCWarning(ComponentInformationCacheLog) << "Could not replace cached file" << fileTag;
        return {};
    }

    forgetTag(_cachedFiles, fileTag);
    _cachedFiles[_nextAccessCounter++] = fileTag;
    _numFiles = _cachedFiles.size();
    if (QFileInfo(fileName).absoluteFilePath() != QFileInfo(dataPath).absoluteFilePath()) QFile::remove(fileName);
    removeOldEntries();
    return QFile::exists(dataPath) ? dataPath : QString();
}

void ComponentInformationCache::initializeDirectory()
{
    if (!QDir().mkpath(_path.path())) {
        qCWarning(ComponentInformationCacheLog) << "Could not create cache directory" << _path.path();
        return;
    }

    QDirIterator it(_path.path(), QDir::Files | QDir::NoDotAndDotDot);
    while (it.hasNext()) {
        const QString path = it.next();
        if (!path.endsWith(_metaExtension)) continue;
        const QString tag = it.fileName().chopped(int(strlen(_metaExtension)));
        Meta meta;
        QByteArray bytes;
        bool legacy = false;
        if (!readEntry(path, dataFileName(tag), meta, bytes, legacy)) {
            QFile::remove(path);
            QFile::remove(dataFileName(tag));
            continue;
        }
        if (legacy && !atomicWrite(path, metadataBytes(meta, bytes))) {
            qCWarning(ComponentInformationCacheLog) << "Could not migrate legacy cache integrity metadata" << tag;
        }
        // A malformed duplicate access counter must not hide a different tag.
        while (_cachedFiles.contains(meta.accessCounter)) ++meta.accessCounter;
        _cachedFiles[meta.accessCounter] = tag;
        if (meta.accessCounter >= _nextAccessCounter) _nextAccessCounter = meta.accessCounter + 1;
    }
    _numFiles = _cachedFiles.size();
    removeOldEntries();
}

void ComponentInformationCache::removeOldEntries()
{
    while (!_cachedFiles.isEmpty() && _cachedFiles.size() > qMax(0, _maxNumFiles)) {
        const auto oldest = _cachedFiles.begin();
        QFile::remove(metaFileName(oldest.value()));
        QFile::remove(dataFileName(oldest.value()));
        _cachedFiles.erase(oldest);
    }
    _numFiles = _cachedFiles.size();
}
