#include "FlyViewLinkController.h"
#include "TestDoubles.h"
#include "UniRcLinkStatus.h"

#include <QtCore/QSettings>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

mavlink_status_t m_mavlink_status[MAVLINK_COMM_NUM_BUFFERS]{};
mavlink_status_t* mavlink_get_channel_status(uint8_t channel) { return &m_mavlink_status[channel]; }

class FlyViewLinkControllerTest : public QObject
{
    Q_OBJECT
private:
    static void strength(UniRcLinkStatus& status, int percent, int quality = 10) {
        UniRcProtocol::LinkInfo info{};
        info.channel = 1;
        info.signalStrength = qint16(percent);
        info.signalQuality = qint8(quality);
        status.update(info);
    }
    static SharedLinkInterfacePtr connectExisting(SharedLinkConfigurationPtr config) {
        LinkManager::instance()->createConnectedLink(config);
        auto link = LinkManager::instance()->sharedLinkInterfacePointerForLink(config->link());
        link->finishConnecting();
        return link;
    }
    static SharedLinkInterfacePtr addUdp(const QString& name, const QString& host, quint16 port, quint16 localPort = 14550) {
        auto config = std::make_shared<UDPConfiguration>(name);
        config->setLocalPort(localPort);
        if (!host.isEmpty()) config->addHost(host, port);
        return connectExisting(config);
    }
    static SharedLinkInterfacePtr addTcp(const QString& host, quint16 port) {
        auto config = std::make_shared<TCPConfiguration>("external TCP");
        config->setHost(host);
        config->setPort(port);
        return connectExisting(config);
    }
    static void verifyCellularTcp(const SharedLinkInterfacePtr& link) {
        QVERIFY(link);
        const auto tcp = qobject_cast<const TCPConfiguration*>(link->linkConfiguration().get());
        QVERIFY(tcp);
        QVERIFY(tcp->isDynamic());
        QCOMPARE(tcp->property("customConnectTimeoutMs").toInt(), 5000);
        QCOMPARE(tcp->host(), QString("119.45.168.211"));
        QCOMPARE(tcp->port(), quint16(62154));
    }
    static void heartbeat(const SharedLinkInterfacePtr& link, int system = 1, int component = 1, int type = MAV_TYPE_QUADROTOR) {
        mavlink_message_t message{};
        mavlink_msg_heartbeat_pack(system, component, &message, type, MAV_AUTOPILOT_PX4, 0, 0, MAV_STATE_STANDBY);
        emit MAVLinkProtocol::instance()->messageReceived(link.get(), message);
    }
    QTemporaryDir _settingsDir;

private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName("QGC-LinkProfile-Test");
        QCoreApplication::setApplicationName("Offline");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, _settingsDir.path());
    }
    void init() {
        LinkManager::instance()->reset();
        MultiVehicleManager::instance()->setActiveVehicle(nullptr);
        auto settings = SettingsManager::instance();
        settings->videoSettings()->rtspUrl()->setRawValue("rtsp://192.168.144.25:8554/main.264");
        settings->videoSettings()->streamEnabled()->setRawValue(false);
        settings->autoConnectSettings()->autoConnectUDP()->setRawValue(false);
        settings->autoConnectSettings()->udpListenPort()->setRawValue(14550);
        settings->autoConnectSettings()->udpTargetHostIP()->setRawValue(QString());
        QSettings().clear();
    }
    void startupDoesNotConnectAndKeepsCustomVideo() {
        auto video = SettingsManager::instance()->videoSettings();
        video->rtspUrl()->setRawValue("rtsp://119.45.168.211:52154/main.264");
        FlyViewLinkController controller;
        QCOMPARE(controller.selectedProfile(), QString("cellular"));
        QCOMPARE(LinkManager::instance()->createCalls, 0);
        QVERIFY(!controller.connected());
        video->rtspUrl()->setRawValue("rtsp://custom.example/video");
        QCOMPARE(controller.videoUrl(), QString("rtsp://custom.example/video"));
    }
    void adoptsExistingLocalWithoutReconnect() {
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller;
        QCOMPARE(controller.currentLink(), local);
        QVERIFY(!controller.connected());
        heartbeat(local);
        QVERIFY(controller.connected());
        QVERIFY(!controller.cellularControlReady());
        QCOMPARE(LinkManager::instance()->createCalls, 1);
        QCOMPARE(local->disconnectCalls, 0);
    }
    void switchWaitsForMatchingHeartbeatAndRetiresOnlyProfileLinks() {
        auto local = addUdp("local", "192.168.144.125", 14550);
        auto other = addUdp("other", "10.0.0.4", 15000, 15000);
        FlyViewLinkController controller;
        int releaseSignals = 0;
        connect(&controller, &FlyViewLinkController::overrideRouteAboutToChange, this, [&]() {
            ++releaseSignals;
            if (releaseSignals == 1) QCOMPARE(local->disconnectCalls, 0);
        });
        QVERIFY(controller.selectProfile("cellular"));
        QCOMPARE(local->disconnectCalls, 0);
        QCOMPARE(other->disconnectCalls, 0);
        QCOMPARE(controller.currentLink(), local);
        QVERIFY(!controller.selectProfile("cellular"));
        auto cellular = controller._candidate;
        QVERIFY(cellular);
        QCOMPARE(LinkManager::instance()->createCalls, 3);
        verifyCellularTcp(cellular);
        cellular->finishConnecting();
        QVERIFY(!controller.connected());
        QCOMPARE(controller.videoUrl(), QString("rtsp://192.168.144.25:8554/main.264"));
        heartbeat(other);
        heartbeat(cellular, 1, MAV_COMP_ID_CAMERA);
        heartbeat(cellular, 1, 1, MAV_TYPE_GCS);
        QVERIFY(!controller.connected());
        heartbeat(cellular, 7);
        QCOMPARE(controller.currentLink(), cellular);
        QCOMPARE(controller.videoUrl(), QString("rtsp://119.45.168.211:52154/main.264"));
        QCOMPARE(local->disconnectCalls, 1);
        QVERIFY(controller.connected());
        QVERIFY(!controller.cellularControlReady());
        Vehicle vehicle(7);
        vehicle.vehicleLinkManager()->links.append(cellular.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        QVERIFY(!controller.cellularControlReady());
        local->finishDisconnecting();
        controller._checkState();
        QVERIFY(controller.cellularControlReady());
        QCOMPARE(controller.targetSystemId(), 7);
        QCOMPARE(controller.targetComponentId(), 1);
        QVERIFY(controller.selectProfile("cellular"));
        QCOMPARE(LinkManager::instance()->createCalls, 3);
        SettingsManager::instance()->videoSettings()->rtspUrl()->setRawValue("rtsp://temporary/video");
        QVERIFY(controller.selectProfile("cellular"));
        QCOMPARE(controller.videoUrl(), QString("rtsp://119.45.168.211:52154/main.264"));
        QCOMPARE(LinkManager::instance()->createCalls, 3);
        QVERIFY(controller.selectProfile("local"));
        QCOMPARE(cellular->disconnectCalls, 1);
        QVERIFY(releaseSignals >= 2);
        QVERIFY(!controller.cellularControlReady());
        cellular->finishDisconnecting();
        controller._checkState();
        controller.currentLink()->finishConnecting();
        const auto localConfig = qobject_cast<const UDPConfiguration*>(controller.currentLink()->linkConfiguration().get());
        QVERIFY(localConfig && localConfig->isDynamic());
        QCOMPARE(localConfig->localPort(), quint16(14550));
        QCOMPARE(localConfig->targetHosts().size(), 1);
        QCOMPARE(localConfig->targetHosts().first()->address, QHostAddress("192.168.144.125"));
        QCOMPARE(localConfig->targetHosts().first()->port, quint16(14550));
        QCOMPARE(controller.videoUrl(), QString("rtsp://192.168.144.25:8554/main.264"));
        QCOMPARE(other->disconnectCalls, 0);
        controller.shutdown();
    }
    void failedCandidateKeepsLiveLocalVideoAndAllowsRetry() {
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller;
        heartbeat(local, 7);
        const QString original = QStringLiteral("rtsp://other-camera/video");
        SettingsManager::instance()->videoSettings()->rtspUrl()->setRawValue(original);
        LinkManager::instance()->failCreate = true;
        QVERIFY(controller.selectProfile("cellular"));
        QVERIFY(controller.switchFailed());
        QVERIFY(controller.connected());
        LinkManager::instance()->failCreate = false;
        QVERIFY(controller.selectProfile("cellular"));
        auto tcp = controller._candidate;
        verifyCellularTcp(tcp);
        heartbeat(local, 7);
        QVERIFY(controller.switching());
        emit tcp->communicationError("TCP", "Socket operation timed out");
        QVERIFY(!controller.switching());
        QVERIFY(controller.switchFailed());
        QCOMPARE(controller.statusText(), QString("Switch failed"));
        QVERIFY(controller.connected());
        QCOMPARE(controller.currentLink(), local);
        QCOMPARE(controller.videoUrl(), original);
        QCOMPARE(local->disconnectCalls, 0);
        QCOMPARE(tcp->disconnectCalls, 1);
        heartbeat(local, 7);
        QVERIFY(controller.switchFailed());
        tcp->finishDisconnecting();
        QVERIFY(controller.selectProfile("cellular"));
        auto retry = controller._candidate;
        retry->finishConnecting();
        heartbeat(retry, 8);
        QVERIFY(controller.switchFailed());
        QCOMPARE(controller.currentLink(), local);
        QCOMPARE(controller.videoUrl(), original);
        QVERIFY(controller.connected());
        QVERIFY(!controller.cellularControlReady());
        QCOMPARE(local->disconnectCalls, 0);
    }
    void qualityPromptCancelledUntilSignalRecovery() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller(&status);
        heartbeat(local, 7);
        QSignalSpy changes(&controller, &FlyViewLinkController::weakSignalPromptChanged);
        strength(status, 0, 5);
        QVERIFY(!controller.weakSignalPromptVisible());
        strength(status, 99, 4);
        QVERIFY(controller.connected());
        QVERIFY(controller.weakSignalPromptVisible());
        QVERIFY(!controller.switching());
        QCOMPARE(LinkManager::instance()->createCalls, 1);
        controller.respondToWeakSignal(false);
        strength(status, 12, -15);
        controller._heartbeatElapsed.invalidate();
        controller._checkState();
        status.invalidate();
        strength(status, 0, 0);
        controller.respondToWeakSignal(true); // stale button event
        QVERIFY(!controller.weakSignalPromptVisible());
        QCOMPARE(changes.size(), 2);
        QCOMPARE(LinkManager::instance()->createCalls, 1);
        QCOMPARE(local->disconnectCalls, 0);
        strength(status, 0, 5);
        strength(status, 100, -1);
        QVERIFY(controller.weakSignalPromptVisible());
        strength(status, 15, 6);
        QVERIFY(!controller.weakSignalPromptVisible());
        QCOMPARE(changes.size(), 4);
        QCOMPARE(LinkManager::instance()->createCalls, 1);
    }
    void confirmedSwitchFailureDoesNotLoop() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller(&status);
        heartbeat(local, 7);
        strength(status, 85, 3);
        controller.respondToWeakSignal(true);
        auto tcp = controller._candidate;
        verifyCellularTcp(tcp);
        tcp->finishDisconnecting();
        for (int i = 0; i < 4; ++i) controller._checkState();
        QVERIFY(controller.switchFailed());
        QCOMPARE(controller.statusText(), QString("Switch failed"));
        QCOMPARE(LinkManager::instance()->createCalls, 2);
        QCOMPARE(controller.currentLink(), local);
        QCOMPARE(local->disconnectCalls, 0);
        heartbeat(local, 7);
        QVERIFY(controller.connected());
        QVERIFY(!controller.weakSignalPromptVisible());
    }
    void staleHeartbeatWhileRetiringLocalCannotEnableOverride() {
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller;
        heartbeat(local, 7);
        QVERIFY(controller.selectProfile("cellular"));
        auto tcp = controller._candidate;
        verifyCellularTcp(tcp);
        tcp->finishConnecting();
        Vehicle vehicle(7);
        vehicle.vehicleLinkManager()->links.append(tcp.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        heartbeat(tcp, 7);
        QVERIFY(controller.switching());
        QVERIFY(!controller.cellularControlReady());
        controller._heartbeatElapsed.invalidate();
        local->finishDisconnecting();
        controller._checkState();
        QVERIFY(!controller.connected());
        QVERIFY(!controller.cellularControlReady());
        heartbeat(tcp, 7);
        QVERIFY(controller.cellularControlReady());
    }
    void shutdownCancelsPendingCandidateWithoutClosingAdoptedLocal() {
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller;
        heartbeat(local);
        QVERIFY(controller.selectProfile("cellular"));
        auto tcp = controller._candidate;
        verifyCellularTcp(tcp);
        controller.shutdown();
        QCOMPARE(tcp->disconnectCalls, 1);
        QCOMPARE(local->disconnectCalls, 0);
        QVERIFY(!controller.switching());
        QVERIFY(!controller.cellularControlReady());
    }
    void candidateHeartbeatTimeoutRetainsLocal() {
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller;
        QVERIFY(controller.selectProfile("cellular"));
        auto tcp = controller._candidate;
        verifyCellularTcp(tcp);
        tcp->finishConnecting();
        QTimer localTimer;
        connect(&localTimer, &QTimer::timeout, &controller, [&]() { heartbeat(local, 7); });
        localTimer.start(500);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.switching(), FlyViewLinkController::_connectTimeoutMs + 1000);
        QVERIFY(controller.switchFailed());
        QCOMPARE(controller.statusText(), QString("Switch failed"));
        QCOMPARE(tcp->disconnectCalls, 1);
        QCOMPARE(controller.currentLink(), local);
        QCOMPARE(local->disconnectCalls, 0);
        QVERIFY(controller.connected());
    }
    void failedCreationCanRetry() {
        FlyViewLinkController controller;
        LinkManager::instance()->failCreate = true;
        QVERIFY(controller.selectProfile("cellular"));
        QVERIFY(!controller.switching());
        QVERIFY(!controller.connected());
        QVERIFY(!controller.currentLink());
        LinkManager::instance()->failCreate = false;
        QVERIFY(controller.selectProfile("cellular"));
        QVERIFY(controller.switching());
        auto link = controller.currentLink();
        verifyCellularTcp(link);
        emit link->communicationError("TCP", "Connection refused");
        link->finishDisconnecting();
        QVERIFY(!controller.switching());
        QVERIFY(!controller.connected());
        QVERIFY(!controller.currentLink());
        QCOMPARE(controller.statusText(), QString("Switch failed"));
        QCOMPARE(controller.videoUrl(), QString("rtsp://119.45.168.211:52154/main.264"));
        QVERIFY(controller.selectProfile("cellular"));
        verifyCellularTcp(controller.currentLink());
    }
    void adoptedCellularMustBeSelectedBeforeRcForwarding() {
        auto external = addTcp("119.45.168.211", 62154);
        Vehicle vehicle;
        vehicle.vehicleLinkManager()->links.append(external.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        FlyViewLinkController controller;
        heartbeat(external);
        QCOMPARE(controller.selectedProfile(), QString("cellular"));
        QVERIFY(controller.connected());
        QVERIFY(!controller.cellularControlReady());
        QVERIFY(controller.selectProfile("cellular"));
        QCOMPARE(external->disconnectCalls, 1);
        external->finishDisconnecting();
        controller._checkState();
        auto tcp = controller.currentLink();
        verifyCellularTcp(tcp);
        tcp->finishConnecting();
        vehicle.vehicleLinkManager()->links.append(tcp.get());
        heartbeat(tcp);
        QVERIFY(controller.cellularControlReady());
        controller.shutdown();
    }
    void oldCellularUdpIsRetiredOnlyOnSwitch() {
        auto udp = addUdp("existing 4G", "119.45.168.211", 62154, 0);
        auto otherHost = addTcp("192.168.144.125", 62154);
        auto otherPort = addTcp("119.45.168.211", 52154);
        FlyViewLinkController controller;
        heartbeat(udp);
        QVERIFY(!controller.currentLink());
        QVERIFY(!controller.connected());
        QCOMPARE(udp->disconnectCalls, 0);
        QVERIFY(controller.selectProfile("cellular"));
        QCOMPARE(udp->disconnectCalls, 1);
        QCOMPARE(otherHost->disconnectCalls, 0);
        QCOMPARE(otherPort->disconnectCalls, 0);
        udp->finishDisconnecting();
        controller._checkState();
        verifyCellularTcp(controller.currentLink());
        controller.currentLink()->finishConnecting();
        heartbeat(udp);
        QVERIFY(!controller.connected());
        heartbeat(controller.currentLink());
        QVERIFY(controller.connected());
    }
    void conflictingLinkIsNotDisconnected() {
        auto other = addUdp("unrelated listener", "10.0.0.5", 9000);
        FlyViewLinkController controller;
        QVERIFY(!controller.selectProfile("local"));
        QCOMPARE(other->disconnectCalls, 0);
        QVERIFY(controller.selectProfile("cellular"));
        QCOMPARE(other->disconnectCalls, 0);
        controller.shutdown();
    }
    void multipleAircraftDisableOverride() {
        FlyViewLinkController controller;
        controller.selectProfile("cellular");
        auto link = controller.currentLink();
        link->finishConnecting();
        Vehicle vehicle;
        vehicle.vehicleLinkManager()->links.append(link.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        heartbeat(link);
        QVERIFY(controller.cellularControlReady());
        heartbeat(link, 2);
        QVERIFY(!controller.cellularControlReady());
        QVERIFY(!controller.connected());
        heartbeat(link);
        QVERIFY(!controller.cellularControlReady());
        controller.shutdown();
    }
    void autoConnectOwnershipRestoresAndRecoversAfterCrash() {
        auto automatic = SettingsManager::instance()->autoConnectSettings();
        automatic->autoConnectUDP()->setRawValue(true);
        auto localAuto = addUdp("UDP Link (AutoConnect)", QString(), 0);
        {
            FlyViewLinkController controller;
            QVERIFY(controller.selectProfile("cellular"));
            QVERIFY(automatic->autoConnectUDP()->rawValue().toBool());
            controller._candidate->finishConnecting();
            auto tcp = controller._candidate;
            heartbeat(tcp);
            QVERIFY(!automatic->autoConnectUDP()->rawValue().toBool());
            QCOMPARE(localAuto->disconnectCalls, 1);
            QVERIFY(QSettings().contains("CustomFlyViewLink/restoreAutoConnectUDP"));
            controller.shutdown();
            QVERIFY(automatic->autoConnectUDP()->rawValue().toBool());
            QVERIFY(!QSettings().contains("CustomFlyViewLink/restoreAutoConnectUDP"));
        }
        QSettings().setValue("CustomFlyViewLink/restoreAutoConnectUDP", true);
        automatic->autoConnectUDP()->setRawValue(false);
        FlyViewLinkController recovered;
        QVERIFY(automatic->autoConnectUDP()->rawValue().toBool());
        QVERIFY(!QSettings().contains("CustomFlyViewLink/restoreAutoConnectUDP"));
    }
    void otherAutoConnectPortIsUntouched() {
        auto automatic = SettingsManager::instance()->autoConnectSettings();
        automatic->autoConnectUDP()->setRawValue(true);
        automatic->udpListenPort()->setRawValue(15555);
        auto other = addUdp("UDP Link (AutoConnect)", QString(), 0, 15555);
        FlyViewLinkController controller;
        controller.selectProfile("cellular");
        QVERIFY(automatic->autoConnectUDP()->rawValue().toBool());
        QCOMPARE(other->disconnectCalls, 0);
    }
    void userAutoConnectEditRequiresReselectionAndIsNotOverwritten() {
        auto automatic = SettingsManager::instance()->autoConnectSettings();
        automatic->autoConnectUDP()->setRawValue(true);
        FlyViewLinkController controller;
        controller.selectProfile("cellular");
        auto link = controller.currentLink();
        link->finishConnecting();
        Vehicle vehicle;
        vehicle.vehicleLinkManager()->links.append(link.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        heartbeat(link);
        QVERIFY(controller.cellularControlReady());
        automatic->autoConnectUDP()->setRawValue(true);
        QVERIFY(!controller.connected());
        QVERIFY(!controller.cellularControlReady());
        heartbeat(link);
        QVERIFY(!controller.cellularControlReady());
        automatic->autoConnectUDP()->setRawValue(false);
        controller.shutdown();
        QVERIFY(!automatic->autoConnectUDP()->rawValue().toBool());
    }
    void cellularRouteRequiresMatchingActiveVehicleAndLink() {
        FlyViewLinkController controller;
        QVERIFY(controller.selectProfile("cellular"));
        auto link = controller.currentLink();
        link->finishConnecting();
        Vehicle vehicle(7);
        vehicle.vehicleLinkManager()->links.append(link.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        QVERIFY(!controller.cellularControlReady());
        heartbeat(link, 7);
        QVERIFY(controller.cellularControlReady());

        Vehicle different(9);
        different.vehicleLinkManager()->links.append(link.get());
        MultiVehicleManager::instance()->setActiveVehicle(&different);
        QVERIFY(!controller.cellularControlReady());
        vehicle.vehicleLinkManager()->links.clear();
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        QVERIFY(!controller.cellularControlReady());
        vehicle.vehicleLinkManager()->links.append(link.get());
        controller._checkState();
        QVERIFY(controller.cellularControlReady());
        controller.shutdown();
        QVERIFY(!controller.cellularControlReady());
    }
    void confirmedSwitchRequiresHeartbeatAndReusesCandidate() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller(&status);
        heartbeat(local, 7);
        strength(status, 99, 4);
        QVERIFY(controller.weakSignalPromptVisible());
        controller.respondToWeakSignal(true);
        controller.respondToWeakSignal(true);
        auto tcp = controller._candidate;
        verifyCellularTcp(tcp);
        QCOMPARE(LinkManager::instance()->createCalls, 2);
        QVERIFY(controller.switching());
        QVERIFY(!controller.weakSignalPromptVisible());
        QCOMPARE(controller.selectedProfile(), QString("local"));
        strength(status, 100, 22);
        heartbeat(local, 7);
        QCOMPARE(controller._candidate, tcp);
        QCOMPARE(controller.videoUrl(), QString("rtsp://192.168.144.25:8554/main.264"));
        QCOMPARE(local->disconnectCalls, 0);
        tcp->finishConnecting();
        Vehicle vehicle(7);
        vehicle.vehicleLinkManager()->links.append(tcp.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        heartbeat(tcp, 7);
        QCOMPARE(local->disconnectCalls, 1);
        local->finishDisconnecting();
        controller._checkState();
        QCOMPARE(controller.selectedProfile(), QString("cellular"));
        QCOMPARE(controller.videoUrl(), QString("rtsp://119.45.168.211:52154/main.264"));
        QVERIFY(controller.cellularControlReady());
        strength(status, 1, -15);
        QVERIFY(!controller.weakSignalPromptVisible());
        QVERIFY(controller.selectProfile("local"));
        tcp->finishDisconnecting();
        controller._checkState();
        auto replacement = controller.currentLink();
        replacement->finishConnecting();
        heartbeat(replacement, 9);
        QVERIFY(controller.connected());
        QVERIFY(!controller.weakSignalPromptVisible()); // Active vehicle is still system 7.
        Vehicle nextVehicle(9);
        MultiVehicleManager::instance()->setActiveVehicle(&nextVehicle);
        QVERIFY(controller.weakSignalPromptVisible());
    }
    void lostHeartbeatAndWeakStrengthNeverAutoSwitch() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller(&status);
        heartbeat(local);
        strength(status, 1, 10);
        controller._heartbeatElapsed.invalidate();
        controller._checkState();
        QVERIFY(!controller.connected());
        QVERIFY(!controller.weakSignalPromptVisible());
        status.invalidate();
        controller._checkState();
        QVERIFY(!controller.weakSignalPromptVisible());
        strength(status, 0, 4);
        QVERIFY(controller.weakSignalPromptVisible());
        QCOMPARE(LinkManager::instance()->createCalls, 1);
        QCOMPARE(local->disconnectCalls, 0);
    }
    void noPromptOnExplicitCloseOrMissingLocal() {
        UniRcLinkStatus status;
        FlyViewLinkController controller(&status);
        strength(status, 20, -3);
        QVERIFY(!controller.weakSignalPromptVisible());
        auto local = addUdp("local", "192.168.144.125", 14550);
        heartbeat(local, 7);
        QVERIFY(controller.weakSignalPromptVisible());
        local->setProperty("customDisconnectRequested", true);
        local->finishDisconnecting();
        controller._checkState();
        QVERIFY(!controller.weakSignalPromptVisible());
        controller.respondToWeakSignal(true);
        QCOMPARE(LinkManager::instance()->createCalls, 1);
    }
    void lostTransportRetainsAircraftIdentityOnConfirmation() {
        UniRcLinkStatus status;
        auto local = addUdp("UDP Link (AutoConnect)", QString(), 0);
        FlyViewLinkController controller(&status);
        heartbeat(local, 7);
        strength(status, 60, 0);
        local->finishDisconnecting();
        controller._checkState();
        QVERIFY(controller.weakSignalPromptVisible());
        controller.respondToWeakSignal(true);
        auto tcp = controller._candidate;
        verifyCellularTcp(tcp);
        tcp->finishConnecting();
        heartbeat(tcp, 8);
        QVERIFY(controller.switchFailed());
        QVERIFY(!controller.cellularControlReady());
        QCOMPARE(tcp->disconnectCalls, 1);
    }
    void persistentRateAndQualitySettings() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        {
            FlyViewLinkController controller(&status);
            QCOMPARE(controller.qualityThreshold(), 4);
            QCOMPARE(controller.overrideRateHz(), 20);
            heartbeat(local);
            strength(status, 100, -14);
            controller.setQualityThreshold(-15);
            QVERIFY(!controller.weakSignalPromptVisible());
            strength(status, 100, -15);
            QVERIFY(controller.weakSignalPromptVisible());
            strength(status, 100, 30);
            controller.setQualityThreshold(30);
            QVERIFY(controller.weakSignalPromptVisible());
            controller.setQualityThreshold(-16);
            controller.setQualityThreshold(31);
            QCOMPARE(controller.qualityThreshold(), 30);
            QSignalSpy rate(&controller, &FlyViewLinkController::overrideRateHzChanged);
            for (int hz : {5, 10, 20, 50}) {
                controller.setOverrideRateHz(hz);
                QCOMPARE(controller.overrideRateHz(), hz);
            }
            controller.setOverrideRateHz(0);
            controller.setOverrideRateHz(25);
            QCOMPARE(rate.size(), 4);
        }
        FlyViewLinkController restored;
        QCOMPARE(restored.qualityThreshold(), 30);
        QCOMPARE(restored.overrideRateHz(), 50);
        QSettings().setValue("CustomFlyViewLink/qualityThreshold", "invalid");
        QSettings().setValue("CustomFlyViewLink/overrideRateHz", 33);
        FlyViewLinkController defaults;
        QCOMPARE(defaults.qualityThreshold(), 4);
        QCOMPARE(defaults.overrideRateHz(), 20);
    }
    void noSdkLeavesDisconnectedLocalSelected() {
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller;
        heartbeat(local);
        controller._heartbeatElapsed.invalidate();
        controller._checkState();
        QVERIFY(!controller.connected());
        QCOMPARE(controller.selectedProfile(), QString("local"));
        QCOMPARE(local->disconnectCalls, 0);
        QVERIFY(controller.selectProfile("cellular"));
        QVERIFY(controller._candidate);
        QCOMPARE(local->disconnectCalls, 0);
    }
    void lateHeartbeatAndLoss() {
        FlyViewLinkController controller;
        controller.selectProfile("cellular");
        auto link = controller.currentLink();
        link->finishConnecting();
        QTest::qWait(FlyViewLinkController::_connectTimeoutMs + 300);
        QVERIFY(!controller.switching());
        QVERIFY(!controller.connected());
        QVERIFY(LinkManager::instance()->containsLink(link.get()));
        heartbeat(link);
        QVERIFY(controller.connected());
        QTest::qWait(FlyViewLinkController::_heartbeatTimeoutMs + 300);
        QVERIFY(!controller.connected());
        heartbeat(link);
        QVERIFY(controller.connected());
    }
};

QTEST_GUILESS_MAIN(FlyViewLinkControllerTest)
#include "FlyViewLinkControllerTest.moc"
