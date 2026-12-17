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
    for (const char byte : wire) {
        if (complete) return false; // A write must contain exactly one frame.
        complete = mavlink_parse_char(MAVLINK_COMM_15, uint8_t(byte), &message, &status) == MAVLINK_FRAMING_OK;
    }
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
    void selectableFrameRates_data();
    void selectableFrameRates();
    void rateChangeUsesLastOutputAndRespectsExpiry();
    void liveRateChangeKeepsRouteAndLatestSample();
    void invalidSampleReleasesAllOwnedChannels();
    void onlyReadyRouteSendsAndUsesMavlink2();
    void changingTargetReleasesOldAndWaitsForFreshInput();
    void backgroundAndSdkLossReleaseWithoutReplayingSamples();
    void disconnectedLinkAndShutdownStopForwarding();
    void freshUnchangedSamplesKeepForwarding();
    void timerStopsWhenSdkStopsProducingSamples();
    void ch15ChangesOnlySendRawOverrides();
};

void UniRcOverrideTest::policyFreshnessAndRate()
{
    UniRcOverridePolicy policy;
    QCOMPARE(policy.periodMs(), 50);
    QCOMPARE(policy.nextWakeupMs(0), 0);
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

void UniRcOverrideTest::selectableFrameRates_data()
{
    QTest::addColumn<int>("hz");
    QTest::addColumn<int>("periodMs");
    QTest::newRow("5 Hz") << 5 << 200;
    QTest::newRow("10 Hz") << 10 << 100;
    QTest::newRow("20 Hz") << 20 << 50;
    QTest::newRow("50 Hz") << 50 << 20;
}

void UniRcOverrideTest::selectableFrameRates()
{
    QFETCH(int, hz);
    QFETCH(int, periodMs);
    UniRcOverridePolicy policy;
    policy.setFrameRateHz(hz);
    QCOMPARE(policy.periodMs(), periodMs);
    policy.setEnabled(true);
    UniRcOverridePolicy::Input values{};
    int sends = 0;
    // Simulate a 20 Hz SDK and the independent single-shot sender for one second.
    int wake = 0;
    for (int ms = 0; ms < 1000; ++ms) {
        if (ms % 50 == 0) {
            values.fill(1000 + ms);
            QVERIFY(policy.update(values, ms));
        } else if (ms != wake) {
            continue;
        }
        if (ms % periodMs == 0) {
            QCOMPARE(policy.poll(ms), UniRcOverridePolicy::Action::Channels);
            const auto packet = policy.packet(42, 1, false);
            QCOMPARE(packet.chan1_raw, uint16_t(1000 + ms / 50 * 50));
            ++sends;
        }
        QCOMPARE(policy.poll(ms), UniRcOverridePolicy::Action::None);
        wake = ms + policy.nextWakeupMs(ms);
        QCOMPARE(wake, (ms / periodMs + 1) * periodMs);
    }
    QCOMPARE(sends, hz);
}

void UniRcOverrideTest::rateChangeUsesLastOutputAndRespectsExpiry()
{
    UniRcOverridePolicy policy;
    UniRcOverridePolicy::Input values{};
    values.fill(1500);
    policy.setEnabled(true);
    QVERIFY(policy.update(values, 0));
    QCOMPARE(policy.poll(0), UniRcOverridePolicy::Action::Channels);
    QVERIFY(policy.setFrameRateHz(50));
    QCOMPARE(policy.nextWakeupMs(10), 10);
    QCOMPARE(policy.poll(19), UniRcOverridePolicy::Action::None);
    QCOMPARE(policy.poll(20), UniRcOverridePolicy::Action::Channels);
    // A late wake sends only one latest frame and starts a new period.
    QCOMPARE(policy.poll(105), UniRcOverridePolicy::Action::Channels);
    QCOMPARE(policy.poll(106), UniRcOverridePolicy::Action::None);
    QCOMPARE(policy.nextWakeupMs(106), 19);
    QVERIFY(policy.setFrameRateHz(5));
    for (int hz : {-1, 0, 1, 15, 25, 51}) QVERIFY(!policy.setFrameRateHz(hz));
    QCOMPARE(policy.periodMs(), 200);
    QCOMPARE(policy.poll(304), UniRcOverridePolicy::Action::None);
    QCOMPARE(policy.poll(305), UniRcOverridePolicy::Action::Channels);
    QCOMPARE(policy.nextWakeupMs(305), 45);
    QVERIFY(policy.setFrameRateHz(50));
    QCOMPARE(policy.poll(350), UniRcOverridePolicy::Action::Release);
    QCOMPARE(policy.nextWakeupMs(350), 0);
    QCOMPARE(policy.poll(351), UniRcOverridePolicy::Action::None);
}

void UniRcOverrideTest::liveRateChangeKeepsRouteAndLatestSample()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    controller.setFrameRateHz(5);
    controller.setRoute(link, 42, 1, true);
    QVERIFY(link->writes.isEmpty());
    controller.updateChannels(sample(1100));
    QCOMPARE(link->writes.size(), 1);
    QTest::qSleep(60);
    controller.updateChannels(sample(1600));
    QCOMPARE(link->writes.size(), 1);
    controller.setFrameRateHz(50);
    QCOMPARE(link->writes.size(), 2);
    QVERIFY(controller.forwarding());
    QTRY_VERIFY_WITH_TIMEOUT(link->writes.size() >= 4, 250);
    mavlink_message_t message{};
    mavlink_rc_channels_override_t packet{};
    for (int i = 1; i < link->writes.size(); ++i) {
        QVERIFY(decode(link->writes.at(i), message, packet));
        QCOMPARE(packet.chan1_raw, uint16_t(1600));
    }
    controller.setFrameRateHz(5);
    controller.invalidateChannels();
    QVERIFY(!controller.forwarding());
    QVERIFY(decode(link->writes.last(), message, packet));
    QCOMPARE(packet.chan1_raw, uint16_t(0));
    const auto count = link->writes.size();
    controller.setFrameRateHz(50);
    QTest::qWait(65);
    QCOMPARE(link->writes.size(), count);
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

void UniRcOverrideTest::ch15ChangesOnlySendRawOverrides()
{
    UniRcOverrideController controller;
    setApplicationActive(true);
    auto link = std::make_shared<LinkInterface>();
    controller.setRoute(link, 42, 1, true);
    auto values = sample();
    int expectedWrites = 0;
    for (const int pwm : {1700, 1200, 1500, 1700, 1200, 1700}) {
        // Advance past the rate limiter without processing the timer event.
        if (expectedWrites) QTest::qSleep(1000 / UniRcOverridePolicy::DefaultFrameRateHz + 1);
        values[14] = pwm;
        controller.updateChannels(values);
        ++expectedWrites;
        QCOMPARE(link->writes.size(), expectedWrites);
        mavlink_message_t message{};
        mavlink_rc_channels_override_t packet{};
        QVERIFY(decode(link->writes.last(), message, packet));
        QCOMPARE(packet.chan14_raw, uint16_t(1513));
        QCOMPARE(packet.chan15_raw, uint16_t(pwm));
        QCOMPARE(packet.chan16_raw, uint16_t(1515));
    }
    controller.clearRoute();
    QCOMPARE(link->writes.size(), expectedWrites + 1);
    mavlink_message_t message{};
    mavlink_rc_channels_override_t release{};
    QVERIFY(decode(link->writes.last(), message, release));
    QCOMPARE(release.chan15_raw, uint16_t(65534));

    // Reconnecting forwards the new button position on the first fresh frame.
    controller.setRoute(link, 42, 1, true);
    QCOMPARE(link->writes.size(), expectedWrites + 1);
    values[14] = 1200;
    controller.updateChannels(values);
    QCOMPARE(link->writes.size(), expectedWrites + 2);
    mavlink_rc_channels_override_t resumed{};
    QVERIFY(decode(link->writes.last(), message, resumed));
    QCOMPARE(resumed.chan15_raw, uint16_t(1200));
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    UniRcOverrideTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "UniRcOverrideTest.moc"
