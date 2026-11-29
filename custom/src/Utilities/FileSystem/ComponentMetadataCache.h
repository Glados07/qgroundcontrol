#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QStringList>

class QGCFileDownload;
class QGCCachedFileDownload;

class ComponentMetadataRefreshController : public QObject
{
    Q_OBJECT
public:
    static ComponentMetadataRefreshController *instance();
    bool enabled() const { return _enabled; }
    void setEnabled(bool enabled);

signals:
    void enabledChanged();

private:
    ComponentMetadataRefreshController();
    bool _enabled = false;
};

// Persistent, context-matched resources used while initializing a vehicle.
class ComponentMetadataCache : public QObject
{
    Q_OBJECT
public:
    ComponentMetadataCache(const QString &directory, QGCFileDownload *downloader, QObject *parent);
    ~ComponentMetadataCache() override;

    static bool beginVehicleSession(QGCCachedFileDownload *downloader);
    static bool forceRefresh(QGCCachedFileDownload *downloader);
    static QString decompressTranslationIndex(const QString &sourceFile);
    static void setContext(QGCCachedFileDownload *downloader, const QString &context);

    bool hasContext() const { return !_context.isEmpty(); }
    bool inFlight() const { return _inFlight; }
    bool download(const QString &url);
    void networkCompleted(const QString &remoteFile, const QString &localFile, const QString &error);

signals:
    void downloadComplete(const QString &remoteFile, const QString &localFile, const QString &error);

private:
    struct Entry {
        QByteArray bytes;
        QString suffix;
    };
    bool readEntry(const QString &key, Entry &entry) const;
    bool writeEntry(const QString &key, const QByteArray &bytes, const QString &suffix) const;
    QString materialize(const QString &suffix, const QByteArray &bytes);
    void complete(const QString &file, const QString &error);

    const QString _directory;
    QGCFileDownload *_downloader;
    QString _context;
    QString _activeUrl;
    QString _activeContext;
    QString _activeKey;
    QStringList _temporaryFiles;
    bool _inFlight = false;
    bool _vehicleSessionStarted = false;
    bool _forceRefresh = false;
};
