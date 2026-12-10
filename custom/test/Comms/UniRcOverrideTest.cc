#include "UniRcOverrideController.h"

#include <QtCore/QCoreApplication>
#include <QtGui/QGuiApplication>
#include <QtTest/QtTest>
#include <cstring>

mavlink_status_t m_mavlink_status[MAVLINK_COMM_NUM_BUFFERS]{};
mavlink_status_t *mavlink_get_channel_status(uint8_t channel) { return &m_mavlink_status[channel]; }

namespace {
QVariantList sample(int value = 1500)
{
    QVariantList values;
    for (int i = 0; i < UniRcOverridePolicy::ChannelCount; ++i) values.append(value + i);
    return values;
}

void setApplicationActive(bool active)
{
    QMetaObject::invokeMethod(QCoreApplication::instance(), "applicationStateChanged", Qt::DirectConnection,
        Q_ARG(Qt::ApplicationState, active ? Qt::ApplicationActive : Qt::ApplicationInactive));
}

bool decode(const QByteArray &wire, mavlink_message_t &message, mavlink_rc_channels_override_t &packet)
{
    // Parse the actual bytes, including MAVLink CRC, separately from the sender.
    mavlink_reset_channel_status(MAVLINK_COMM_15);
    mavlink_status_t status{};
    bool complete = false;
    for (const char byte : wire) complete = mavlink_parse_char(MAVLINK_COMM_15, uint8_t(byte), &message, &status) || complete;
    if (!complete || message.msgid != MAVLINK_MSG_ID_RC_CHANNELS_OVERRIDE) return false;
    mavlink_msg_rc_channels_override_decode(&message, &packet);
    return true;
}
}

class UniRcOverrideTest : public QObject
{
    Q_OBJECT
private slots:
    void init() { std::memset(m_mavlink_status, 0, sizeof(m_mavlink_status)); }
    void policyFreshnessAndRate();
    void invalidSampleReleasesAllOwnedChannels();
    void onlyReadyRouteSendsAndUsesMavlink2();
    void changingTargetReleasesOldAndWaitsForFreshInput();
    void backgroundAndSdkLossReleaseWithoutReplayingSamples();
    void disconnectedLinkAndShutdownStopForwarding();
    void freshUnchangedSamplesKeepForwarding();
    void timerStopsWhenSdkStopsProducingSamples();
    void ch15ThresholdAndFreshness();
    void ch15OnlyChangedPositionRequestsMode();
    void ch15InvalidInputAndBackgroundResetBaseline();
    void ch15RouteChangesAndSdkTimeoutResetBaseline();
};

void UniRcOverrideTest::policyFreshnessAndRate()
{
    UniRcOverridePolicy policy;
    UniRcOverridePolicy::Input values{};
    values.fill(1500);
    QVERIFY(!policy.update(values, 0));
    QCOMPARE(policy.poll(0), UniRcOverridePolicy::Action::None);
    policy.setEnabled(true);
    QCOMPARE(policy.poll(0), UniRcOverridePolicy::Action::None);
    QVERIFY(policy.update(values, 0));
    QCOMPARE(policy.poll(0), UniRcOverridePolicy::Action::Channels);
    QCOMPARE(policy.poll(49), UniRcOverridePolicy::Action::None);
    QCOMPARE(policy.poll(50), UniRcOverridePolicy::Action::Channels);
    QCOMPARE(policy.poll(349), UniRcOverridePolicy::Action::Channels);
    QCOMPARE(policy.poll(350), UniRcOverridePolicy::Action::Release);
    QCOMPARE(policy.poll(400), UniRcOverridePolicy::Action::None);

    QVERIFY(policy.update(values, 400));
    QCOMPARE(policy.poll(400), UniRcOverridePolicy::Action::Channels);
    policy.setEnabled(false);
    QCOMPARE(policy.poll(401), UniRcOverridePolicy::Action::Release);
    policy.setEnabled(true);
    QCOMPARE(policy.poll(450), UniRcOverridePolicy::Action::None);
    QVERIFY(policy.update(values, 500));
    QCOMPARE(policy.poll(499), UniRcOverridePolicy::Action::None);
}

