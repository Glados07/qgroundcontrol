#include "DefaultCommunicationLinkInstaller.h"
#include "LinkConfiguration.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

class DefaultCommunicationLinkInstallerTest : public QObject
{
    Q_OBJECT

    QTemporaryDir _directory;

    static void writeLegacyLocal(QSettings& settings)
    {
        settings.setValue("LinkConfigurations/count", 1);
        settings.beginGroup("LinkConfigurations/Link0");
        settings.setValue("name", "local");
        settings.setValue("type", int(LinkConfiguration::TypeUdp));
        settings.setValue("auto", false);
        settings.setValue("high_latency", false);
        settings.setValue("port", 14550);
        settings.setValue("hostCount", 1);
        settings.setValue("host0", "192.168.144.125");
        settings.setValue("port0", 14550);
        settings.endGroup();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(_directory.isValid());
        QCoreApplication::setOrganizationName("QGC-Local-Migration-Test");
        QCoreApplication::setApplicationName("Offline");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, _directory.path());
    }

    void init() { QSettings().clear(); }

    void freshInstallAndSubsequentUserProfile()
    {
        DefaultCommunicationLinkInstaller::removeLegacyDefault();
        QSettings settings;
        QVERIFY(!settings.contains("LinkConfigurations/count"));
        writeLegacyLocal(settings);
        DefaultCommunicationLinkInstaller::removeLegacyDefault();
        QCOMPARE(settings.value("LinkConfigurations/count").toInt(), 1);
        QCOMPARE(settings.value("LinkConfigurations/Link0/name").toString(), QString("local"));
    }

    void removesOnlyUnmodifiedFirstEntry()
    {
        QSettings settings;
        writeLegacyLocal(settings);
        settings.setValue("LinkConfigurations/count", 3);
        settings.setValue("LinkConfigurations/Link1/name", "remote");
        settings.setValue("LinkConfigurations/Link1/type", int(LinkConfiguration::TypeTcp));
        settings.setValue("LinkConfigurations/Link1/host", "10.0.0.1");
        settings.setValue("LinkConfigurations/Link1/extra/flag", true);
        settings.setValue("LinkConfigurations/Link2/name", "local");
        settings.setValue("LinkConfigurations/Link2/type", int(LinkConfiguration::TypeUdp));
        settings.setValue("LinkConfigurations/Link2/port", 14555);
        settings.setValue("CustomFlyViewLink/qualityThreshold", -5);
        DefaultCommunicationLinkInstaller::removeLegacyDefault();
        DefaultCommunicationLinkInstaller::removeLegacyDefault();
        QCOMPARE(settings.value("LinkConfigurations/count").toInt(), 2);
        QCOMPARE(settings.value("LinkConfigurations/Link0/name").toString(), QString("remote"));
        QVERIFY(!settings.contains("LinkConfigurations/Link0/host0"));
        QCOMPARE(settings.value("LinkConfigurations/Link0/host").toString(), QString("10.0.0.1"));
        QVERIFY(settings.value("LinkConfigurations/Link0/extra/flag").toBool());
        QCOMPARE(settings.value("LinkConfigurations/Link1/name").toString(), QString("local"));
        QCOMPARE(settings.value("LinkConfigurations/Link1/port").toInt(), 14555);
        QVERIFY(!settings.contains("LinkConfigurations/Link2/name"));
        QCOMPARE(settings.value("CustomFlyViewLink/qualityThreshold").toInt(), -5);
    }

    void onlyLegacyProfile()
    {
        QSettings settings;
        writeLegacyLocal(settings);
        // Reloaded INI records contain string representations of the saved primitives.
        for (const auto& key : settings.allKeys()) {
            settings.setValue(key, settings.value(key).toString());
        }
        DefaultCommunicationLinkInstaller::removeLegacyDefault();
        QCOMPARE(settings.value("LinkConfigurations/count").toInt(), 0);
        QVERIFY(!settings.contains("LinkConfigurations/Link0/name"));
        writeLegacyLocal(settings);
        DefaultCommunicationLinkInstaller::removeLegacyDefault();
        QCOMPARE(settings.value("LinkConfigurations/count").toInt(), 1);
    }

    void incompleteLinkListIsUntouched()
    {
        QSettings settings;
        writeLegacyLocal(settings);
        settings.setValue("LinkConfigurations/count", 2);
        settings.setValue("LinkConfigurations/Link2/name", "other");
        DefaultCommunicationLinkInstaller::removeLegacyDefault();
        QCOMPARE(settings.value("LinkConfigurations/count").toInt(), 2);
        QCOMPARE(settings.value("LinkConfigurations/Link0/name").toString(), QString("local"));
        QCOMPARE(settings.value("LinkConfigurations/Link2/name").toString(), QString("other"));
    }

    void preservesCustomizations_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QVariant>("value");
        QTest::newRow("name") << QString("name") << QVariant("Local");
        QTest::newRow("type") << QString("type") << QVariant(int(LinkConfiguration::TypeTcp));
        QTest::newRow("auto") << QString("auto") << QVariant(true);
        QTest::newRow("latency") << QString("high_latency") << QVariant(true);
        QTest::newRow("listen") << QString("port") << QVariant(14551);
        QTest::newRow("hosts") << QString("hostCount") << QVariant(2);
        QTest::newRow("address") << QString("host0") << QVariant("192.168.144.20");
        QTest::newRow("port") << QString("port0") << QVariant(14551);
        QTest::newRow("extra") << QString("custom") << QVariant(1);
    }

    void preservesCustomizations()
    {
        QFETCH(QString, key);
        QFETCH(QVariant, value);
        QSettings settings;
        writeLegacyLocal(settings);
        const auto path = QStringLiteral("LinkConfigurations/Link0/") + key;
        settings.setValue(path, value);
        DefaultCommunicationLinkInstaller::removeLegacyDefault();
        QCOMPARE(settings.value("LinkConfigurations/count").toInt(), 1);
        QCOMPARE(settings.value(path), value);
    }
};

QTEST_GUILESS_MAIN(DefaultCommunicationLinkInstallerTest)
#include "DefaultCommunicationLinkInstallerTest.moc"
