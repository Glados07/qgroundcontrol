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
    static SharedLinkInterfacePtr addUdp(const QString& name, const QString& host, quint16 port, quint16 localPort = 14550) {
        auto config = std::make_shared<UDPConfiguration>(name);
        config->setLocalPort(localPort);
        if (!host.isEmpty()) config->addHost(host, port);
        SharedLinkConfigurationPtr base = config;
        LinkManager::instance()->createConnectedLink(base);
        auto link = LinkManager::instance()->sharedLinkInterfacePointerForLink(config->link());
        link->finishConnecting();
        return link;
    }
    static void heartbeat(const SharedLinkInterfacePtr& link, int system = 1, int component = 1, int type = MAV_TYPE_QUADROTOR,
                          uint8_t baseMode = 0, uint32_t customMode = 0, int autopilot = MAV_AUTOPILOT_PX4) {
        mavlink_message_t message{};
        mavlink_msg_heartbeat_pack(system, component, &message, type, autopilot, baseMode, customMode, MAV_STATE_STANDBY);
        emit MAVLinkProtocol::instance()->messageReceived(link.get(), message);
    }
    static bool decodeMode(const QByteArray& wire, mavlink_message_t& message, mavlink_set_mode_t& mode) {
        mavlink_reset_channel_status(MAVLINK_COMM_15);
        mavlink_status_t status{};
        bool complete = false;
        for (const char byte : wire) complete = mavlink_parse_char(MAVLINK_COMM_15, uint8_t(byte), &message, &status) || complete;
        if (!complete || message.msgid != MAVLINK_MSG_ID_SET_MODE) return false;
        mavlink_msg_set_mode_decode(&message, &mode);
        return true;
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
    void switchWaitsForDisconnectAndPreservesUnrelatedLinks() {
        auto local = addUdp("local", "192.168.144.125", 14550);
        auto other = addUdp("other", "10.0.0.4", 15000, 15000);
        FlyViewLinkController controller;
        int releaseSignals = 0;
        connect(&controller, &FlyViewLinkController::overrideRouteAboutToChange, this, [&]() {
            ++releaseSignals;
            if (releaseSignals == 1) QCOMPARE(local->disconnectCalls, 0);
        });
        QVERIFY(controller.selectProfile("cellular"));
        QCOMPARE(local->disconnectCalls, 1);
        QCOMPARE(other->disconnectCalls, 0);
        QCOMPARE(LinkManager::instance()->createCalls, 2);
        QVERIFY(!controller.selectProfile("cellular"));
        local->finishDisconnecting();
        controller._checkState();
        auto cellular = controller.currentLink();
        QVERIFY(cellular);
        QCOMPARE(LinkManager::instance()->createCalls, 3);
        auto config = qobject_cast<const UDPConfiguration*>(cellular->linkConfiguration().get());
        QCOMPARE(config->localPort(), quint16(0));
        QCOMPARE(config->targetHosts().size(), 1);
        QCOMPARE(config->targetHosts().first()->address, QHostAddress("119.45.168.211"));
        QCOMPARE(config->targetHosts().first()->port, quint16(62154));
        cellular->finishConnecting();
        QVERIFY(!controller.connected());
        QCOMPARE(controller.videoUrl(), QString("rtsp://119.45.168.211:52154/main.264"));
        heartbeat(other);
        heartbeat(cellular, 1, MAV_COMP_ID_CAMERA);
        heartbeat(cellular, 1, 1, MAV_TYPE_GCS);
        QVERIFY(!controller.connected());
        heartbeat(cellular, 7);
        QVERIFY(controller.connected());
        QVERIFY(!controller.cellularControlReady());
        Vehicle vehicle(7);
        vehicle.vehicleLinkManager()->links.append(cellular.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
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
        QVERIFY(!controller.currentLink()->linkConfiguration()->property("customFixedPeer").toBool());
        QCOMPARE(controller.videoUrl(), QString("rtsp://192.168.144.25:8554/main.264"));
        QCOMPARE(other->disconnectCalls, 0);
        controller.shutdown();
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
        link->finishConnecting();
        emit link->communicationError("UDP", "bind failed");
        QVERIFY(!controller.switching());
        QVERIFY(!controller.connected());
    }
    void adoptedCellularMustBeSelectedBeforeRcForwarding() {
        auto external = addUdp("existing 4G", "119.45.168.211", 62154, 0);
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
        auto fixed = controller.currentLink();
        fixed->finishConnecting();
        vehicle.vehicleLinkManager()->links.append(fixed.get());
        heartbeat(fixed);
        QVERIFY(controller.cellularControlReady());
        controller.shutdown();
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
    void ch15ModeWireUsesOnlySelected4GLink() {
        auto other = addUdp("other", "10.0.0.4", 15000, 15000);
        FlyViewLinkController controller;
        QVERIFY(!controller.requestFlightMode(true));
        QVERIFY(controller.selectProfile("cellular"));
        auto link = controller.currentLink();
        link->channel = 2;
        link->finishConnecting();
        Vehicle vehicle(7);
        vehicle.vehicleLinkManager()->links = {other.get(), link.get()};
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        QVERIFY(!controller.requestFlightMode(true)); // no heartbeat yet
        const uint8_t originalBase = MAV_MODE_FLAG_SAFETY_ARMED | MAV_MODE_FLAG_STABILIZE_ENABLED;
        heartbeat(link, 7, 1, MAV_TYPE_QUADROTOR, originalBase);
        QVERIFY(controller.cellularControlReady());
        m_mavlink_status[2].current_tx_seq = 23;
        QVERIFY(controller.requestFlightMode(true));
        QCOMPARE(link->writes.size(), 1);
        QVERIFY(other->writes.isEmpty());
        mavlink_message_t message{};
        mavlink_set_mode_t mode{};
        QVERIFY(decodeMode(link->writes.last(), message, mode));
        QCOMPARE(message.sysid, uint8_t(243));
        QCOMPARE(message.compid, uint8_t(190));
        QCOMPARE(message.seq, uint8_t(23));
        QCOMPARE(mode.target_system, uint8_t(7));
        QCOMPARE(mode.base_mode, uint8_t(originalBase | MAV_MODE_FLAG_CUSTOM_MODE_ENABLED));
        QCOMPARE(mode.custom_mode, uint32_t(0x05040000));
        QVERIFY(controller._modeRequestElapsed.isValid());
        QCOMPARE(controller._requestedCustomMode, uint32_t(0x05040000));
        QVERIFY(controller.requestFlightMode(false));
        QCOMPARE(link->writes.size(), 2);
        QVERIFY(decodeMode(link->writes.last(), message, mode));
        QCOMPARE(message.seq, uint8_t(24));
        QCOMPARE(mode.custom_mode, uint32_t(0x03040000));
        auto corrupt = link->writes.last(); corrupt[10] = char(uint8_t(corrupt[10]) ^ 1);
        QVERIFY(!decodeMode(corrupt, message, mode));
        QVERIFY(controller.selectProfile("local"));
        QVERIFY(!controller.requestFlightMode(true));
        QVERIFY(!controller._modeRequestElapsed.isValid());
        link->finishDisconnecting();
        controller._checkState();
        auto local = controller.currentLink();
        local->finishConnecting();
        vehicle.vehicleLinkManager()->links.append(local.get());
        heartbeat(local, 7);
        QVERIFY(!controller.requestFlightMode(true));
        QVERIFY(local->writes.isEmpty());
        QVERIFY(other->writes.isEmpty());
        QCOMPARE(link->writes.size(), 2);
    }
    void ch15ModeGuardsAndSendFailure() {
        FlyViewLinkController controller;
        controller.selectProfile("cellular");
        auto link = controller.currentLink(); link->finishConnecting();
        Vehicle vehicle;
        vehicle.vehicleLinkManager()->links.append(link.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        heartbeat(link);
        QVERIFY(controller.cellularControlReady());
        vehicle.firmware = MAV_AUTOPILOT_ARDUPILOTMEGA;
        QVERIFY(!controller.requestFlightMode(true));
        vehicle.firmware = MAV_AUTOPILOT_PX4;
        vehicle.firmwarePlugin()->modeAvailable = false;
        QVERIFY(!controller.requestFlightMode(false));
        vehicle.firmwarePlugin()->modeAvailable = true;
        link->channelSet = false;
        QVERIFY(!controller.requestFlightMode(true));
        link->channelSet = true;
        vehicle.failSend = true;
        QVERIFY(!controller.requestFlightMode(false));
        QVERIFY(!controller._modeRequestElapsed.isValid());
        vehicle.failSend = false;
        Vehicle different(9);
        different.vehicleLinkManager()->links.append(link.get());
        MultiVehicleManager::instance()->setActiveVehicle(&different);
        QVERIFY(!controller.requestFlightMode(true));
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        vehicle.vehicleLinkManager()->links.clear();
        QVERIFY(!controller.requestFlightMode(true));
        QVERIFY(link->writes.isEmpty());
        vehicle.vehicleLinkManager()->links.append(link.get());
        heartbeat(link);
        QVERIFY(controller.requestFlightMode(true));
        controller._heartbeatElapsed.invalidate();
        QVERIFY(!controller.requestFlightMode(false)); // recheck freshness before sending, even between timer ticks
        QVERIFY(!controller._modeRequestElapsed.isValid());
        controller.shutdown();
        QVERIFY(!controller.requestFlightMode(false));
        QVERIFY(!controller._modeRequestElapsed.isValid());
        QCOMPARE(link->writes.size(), 1);
    }
    void ch15ModeConfirmedOnlyByMatchingHeartbeat() {
        auto other = addUdp("other", "10.0.0.4", 15000, 15000);
        FlyViewLinkController controller;
        controller.selectProfile("cellular");
        auto link = controller.currentLink(); link->finishConnecting();
        Vehicle vehicle;
        vehicle.vehicleLinkManager()->links.append(link.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        heartbeat(link);
        QVERIFY(controller.requestFlightMode(true));
        heartbeat(other, 1, 1, MAV_TYPE_QUADROTOR, 1, 0x05040000);
        QVERIFY(controller._modeRequestElapsed.isValid());
        heartbeat(link, 1, MAV_COMP_ID_CAMERA, MAV_TYPE_QUADROTOR, 1, 0x05040000);
        QVERIFY(controller._modeRequestElapsed.isValid());
        heartbeat(link, 1, 1, MAV_TYPE_GCS, 1, 0x05040000);
        QVERIFY(controller._modeRequestElapsed.isValid());
        heartbeat(link, 1, 1, MAV_TYPE_QUADROTOR, 0, 0x05040000);
        QVERIFY(controller._modeRequestElapsed.isValid());
        heartbeat(link, 1, 1, MAV_TYPE_QUADROTOR, 1, 0x03040000);
        QVERIFY(controller._modeRequestElapsed.isValid());
        heartbeat(link, 1, 1, MAV_TYPE_QUADROTOR, 1, 0x05040000, MAV_AUTOPILOT_ARDUPILOTMEGA);
        QVERIFY(controller._modeRequestElapsed.isValid());
        heartbeat(link, 1, 1, MAV_TYPE_QUADROTOR, 1, 0x05040000);
        QVERIFY(!controller._modeRequestElapsed.isValid());
        QCOMPARE(link->writes.size(), 1);
        QVERIFY(controller.requestFlightMode(false));
        // Keep receiving Return so the link stays live while Hold confirmation times out.
        QElapsedTimer elapsed; elapsed.start();
        while (elapsed.elapsed() < FlyViewLinkController::_modeConfirmationTimeoutMs + 300) {
            heartbeat(link, 1, 1, MAV_TYPE_QUADROTOR, 1, 0x05040000);
            QTest::qWait(100);
        }
        controller._checkState();
        QVERIFY(controller.connected());
        QVERIFY(!controller._modeRequestElapsed.isValid());
        QCOMPARE(link->writes.size(), 2); // no retry on lack of confirmation
        QVERIFY(controller.requestFlightMode(true));
        heartbeat(link, 2); // conflicting aircraft removes the route and pending request
        QVERIFY(!controller._modeRequestElapsed.isValid());
        QVERIFY(!controller.requestFlightMode(false));
        QCOMPARE(link->writes.size(), 3);
    }
    void weakSignalBeforeLossSwitchesOnceAndKeepsAircraft() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller(&status);
        strength(status, 20);
        controller._checkState();
        QCOMPARE(controller.selectedProfile(), QString("local")); // no initial heartbeat
        heartbeat(local, 7);
        QTest::qWait(2200);
        strength(status, 20); // same 0x44 value refreshes its expiry without a notify
        controller._checkState();
        QVERIFY(controller.connected());
        QCOMPARE(local->disconnectCalls, 0);
        QTRY_COMPARE_WITH_TIMEOUT(local->disconnectCalls, 1, 2800);
        QCOMPARE(controller.selectedProfile(), QString("cellular"));
        QVERIFY(controller.switching());
        controller._checkState();
        QCOMPARE(local->disconnectCalls, 1);
        local->finishDisconnecting();
        controller._checkState();
        auto cellular = controller.currentLink();
        QVERIFY(cellular && cellular->linkConfiguration()->property("customFixedPeer").toBool());
        QCOMPARE(controller.communicationEndpoint(), QString("119.45.168.211:62154"));
        QCOMPARE(controller.videoUrl(), QString("rtsp://119.45.168.211:52154/main.264"));
        cellular->finishConnecting();
        Vehicle vehicle(7);
        vehicle.vehicleLinkManager()->links.append(cellular.get());
        MultiVehicleManager::instance()->setActiveVehicle(&vehicle);
        QVERIFY(!controller.cellularControlReady());
        heartbeat(cellular, 7);
        QVERIFY(controller.cellularControlReady());
        strength(status, 95);
        controller._checkState();
        QCOMPARE(controller.selectedProfile(), QString("cellular"));
        strength(status, 0);
        controller._heartbeatElapsed.invalidate();
        controller._checkState();
        QVERIFY(!controller.cellularControlReady());
        QCOMPARE(LinkManager::instance()->createCalls, 2);
        QCOMPARE(cellular->disconnectCalls, 0);
    }
    void lossBeforeWeakSignalUsesOnlyFreshStrength() {
        UniRcLinkStatus status;
        FlyViewLinkController controller(&status);
        QVERIFY(controller.selectProfile("local"));
        auto local = controller.currentLink();
        local->finishConnecting();
        heartbeat(local);
        controller._heartbeatElapsed.invalidate();
        controller._checkState();
        QVERIFY(!controller.connected());
        QCOMPARE(local->disconnectCalls, 0); // no 0x44 sample
        strength(status, 21, -15);
        controller._checkState();
        QCOMPARE(local->disconnectCalls, 0); // quality is not strength
        status.invalidate();
        controller._checkState();
        QCOMPARE(local->disconnectCalls, 0); // unavailable zero
        strength(status, 0, 30);
        controller._checkState();
        QCOMPARE(local->disconnectCalls, 1); // measured zero
    }
    void simultaneousSilenceDoesNotReuseStaleWeakSignal() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller(&status);
        heartbeat(local);
        strength(status, 18);
        // Force the state check before the queued expiry callback.
        QTest::qSleep(FlyViewLinkController::_heartbeatTimeoutMs + 50);
        controller._checkState();
        QVERIFY(!controller.connected());
        QVERIFY(!status.hasFreshSample());
        QCOMPARE(local->disconnectCalls, 0);
        heartbeat(local);
        strength(status, 18);
        controller._checkState();
        QVERIFY(controller.connected()); // local recovered before a fresh low reading
        QCOMPARE(local->disconnectCalls, 0);
    }
    void unexpectedTransportLossRequiresSameSystemOn4G() {
        UniRcLinkStatus status;
        auto local = addUdp("UDP Link (AutoConnect)", QString(), 0);
        FlyViewLinkController controller(&status);
        heartbeat(local, 7);
        strength(status, 17);
        emit local->communicationError("UDP", "transient");
        controller._checkState();
        QCOMPARE(local->disconnectCalls, 0);
        local->finishDisconnecting();
        controller._checkState();
        QCOMPARE(controller.selectedProfile(), QString("cellular"));
        auto cellular = controller.currentLink();
        QVERIFY(cellular);
        cellular->finishConnecting();
        Vehicle other(8);
        other.vehicleLinkManager()->links.append(cellular.get());
        MultiVehicleManager::instance()->setActiveVehicle(&other);
        heartbeat(cellular, 8);
        QVERIFY(!controller.connected());
        QVERIFY(!controller.cellularControlReady());
        QVERIFY(!controller.requestFlightMode(true));
        QVERIFY(cellular->writes.isEmpty());
    }
    void explicitCloseAndConflictingAircraftDoNotFailOver() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller(&status);
        strength(status, 10);
        heartbeat(local, 7);
        local->setProperty("customDisconnectRequested", true);
        local->finishDisconnecting();
        controller._checkState();
        QCOMPARE(controller.selectedProfile(), QString("local"));
        QVERIFY(!controller.currentLink());
        auto replacement = addUdp("local", "192.168.144.125", 14550);
        heartbeat(replacement, 7);
        heartbeat(replacement, 8);
        controller._heartbeatElapsed.invalidate();
        controller._checkState();
        QVERIFY(!controller.connected());
        QCOMPARE(replacement->disconnectCalls, 0);
        QCOMPARE(controller.selectedProfile(), QString("local"));
    }
    void manualReturnToLocalNeedsANewHeartbeat() {
        UniRcLinkStatus status;
        auto local = addUdp("local", "192.168.144.125", 14550);
        FlyViewLinkController controller(&status);
        heartbeat(local, 7);
        strength(status, 15);
        local->finishDisconnecting();
        controller._checkState();
        auto cellular = controller.currentLink();
        QVERIFY(cellular);
        cellular->finishConnecting();
        heartbeat(cellular, 7);
        QVERIFY(controller.connected());
        QVERIFY(controller.selectProfile("local"));
        cellular->finishDisconnecting();
        controller._checkState();
        auto replacement = controller.currentLink();
        QVERIFY(replacement);
        replacement->finishConnecting();
        controller._checkState();
        QCOMPARE(controller.selectedProfile(), QString("local"));
        QCOMPARE(controller.videoUrl(), QString("rtsp://192.168.144.25:8554/main.264"));
        QCOMPARE(replacement->disconnectCalls, 0);
        heartbeat(replacement, 9);
        QVERIFY(controller.connected()); // manual selection removed the previous identity constraint
        controller._heartbeatElapsed.invalidate();
        controller._checkState();
        QCOMPARE(controller.selectedProfile(), QString("cellular"));
        QCOMPARE(replacement->disconnectCalls, 1);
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
        QCOMPARE(local->disconnectCalls, 1);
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