void UniRcOverrideTest::invalidSampleReleasesAllOwnedChannels()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    controller.setRoute(link, 42, 1, true);
    auto values = sample();
    controller.updateChannels(values);
    QCOMPARE(link->writes.size(), 1);
    values[4] = 0;
    controller.updateChannels(values);
    QCOMPARE(link->writes.size(), 2);
    QVERIFY(!controller.forwarding());
    mavlink_message_t message{};
    mavlink_rc_channels_override_t packet{};
    QVERIFY(decode(link->writes.last(), message, packet));
    QCOMPARE(packet.chan1_raw, uint16_t(0)); QCOMPARE(packet.chan8_raw, uint16_t(0));
    QCOMPARE(packet.chan9_raw, uint16_t(65534)); QCOMPARE(packet.chan16_raw, uint16_t(65534));
    QCOMPARE(packet.chan17_raw, uint16_t(65535)); QCOMPARE(packet.chan18_raw, uint16_t(65535));
    controller.updateChannels(QVariantList{});
    QCOMPARE(link->writes.size(), 2);
    values = sample(); values[0] = 1500.5;
    controller.updateChannels(values);
    QCOMPARE(link->writes.size(), 2);
}

void UniRcOverrideTest::onlyReadyRouteSendsAndUsesMavlink2()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    auto unrelated = std::make_shared<LinkInterface>();
    for (const auto target : {0, -1, 256}) {
        controller.setRoute(link, target, 1, true);
        controller.updateChannels(sample());
        QVERIFY(link->writes.isEmpty());
    }
    controller.setRoute(link, 42, 1, false);
    controller.updateChannels(sample());
    QVERIFY(link->writes.isEmpty());
    link->logReplay = true;
    controller.setRoute(link, 42, 1, true);
    controller.updateChannels(sample());
    QVERIFY(link->writes.isEmpty());
    link->logReplay = false;
    controller.setRoute(link, 42, 1, true);
    QVERIFY(link->writes.isEmpty());
    m_mavlink_status[0].flags = MAVLINK_STATUS_FLAG_OUT_MAVLINK1;
    m_mavlink_status[0].current_tx_seq = 27;
    controller.updateChannels(sample(1050));
    QCOMPARE(link->writes.size(), 1);
    QVERIFY(controller.forwarding());
    QVERIFY(unrelated->writes.isEmpty());
    QCOMPARE(m_mavlink_status[0].flags, uint8_t(MAVLINK_STATUS_FLAG_OUT_MAVLINK1));
    QCOMPARE(m_mavlink_status[0].current_tx_seq, uint8_t(28));
    mavlink_message_t message{};
    mavlink_rc_channels_override_t packet{};
    QVERIFY(decode(link->writes.first(), message, packet));
    QCOMPARE(message.magic, uint8_t(MAVLINK_STX));
    QCOMPARE(message.seq, uint8_t(27));
    QCOMPARE(message.sysid, uint8_t(243));
    QCOMPARE(message.compid, uint8_t(190));
    QCOMPARE(packet.target_system, uint8_t(42));
    QCOMPARE(packet.target_component, uint8_t(1));
    const uint16_t decoded[] = {packet.chan1_raw, packet.chan2_raw, packet.chan3_raw, packet.chan4_raw,
        packet.chan5_raw, packet.chan6_raw, packet.chan7_raw, packet.chan8_raw,
        packet.chan9_raw, packet.chan10_raw, packet.chan11_raw, packet.chan12_raw,
        packet.chan13_raw, packet.chan14_raw, packet.chan15_raw, packet.chan16_raw};
    for (int i = 0; i < 16; ++i) QCOMPARE(decoded[i], uint16_t(1050 + i));
    QCOMPARE(packet.chan17_raw, uint16_t(65535)); QCOMPARE(packet.chan18_raw, uint16_t(65535));
    auto corrupt = link->writes.first(); corrupt[10] = char(uint8_t(corrupt[10]) ^ 1);
    QVERIFY(!decode(corrupt, message, packet));
}

