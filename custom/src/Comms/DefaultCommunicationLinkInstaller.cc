/****************************************************************************
 *
 * One-time migration of the previously installed Local UDP profile.
 *
 ****************************************************************************/

#include "DefaultCommunicationLinkInstaller.h"

#include "LinkConfiguration.h"

#include <QtCore/QLoggingCategory>
#include <QtCore/QSettings>

Q_LOGGING_CATEGORY(DefaultCommunicationLinkLog, "gcs.custom.communicationlink")

namespace {

const QString kMigrationKey = QStringLiteral("CustomFlyViewLink/legacyLocalMigrated");

bool isLegacyLocal(QSettings& settings)
{
    // The old installer wrote exactly these eight keys in Link0 on an empty list.
    // INI values may be strings even when originally written as numbers or bools.
    settings.beginGroup(QStringLiteral("Link0"));
    const bool match = settings.allKeys().size() == 8
        && settings.value("name").toString() == QStringLiteral("local")
        && settings.value("type").toString() == QString::number(LinkConfiguration::TypeUdp)
        && settings.value("auto").toString() == QStringLiteral("false")
        && settings.value("high_latency").toString() == QStringLiteral("false")
        && settings.value("port").toString() == QStringLiteral("14550")
        && settings.value("hostCount").toString() == QStringLiteral("1")
        && settings.value("host0").toString() == QStringLiteral("192.168.144.125")
        && settings.value("port0").toString() == QStringLiteral("14550");
    settings.endGroup();
    return match;
}

void removeFirstLink(QSettings& settings, int count)
{
    // Preserve every transport-specific key, including nested groups.
    settings.remove(QStringLiteral("Link0"));
    for (int i = 1; i < count; ++i) {
        const QString source = QStringLiteral("Link%1").arg(i);
        const QString dest = QStringLiteral("Link%1/").arg(i - 1);
        settings.beginGroup(source);
        const auto keys = settings.allKeys();
        settings.endGroup();
        for (const auto& key : keys) {
            settings.setValue(dest + key, settings.value(source + '/' + key));
        }
        settings.remove(source);
    }
    settings.setValue(QStringLiteral("count"), count - 1);
}

} // namespace

void DefaultCommunicationLinkInstaller::removeLegacyDefault()
{
    QSettings settings;
    if (settings.value(kMigrationKey, false).toBool()) {
        return;
    }

    settings.beginGroup(LinkConfiguration::settingsRoot());
    const int count = settings.value(QStringLiteral("count"), 0).toInt();
    if (count > 0 && isLegacyLocal(settings)) {
        const auto groups = settings.childGroups();
        bool complete = count <= groups.size();
        for (int i = 1; complete && i < count; ++i) {
            complete = groups.contains(QStringLiteral("Link%1").arg(i));
        }
        if (complete && settings.status() == QSettings::NoError) {
            removeFirstLink(settings, count);
        }
    }
    settings.endGroup();

    // Mark even a fresh install: a Local profile added by the user later is theirs.
    if (settings.status() == QSettings::NoError) {
        settings.setValue(kMigrationKey, true);
        settings.sync();
    }
    if (settings.status() != QSettings::NoError) {
        qCWarning(DefaultCommunicationLinkLog) << "Could not migrate the saved Local connection";
    }
}
