#include "ComponentInformationCache.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>
#include <cstring>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

namespace {
struct LegacyMeta {
    quint32 magic = 0x9a9cad0e;
    quint32 version = 0;
    quint64 accessCounter = 0;
};

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray legacyRecord(const LegacyMeta &meta = {})
{
    return QByteArray(reinterpret_cast<const char *>(&meta), sizeof(meta));
}
}

class ComponentMetadataFileCacheTest : public QObject
{
    Q_OBJECT

private slots:
    void replacingSameTagReturnsNewBytesAndSurvivesRestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString source = directory.filePath(QStringLiteral("download.json"));
        const QDir cacheDirectory(directory.filePath(QStringLiteral("cache")));
        const QByteArray first = R"({"version":1,"description":"old"})";
        const QByteArray second = R"({"version":1,"description":"new"})";
        QString cached;
        {
            ComponentInformationCache cache(cacheDirectory, 3);
            QVERIFY(writeFile(source, first));
            cached = cache.insert(QStringLiteral("tag"), source);
            QVERIFY(!cached.isEmpty());
            QVERIFY(!QFile::exists(source));
            QVERIFY(writeFile(source, second));
            QCOMPARE(cache.insert(QStringLiteral("tag"), source), cached);
            QCOMPARE(readFile(cached), second);
            QCOMPARE(cache.access(QStringLiteral("tag")), cached);
            QVERIFY(!QFile::exists(source));
        }
        ComponentInformationCache restarted(cacheDirectory, 3);
        QCOMPARE(readFile(restarted.access(QStringLiteral("tag"))), second);
    }

    void genericCacheStillAcceptsNonJsonBytes()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        ComponentInformationCache cache(QDir(directory.filePath(QStringLiteral("cache"))), 3);
        const QString source = directory.filePath(QStringLiteral("download.bin"));
        const QByteArray bytes("\0\1raw\xff", 6);
        QVERIFY(writeFile(source, bytes));
        QVERIFY(!cache.insert(QStringLiteral("raw"), source).isEmpty());
        QCOMPARE(readFile(cache.access(QStringLiteral("raw"))), bytes);
    }

    void changedBytesMissEvenWhenStillValidJson()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QDir cacheDirectory(directory.filePath(QStringLiteral("cache")));
        ComponentInformationCache cache(cacheDirectory, 3);
        const QString source = directory.filePath(QStringLiteral("download.json"));
        QVERIFY(writeFile(source, R"({"value":1})"));
        const QString cached = cache.insert(QStringLiteral("tag"), source);
        QVERIFY(!cached.isEmpty());
        QVERIFY(writeFile(cached, R"({"value":2})"));
        QVERIFY(cache.access(QStringLiteral("tag")).isEmpty());
        QVERIFY(writeFile(source, R"({"value":3})"));
        QCOMPARE(cache.insert(QStringLiteral("tag"), source), cached);
        QCOMPARE(readFile(cache.access(QStringLiteral("tag"))), QByteArray(R"({"value":3})"));
    }

    void invalidMetadataRecordsMiss_data()
    {
        QTest::addColumn<QString>("corruption");
        QTest::newRow("magic") << QStringLiteral("magic");
        QTest::newRow("version") << QStringLiteral("version");
        QTest::newRow("short-prefix") << QStringLiteral("prefix");
        QTest::newRow("short-digest") << QStringLiteral("digest");
        QTest::newRow("missing-digest") << QStringLiteral("missing-digest");
        QTest::newRow("trailing-bytes") << QStringLiteral("trailing");
        QTest::newRow("truncated-data") << QStringLiteral("data");
        QTest::newRow("missing-data") << QStringLiteral("missing-data");
    }

    void invalidMetadataRecordsMiss()
    {
        QFETCH(QString, corruption);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QDir cacheDirectory(directory.filePath(QStringLiteral("cache")));
        const QString source = directory.filePath(QStringLiteral("download.json"));
        {
            ComponentInformationCache cache(cacheDirectory, 3);
            QVERIFY(writeFile(source, R"({"value":1})"));
            const QString cached = cache.insert(QStringLiteral("tag"), source);
            QVERIFY(!cached.isEmpty());
            const QString metaPath = cacheDirectory.filePath(QStringLiteral("tag.meta"));
            QByteArray metadata = readFile(metaPath);
            QCOMPARE(metadata.size(), qsizetype(sizeof(LegacyMeta) + 32));
            if (corruption == QLatin1String("magic")) metadata[0] = char(metadata[0] ^ 1);
            else if (corruption == QLatin1String("version")) metadata[4] = char(3);
            else if (corruption == QLatin1String("prefix")) metadata.truncate(3);
            else if (corruption == QLatin1String("digest")) metadata.chop(1);
            else if (corruption == QLatin1String("missing-digest")) metadata.truncate(sizeof(LegacyMeta));
            else if (corruption == QLatin1String("trailing")) metadata.append('x');
            else if (corruption == QLatin1String("data")) QVERIFY(writeFile(cached, "{"));
            else if (corruption == QLatin1String("missing-data")) QVERIFY(QFile::remove(cached));
            QVERIFY(writeFile(metaPath, metadata));
            QVERIFY(cache.access(QStringLiteral("tag")).isEmpty());
        }
        ComponentInformationCache restarted(cacheDirectory, 3);
        QVERIFY(restarted.access(QStringLiteral("tag")).isEmpty());
    }

    void legacyEntryMigratesWithoutDownload()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QDir cacheDirectory(directory.filePath(QStringLiteral("cache")));
        QVERIFY(QDir().mkpath(cacheDirectory.path()));
        const QString dataPath = cacheDirectory.filePath(QStringLiteral("legacy.cache"));
        const QString metaPath = cacheDirectory.filePath(QStringLiteral("legacy.meta"));
        const QByteArray bytes = R"({"version":1,"metadataTypes":[]})";
        QVERIFY(writeFile(dataPath, bytes));
        QVERIFY(writeFile(metaPath, legacyRecord()));
        {
            ComponentInformationCache cache(cacheDirectory, 3);
            QCOMPARE(cache.access(QStringLiteral("legacy")), dataPath);
            QCOMPARE(readFile(dataPath), bytes);
            const QByteArray metadata = readFile(metaPath);
            QCOMPARE(metadata.size(), qsizetype(sizeof(LegacyMeta) + 32));
            LegacyMeta migrated;
            std::memcpy(&migrated, metadata.constData(), sizeof(migrated));
            QCOMPARE(migrated.version, quint32(1));
            QCOMPARE(metadata.mid(sizeof(LegacyMeta)), QCryptographicHash::hash(bytes, QCryptographicHash::Sha256));
        }
        ComponentInformationCache restarted(cacheDirectory, 3);
        QCOMPARE(restarted.access(QStringLiteral("legacy")), dataPath);
    }

    void legacyRefreshActuallyReplacesItsData()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QDir cacheDirectory(directory.filePath(QStringLiteral("cache")));
        ComponentInformationCache cache(cacheDirectory, 3);
        // Inject a legacy entry after initialization to cover insert's own
        // promotion path, independently of directory discovery.
        const QString dataPath = cacheDirectory.filePath(QStringLiteral("tag.cache"));
        QVERIFY(writeFile(dataPath, "old"));
        QVERIFY(writeFile(cacheDirectory.filePath(QStringLiteral("tag.meta")), legacyRecord()));
        const QString source = directory.filePath(QStringLiteral("download"));
        QVERIFY(writeFile(source, "new"));
        QCOMPARE(cache.insert(QStringLiteral("tag"), source), dataPath);
        QCOMPARE(readFile(cache.access(QStringLiteral("tag"))), QByteArray("new"));
    }

    void failedReplacementDoesNotReturnExistingData()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QDir cacheDirectory(directory.filePath(QStringLiteral("cache")));
        ComponentInformationCache cache(cacheDirectory, 3);
        const QString source = directory.filePath(QStringLiteral("download"));
        QVERIFY(writeFile(source, "old"));
        const QString cached = cache.insert(QStringLiteral("tag"), source);
        QVERIFY(!cached.isEmpty());
        const QString metaPath = cacheDirectory.filePath(QStringLiteral("tag.meta"));
        const QByteArray previousMeta = readFile(metaPath);
        QVERIFY(QFile::remove(metaPath));
        QVERIFY(QDir().mkpath(metaPath)); // Deterministic unwritable file target.
        QVERIFY(writeFile(source, "new"));
        QVERIFY(cache.insert(QStringLiteral("tag"), source).isEmpty());
        QCOMPARE(readFile(cached), QByteArray("old"));
        QCOMPARE(readFile(source), QByteArray("new"));
        QVERIFY(QDir().rmdir(metaPath));
        QVERIFY(writeFile(metaPath, previousMeta));
        QCOMPARE(readFile(cache.access(QStringLiteral("tag"))), QByteArray("old"));
    }

    void atomicCommitFailurePreservesOldBytes()
    {
#if defined(Q_OS_WIN)
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        ComponentInformationCache cache(QDir(directory.filePath(QStringLiteral("cache"))), 3);
        const QString source = directory.filePath(QStringLiteral("download"));
        QVERIFY(writeFile(source, "old"));
        const QString cached = cache.insert(QStringLiteral("tag"), source);
        QVERIFY(!cached.isEmpty());
        // Permit reads for validation, but reject replacement/deletion while
        // QSaveFile prepares and attempts its atomic commit.
        const HANDLE locked = CreateFileW(reinterpret_cast<LPCWSTR>(cached.utf16()), GENERIC_READ,
                                           FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(locked != INVALID_HANDLE_VALUE);
        const bool sourceWritten = writeFile(source, "new");
        const QString result = cache.insert(QStringLiteral("tag"), source);
        CloseHandle(locked);
        QVERIFY(sourceWritten);
        QVERIFY(result.isEmpty());
        QCOMPARE(readFile(cache.access(QStringLiteral("tag"))), QByteArray("old"));
        QCOMPARE(readFile(source), QByteArray("new"));
#else
        QSKIP("Windows sharing violation exercises the deployment platform's atomic commit failure.");
#endif
    }

    void repeatedReplacementAndAccessDoNotDuplicateLruEntries()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QDir cacheDirectory(directory.filePath(QStringLiteral("cache")));
        const QString source = directory.filePath(QStringLiteral("download"));
        {
            ComponentInformationCache cache(cacheDirectory, 2);
            for (int i = 0; i < 6; ++i) {
                QVERIFY(writeFile(source, QByteArray::number(i)));
                QVERIFY(!cache.insert(QStringLiteral("first"), source).isEmpty());
                QVERIFY(!cache.access(QStringLiteral("first")).isEmpty());
            }
            QVERIFY(writeFile(source, "second"));
            QVERIFY(!cache.insert(QStringLiteral("second"), source).isEmpty());
            QCOMPARE(cacheDirectory.entryList({QStringLiteral("*.meta")}, QDir::Files).size(), 2);
            QCOMPARE(readFile(cache.access(QStringLiteral("first"))), QByteArray("5"));
            QVERIFY(writeFile(source, "third"));
            QVERIFY(!cache.insert(QStringLiteral("third"), source).isEmpty());
            QVERIFY(cache.access(QStringLiteral("second")).isEmpty());
            QVERIFY(!cache.access(QStringLiteral("first")).isEmpty());
            QVERIFY(!cache.access(QStringLiteral("third")).isEmpty());
        }
        ComponentInformationCache restarted(cacheDirectory, 2);
        QCOMPARE(readFile(restarted.access(QStringLiteral("first"))), QByteArray("5"));
        QCOMPARE(readFile(restarted.access(QStringLiteral("third"))), QByteArray("third"));
        QVERIFY(restarted.access(QStringLiteral("second")).isEmpty());
    }
};

QTEST_GUILESS_MAIN(ComponentMetadataFileCacheTest)
#include "ComponentMetadataFileCacheTest.moc"