void UniRcOverrideTest::changingTargetReleasesOldAndWaitsForFreshInput()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto oldLink = std::make_shared<LinkInterface>();
    auto newLink = std::make_shared<LinkInterface>(); newLink->channel = 1;
    controller.setRoute(oldLink, 42, 1, true);
    controller.updateChannels(sample());
    controller.setRoute(oldLink, 42, 1, true);
    QVERIFY(controller.forwarding());
    QCOMPARE(oldLink->writes.size(), 1); // heartbeat/UI updates must not reset the route
    controller.setRoute(newLink, 43, 1, true);
    QCOMPARE(oldLink->writes.size(), 2);
    QVERIFY(newLink->writes.isEmpty());
    QVERIFY(!controller.forwarding());
    mavlink_message_t message{};
    mavlink_rc_channels_override_t packet{};
    QVERIFY(decode(oldLink->writes.last(), message, packet));
    QCOMPARE(packet.target_system, uint8_t(42)); QCOMPARE(packet.chan1_raw, uint16_t(0));
    controller.updateChannels(sample(1600));
    QCOMPARE(newLink->writes.size(), 1);
    QVERIFY(decode(newLink->writes.last(), message, packet));
    QCOMPARE(packet.target_system, uint8_t(43)); QCOMPARE(packet.chan1_raw, uint16_t(1600));
    controller.clearRoute();
    QCOMPARE(newLink->writes.size(), 2);
    controller.updateChannels(sample());
    QCOMPARE(newLink->writes.size(), 2);
}

void UniRcOverrideTest::backgroundAndSdkLossReleaseWithoutReplayingSamples()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    controller.setRoute(link, 42, 1, true);
    controller.updateChannels(sample());
    setApplicationActive(false);
    QCOMPARE(link->writes.size(), 2);
    QVERIFY(!controller.forwarding());
    controller.updateChannels(sample(1600));
    setApplicationActive(true);
    QCOMPARE(link->writes.size(), 2);
    controller.updateChannels(sample(1700));
    QCOMPARE(link->writes.size(), 3);
    controller.invalidateChannels();
    QCOMPARE(link->writes.size(), 4);
    QVERIFY(!controller.forwarding());
    controller.invalidateChannels();
    QCOMPARE(link->writes.size(), 4);
}

void UniRcOverrideTest::disconnectedLinkAndShutdownStopForwarding()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    controller.setRoute(link, 42, 1, true);
    controller.updateChannels(sample());
    link->drop();
    QVERIFY(!controller.forwarding());
    controller.updateChannels(sample());
    QCOMPARE(link->writes.size(), 1); // a closed transport cannot deliver a release
    link->connected = true;
    controller.setRoute(link, 42, 1, true);
    QCOMPARE(link->writes.size(), 1);
    controller.updateChannels(sample());
    QCOMPARE(link->writes.size(), 2);
    controller.shutdown();
    QCOMPARE(link->writes.size(), 3);
    controller.updateChannels(sample());
    QCOMPARE(link->writes.size(), 3);
}

void UniRcOverrideTest::freshUnchangedSamplesKeepForwarding()
{
    UniRcOverridePolicy policy;
    UniRcOverridePolicy::Input values{}; values.fill(1500);
    policy.setEnabled(true);
    for (int now = 0; now < 1000; now += 50) {
        QVERIFY(policy.update(values, now));
        QCOMPARE(policy.poll(now), UniRcOverridePolicy::Action::Channels);
    }
    QCOMPARE(policy.poll(1299), UniRcOverridePolicy::Action::Channels);
    QCOMPARE(policy.poll(1300), UniRcOverridePolicy::Action::Release);
    QCOMPARE(policy.poll(1500), UniRcOverridePolicy::Action::None);
}

void UniRcOverrideTest::timerStopsWhenSdkStopsProducingSamples()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    controller.setRoute(link, 42, 1, true);
    controller.updateChannels(sample());
    QVERIFY(controller.forwarding());
    QTRY_VERIFY_WITH_TIMEOUT(!controller.forwarding(), 1000);
    mavlink_message_t message{};
    mavlink_rc_channels_override_t packet{};
    QVERIFY(decode(link->writes.last(), message, packet));
    QCOMPARE(packet.chan1_raw, uint16_t(0));
    QCOMPARE(packet.chan16_raw, uint16_t(65534));
    const auto count = link->writes.size();
    QTest::qWait(100);
    QCOMPARE(link->writes.size(), count);
}

void UniRcOverrideTest::ch15ThresholdAndFreshness()
{
    UniRcFlightModePolicy policy;
    using Action = UniRcFlightModePolicy::Action;
    QCOMPARE(policy.update(1500, 0), Action::None);
    QCOMPARE(policy.update(1700, 10), Action::None);
    QCOMPARE(policy.update(1501, 20), Action::None);
    QCOMPARE(policy.update(1500, 30), Action::None);
    QCOMPARE(policy.update(1499, 40), Action::Return);
    QCOMPARE(policy.update(1200, 50), Action::None);
    QCOMPARE(policy.update(1700, 60), Action::Hold);
    QCOMPARE(policy.update(1200, 409), Action::Return); // 349 ms is still fresh
    QCOMPARE(policy.update(1700, 759), Action::None); // 350 ms starts a new session
    QCOMPARE(policy.update(1200, 760), Action::Return);
    QCOMPARE(policy.update(1700, 759), Action::None); // clock regression also re-baselines
    QCOMPARE(policy.update(1200, 760), Action::Return);
    QCOMPARE(policy.update(899, 761), Action::None);
    QCOMPARE(policy.update(1700, 762), Action::None);
    QCOMPARE(policy.update(2101, 763), Action::None);
    QCOMPARE(policy.update(1200, 764), Action::None);
    policy.invalidate();
    QCOMPARE(policy.update(1700, 765), Action::None);
    QCOMPARE(policy.update(1200, 766), Action::Return);
}

void UniRcOverrideTest::ch15OnlyChangedPositionRequestsMode()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    QSignalSpy requests(&controller, &UniRcOverrideController::flightModeRequested);
    auto values = sample();
    values[14] = 1700;
    controller.updateChannels(values);
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 0); // no selected 4G route
    controller.setRoute(link, 42, 1, true);
    values[14] = 1500;
    controller.updateChannels(values);
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 0);
    controller.setRoute(link, 42, 1, true); // regular heartbeat keeps this baseline
    values[13] = 1200; values[15] = 1200; // CH14/16 cannot trigger CH15 actions
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 0);
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    QCOMPARE(requests.at(0).at(0).toBool(), true);
    for (int i = 0; i < 10; ++i) controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    values[14] = 1500;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 2);
    QCOMPARE(requests.at(1).at(0).toBool(), false);
}

void UniRcOverrideTest::ch15InvalidInputAndBackgroundResetBaseline()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    controller.setRoute(link, 42, 1, true);
    QSignalSpy requests(&controller, &UniRcOverrideController::flightModeRequested);
    auto values = sample(); values[14] = 1700;
    controller.updateChannels(values);
    values[0] = 0; values[14] = 1200;
    controller.updateChannels(values);
    values[0] = 1500;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 0);
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    controller.updateChannels(QVariantList{});
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    values[14] = 1700.5;
    controller.updateChannels(values);
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    setApplicationActive(false);
    values[14] = 1200;
    controller.updateChannels(values);
    setApplicationActive(true);
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 2);
    controller.invalidateChannels();
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 2);
    controller.invalidateChannels();
    link->channelSet = false;
    values[14] = 1700;
    controller.updateChannels(values);
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 2); // transport cannot encode/send the RC session
    link->channelSet = true;
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 2);
}

void UniRcOverrideTest::ch15RouteChangesAndSdkTimeoutResetBaseline()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto first = std::make_shared<LinkInterface>();
    auto second = std::make_shared<LinkInterface>(); second->channel = 1;
    controller.setRoute(first, 42, 1, true);
    QSignalSpy requests(&controller, &UniRcOverrideController::flightModeRequested);
    auto values = sample(); values[14] = 1700;
    controller.updateChannels(values);
    controller.setRoute(second, 43, 1, true);
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 0);
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!controller.forwarding(), 1000);
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    second->drop();
    second->connected = true;
    controller.setRoute(second, 43, 1, true);
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 1);
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 2);
    controller.shutdown();
    values[14] = 1700;
    controller.updateChannels(values);
    QCOMPARE(requests.count(), 2);
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    UniRcOverrideTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "UniRcOverrideTest.moc"
