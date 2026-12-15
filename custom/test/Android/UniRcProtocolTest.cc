#include "Ch10GimbalActionState.h"
#include "UniRcChannelPolicy.h"
#include "UniRcProtocol.h"

#include <QtTest/QTest>

namespace {
quint16 testCrc16Xmodem(const QByteArray& bytes)
{
    quint16 crc = 0;
    for (const char byte : bytes) {
        crc ^= static_cast<quint16>(static_cast<quint8>(byte)) << 8;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000)
                ? static_cast<quint16>((crc << 1) ^ 0x1021)
                : static_cast<quint16>(crc << 1);
        }
    }
    return crc;
}

void appendLe16(QByteArray& bytes, quint16 value)
{
    bytes.append(static_cast<char>(value & 0xff));
    bytes.append(static_cast<char>((value >> 8) & 0xff));
}

QByteArray makeFrame(quint8 control,
                     quint8 command,
                     const QByteArray& payload,
                     quint16 sequence = 0x1234)
{
    QByteArray frame = QByteArray::fromHex("5566");
    frame.append(static_cast<char>(control));
    appendLe16(frame, static_cast<quint16>(payload.size()));
    appendLe16(frame, sequence);
    frame.append(static_cast<char>(command));
    frame.append(payload);
    appendLe16(frame, testCrc16Xmodem(frame));
    return frame;
}

QByteArray makeChannelFrame(const UniRcProtocol::Channels& channels,
                            quint8 control = 0)
{
    QByteArray payload;
    payload.reserve(UniRcProtocol::ChannelCount * 2);
    for (const qint16 channel : channels) {
        appendLe16(payload, static_cast<quint16>(channel));
    }
    return makeFrame(control, UniRcProtocol::CommandChannelData, payload);
}

QByteArray makeLinkPayload(quint8 channel = 1,
                           qint16 strength = 80,
                           qint8 quality = 10)
{
    QByteArray payload;
    appendLe16(payload, 1234); // 123.4 Kbps uplink.
    appendLe16(payload, 567);  // 56.7 Mbps downlink.
    payload.append(static_cast<char>(channel));
    appendLe16(payload, static_cast<quint16>(strength));
    payload.append(static_cast<char>(quality));
    return payload;
}

UniRcChannelPolicy::Result updatePolicy(UniRcChannelPolicy& policy,
                                        qint16 channel9,
                                        qint16 channel10,
                                        bool zoomDirectionReversed = false)
{
    return policy.update(1500, 1500, channel9, channel10,
                         zoomDirectionReversed);
}
}

class UniRcProtocolTest : public QObject
{
    Q_OBJECT

private slots:
    void exact20HzRequest();
    void decodeChannelResponse();
    void decodeDocumentedChannelResponse();
    void rejectInvalidFramesAndResponses();
    void streamParserHandlesPartialAndMultipleFrames();
    void streamParserResynchronizes();
    void exactLinkInfoRequest();
    void decodeLinkInfoResponse();
    void linkInfoRanges_data();
    void linkInfoRanges();
    void rejectInvalidLinkInfoFrames();
    void streamParserHandlesMixedChannelAndLinkFrames();
    void zoomPolicyRequiresNeutralAfterStartupAndLoss();
    void zoomPolicyCanReverseDirection();
    void ch10PolicyUsesReleasedToPressedEdges();
    void ch10ResetRequiresNeutralBeforeWheelRestart();
    void manualAttitudeDeadband_data();
    void manualAttitudeDeadband();
    void gimbalActionStateTransitions();
    void gimbalActionStateAlternatesOnlyAfterDispatch();
    void gimbalActionAckPreservesNewerEvents();
    void sameFrameManualInputPrecedesCh10();
    void ch9DoesNotChangeGimbalAction();
    void invalidAttitudeValuesAreIgnored();
    void policyRejectsUnreasonableValues();
};

void UniRcProtocolTest::exact20HzRequest()
{
    QCOMPARE(UniRcProtocol::channelDataRequestPacket(2),
             QByteArray::fromHex("556601010000004202b5c0"));
    QCOMPARE(UniRcProtocol::channelDataRequestPacket(),
             QByteArray::fromHex("55660101000000420552b0"));
    QCOMPARE(UniRcProtocol::channelDataRequestPacket(
                 UniRcProtocol::FrequencyOff),
             QByteArray::fromHex("556601010000004200f7e0"));
    QVERIFY(UniRcProtocol::channelDataRequestPacket(8).isEmpty());

    const auto decoded = UniRcProtocol::decodePacket(
        UniRcProtocol::channelDataRequestPacket(5, 0x5678));
    QVERIFY(decoded.valid);
    QCOMPARE(decoded.control, quint8(1));
    QCOMPARE(decoded.sequence, quint16(0x5678));
    QCOMPARE(decoded.command, quint8(0x42));
    QCOMPARE(decoded.payload, QByteArray::fromHex("05"));
}

void UniRcProtocolTest::decodeChannelResponse()
{
    UniRcProtocol::Channels expected = {
        1050, 1100, 1200, 1300,
        1400, 1500, 1600, 1700,
        1950, 1050, 1510, 1490,
        1800, 1900, 1000, 2000,
    };
    const auto packet = UniRcProtocol::decodePacket(
        makeChannelFrame(expected));
    QVERIFY(packet.valid);
    QCOMPARE(packet.control, quint8(0));
    QCOMPARE(packet.sequence, quint16(0x1234));

    UniRcProtocol::Channels actual{};
    QVERIFY(UniRcProtocol::parseChannelData(packet, &actual));
    for (int index = 0; index < UniRcProtocol::ChannelCount; ++index) {
        QCOMPARE(actual[static_cast<std::size_t>(index)],
                 expected[static_cast<std::size_t>(index)]);
    }
    QCOMPARE(actual[8], qint16(1950));
    QCOMPARE(actual[9], qint16(1050));
}

void UniRcProtocolTest::decodeDocumentedChannelResponse()
{
    const QByteArray documentedResponse = QByteArray::fromHex(
        "5566002000990042"
        "dc05dc05dc05dc05dc05dc05dc05dc05"
        "dc05dc05dc051a04dc05dc051a041a04"
        "ff88");
    const UniRcProtocol::DecodedPacket packet =
        UniRcProtocol::decodePacket(documentedResponse);
    QVERIFY(packet.valid);
    QCOMPARE(packet.control, quint8(0));
    QCOMPARE(packet.sequence, quint16(0x0099));
    QCOMPARE(packet.command, quint8(0x42));
    QCOMPARE(packet.payload.size(), 32);

    UniRcProtocol::Channels channels {};
    QVERIFY(UniRcProtocol::parseChannelData(packet, &channels));
    for (int index = 0; index < 11; ++index) {
        QCOMPARE(channels[static_cast<std::size_t>(index)], qint16(1500));
    }
    QCOMPARE(channels[11], qint16(1050));
    QCOMPARE(channels[12], qint16(1500));
    QCOMPARE(channels[13], qint16(1500));
    QCOMPARE(channels[14], qint16(1050));
    QCOMPARE(channels[15], qint16(1050));
}

void UniRcProtocolTest::rejectInvalidFramesAndResponses()
{
    UniRcProtocol::Channels channels{};
    channels.fill(1500);
    const QByteArray validFrame = makeChannelFrame(channels);

    QByteArray badCrc = validFrame;
    badCrc[badCrc.size() - 1] = static_cast<char>(
        static_cast<quint8>(badCrc.at(badCrc.size() - 1)) ^ 0x01);
    QVERIFY(!UniRcProtocol::decodePacket(badCrc).valid);

    QByteArray reservedControl = validFrame;
    reservedControl[2] = static_cast<char>(0x04);
    const quint16 repairedCrc = testCrc16Xmodem(
        reservedControl.left(reservedControl.size() - 2));
    reservedControl[reservedControl.size() - 2] =
        static_cast<char>(repairedCrc & 0xff);
    reservedControl[reservedControl.size() - 1] =
        static_cast<char>((repairedCrc >> 8) & 0xff);
    QVERIFY(!UniRcProtocol::decodePacket(reservedControl).valid);

    const auto request = UniRcProtocol::decodePacket(
        UniRcProtocol::channelDataRequestPacket());
    QVERIFY(request.valid);
    QVERIFY(!UniRcProtocol::parseChannelData(request, &channels));

    const auto ackControl = UniRcProtocol::decodePacket(
        makeChannelFrame(channels, 0x02));
    QVERIFY(ackControl.valid);
    QVERIFY(!UniRcProtocol::parseChannelData(ackControl, &channels));

    const auto shortPayload = UniRcProtocol::decodePacket(
        makeFrame(0, UniRcProtocol::CommandChannelData,
                  QByteArray(30, '\0')));
    QVERIFY(shortPayload.valid);
    QVERIFY(!UniRcProtocol::parseChannelData(shortPayload, &channels));
    QVERIFY(!UniRcProtocol::parseChannelData(
        UniRcProtocol::decodePacket(validFrame), nullptr));
}

void UniRcProtocolTest::streamParserHandlesPartialAndMultipleFrames()
{
    UniRcProtocol::Channels firstChannels{};
    firstChannels.fill(1500);
    firstChannels[8] = 1050;
    firstChannels[9] = 1950;
    const QByteArray firstFrame = makeChannelFrame(firstChannels);

    UniRcProtocol::Channels secondChannels = firstChannels;
    secondChannels[8] = 1950;
    secondChannels[9] = 1050;
    const QByteArray secondFrame = makeChannelFrame(secondChannels);

    UniRcProtocol::StreamParser parser;
    QVERIFY(parser.append(firstFrame.left(7)).isEmpty());
    const QList<UniRcProtocol::DecodedPacket> packets =
        parser.append(firstFrame.mid(7) + secondFrame);
    QCOMPARE(packets.size(), 2);

    UniRcProtocol::Channels decoded{};
    QVERIFY(UniRcProtocol::parseChannelData(packets.at(0), &decoded));
    QCOMPARE(decoded[8], qint16(1050));
    QCOMPARE(decoded[9], qint16(1950));
    QVERIFY(UniRcProtocol::parseChannelData(packets.at(1), &decoded));
    QCOMPARE(decoded[8], qint16(1950));
    QCOMPARE(decoded[9], qint16(1050));

    parser.reset();
    QVERIFY(parser.append(QByteArray::fromHex("5566")).isEmpty());
}

void UniRcProtocolTest::streamParserResynchronizes()
{
    UniRcProtocol::Channels channels{};
    channels.fill(1500);
    const QByteArray validFrame = makeChannelFrame(channels);

    QByteArray corruptFrame = validFrame;
    corruptFrame[20] = static_cast<char>(
        static_cast<quint8>(corruptFrame.at(20)) ^ 0x10);

    UniRcProtocol::StreamParser parser;
    const QByteArray noise = QByteArray::fromHex("00112255334455");
    const QList<UniRcProtocol::DecodedPacket> afterCorrupt =
        parser.append(noise + corruptFrame + validFrame);
    QCOMPARE(afterCorrupt.size(), 1);
    QVERIFY(afterCorrupt.first().valid);

    // The first candidate advertises a 500-byte body but is truncated. The
    // parser must still discover the complete valid frame behind it.
    parser.reset();
    const QByteArray bogusLength = QByteArray::fromHex("556600f401000042");
    const QList<UniRcProtocol::DecodedPacket> afterBogusLength =
        parser.append(bogusLength + validFrame);
    QCOMPARE(afterBogusLength.size(), 1);
    QVERIFY(afterBogusLength.first().valid);
}

void UniRcProtocolTest::exactLinkInfoRequest()
{
    QCOMPARE(UniRcProtocol::linkInfoRequestPacket(),
             QByteArray::fromHex("556601000000004405dc"));
    const auto request = UniRcProtocol::decodePacket(
        UniRcProtocol::linkInfoRequestPacket(0x5678));
    QVERIFY(request.valid);
    QCOMPARE(request.control, quint8(1));
    QCOMPARE(request.sequence, quint16(0x5678));
    QCOMPARE(request.command, UniRcProtocol::CommandLinkInfo);
    QVERIFY(request.payload.isEmpty());
}

void UniRcProtocolTest::decodeLinkInfoResponse()
{
    const auto packet = UniRcProtocol::decodePacket(
        makeFrame(2, UniRcProtocol::CommandLinkInfo, makeLinkPayload(16, 60, -15)));
    UniRcProtocol::LinkInfo actual;
    QVERIFY(UniRcProtocol::parseLinkInfo(packet, &actual));
    QCOMPARE(actual.videoUpKbps, 123.4);
    QCOMPARE(actual.videoDownMbps, 56.7);
    QCOMPARE(actual.channel, quint8(16));
    QCOMPARE(actual.signalStrength, qint16(60));
    QCOMPARE(actual.signalQuality, qint8(-15));

    QByteArray maximumRates = makeLinkPayload(1, 0, 30);
    for (int offset = 0; offset < 4; ++offset) {
        maximumRates[offset] = static_cast<char>(0xff);
    }
    QVERIFY(UniRcProtocol::parseLinkInfo(UniRcProtocol::decodePacket(
        makeFrame(2, UniRcProtocol::CommandLinkInfo, maximumRates)), &actual));
    QCOMPARE(actual.videoUpKbps, 6553.5);
    QCOMPARE(actual.videoDownMbps, 6553.5);
    QCOMPARE(actual.signalStrength, qint16(0));
    QCOMPARE(actual.signalQuality, qint8(30));
}

void UniRcProtocolTest::linkInfoRanges_data()
{
    QTest::addColumn<int>("channel");
    QTest::addColumn<int>("strength");
    QTest::addColumn<int>("quality");
    QTest::addColumn<bool>("valid");
    QTest::newRow("channel-zero") << 0 << 80 << 10 << false;
    QTest::newRow("channel-one") << 1 << 80 << 10 << true;
    QTest::newRow("channel-sixteen") << 16 << 80 << 10 << true;
    QTest::newRow("channel-seventeen") << 17 << 80 << 10 << false;
    QTest::newRow("negative-strength") << 1 << -1 << 10 << false;
    QTest::newRow("zero-strength") << 1 << 0 << 10 << true;
    QTest::newRow("non-tier-strength") << 1 << 39 << 10 << true;
    QTest::newRow("maximum-strength") << 1 << 100 << 10 << true;
    QTest::newRow("strength-too-high") << 1 << 101 << 10 << false;
    QTest::newRow("signed-strength-minimum") << 1 << -32768 << 10 << false;
    QTest::newRow("signed-strength-maximum") << 1 << 32767 << 10 << false;
    QTest::newRow("quality-too-low") << 1 << 80 << -16 << false;
    QTest::newRow("minimum-quality") << 1 << 80 << -15 << true;
    QTest::newRow("negative-quality") << 1 << 80 << -1 << true;
    QTest::newRow("zero-quality") << 1 << 80 << 0 << true;
    QTest::newRow("medium-quality-boundary") << 1 << 80 << 5 << true;
    QTest::newRow("strong-quality-boundary") << 1 << 80 << 10 << true;
    QTest::newRow("maximum-quality") << 1 << 80 << 30 << true;
    QTest::newRow("quality-too-high") << 1 << 80 << 31 << false;
    QTest::newRow("signed-quality-minimum") << 1 << 80 << -128 << false;
    QTest::newRow("signed-quality-maximum") << 1 << 80 << 127 << false;
}

void UniRcProtocolTest::linkInfoRanges()
{
    QFETCH(int, channel);
    QFETCH(int, strength);
    QFETCH(int, quality);
    QFETCH(bool, valid);
    const auto packet = UniRcProtocol::decodePacket(makeFrame(
        2, UniRcProtocol::CommandLinkInfo,
        makeLinkPayload(static_cast<quint8>(channel),
                        static_cast<qint16>(strength),
                        static_cast<qint8>(quality))));
    QVERIFY(packet.valid);
    UniRcProtocol::LinkInfo actual;
    actual.videoUpKbps = 1.5;
    actual.channel = 7;
    actual.signalStrength = 55;
    actual.signalQuality = 8;
    QCOMPARE(UniRcProtocol::parseLinkInfo(packet, &actual), valid);
    if (valid) {
        QCOMPARE(actual.channel, static_cast<quint8>(channel));
        QCOMPARE(actual.signalStrength, static_cast<qint16>(strength));
        QCOMPARE(actual.signalQuality, static_cast<qint8>(quality));
    } else {
        // A rejected packet must never partially replace the last good data.
        QCOMPARE(actual.videoUpKbps, 1.5);
        QCOMPARE(actual.channel, quint8(7));
        QCOMPARE(actual.signalStrength, qint16(55));
        QCOMPARE(actual.signalQuality, qint8(8));
    }
}

void UniRcProtocolTest::rejectInvalidLinkInfoFrames()
{
    const QByteArray validFrame = makeFrame(
        2, UniRcProtocol::CommandLinkInfo, makeLinkPayload());
    UniRcProtocol::LinkInfo actual;
    QVERIFY(!UniRcProtocol::parseLinkInfo(
        UniRcProtocol::decodePacket(validFrame), nullptr));
    QVERIFY(!UniRcProtocol::parseLinkInfo(UniRcProtocol::DecodedPacket{}, &actual));

    QByteArray badCrc = validFrame;
    badCrc[badCrc.size() - 1] = static_cast<char>(badCrc.back() ^ 1);
    const auto corruptPacket = UniRcProtocol::decodePacket(badCrc);
    QVERIFY(!corruptPacket.valid);
    QVERIFY(!UniRcProtocol::parseLinkInfo(corruptPacket, &actual));

    for (const quint8 control : {0, 1, 3, 4}) {
        QVERIFY(!UniRcProtocol::parseLinkInfo(UniRcProtocol::decodePacket(
            makeFrame(control, UniRcProtocol::CommandLinkInfo, makeLinkPayload())),
            &actual));
    }
    for (const int length : {0, 7, 9}) {
        QVERIFY(!UniRcProtocol::parseLinkInfo(UniRcProtocol::decodePacket(
            makeFrame(2, UniRcProtocol::CommandLinkInfo, QByteArray(length, '\0'))),
            &actual));
    }
    QVERIFY(!UniRcProtocol::parseLinkInfo(UniRcProtocol::decodePacket(
        makeFrame(2, UniRcProtocol::CommandChannelData, makeLinkPayload())), &actual));
}

void UniRcProtocolTest::streamParserHandlesMixedChannelAndLinkFrames()
{
    UniRcProtocol::Channels channels{};
    channels.fill(1500);
    const QByteArray channelFrame = makeChannelFrame(channels);
    const QByteArray linkFrame = makeFrame(
        2, UniRcProtocol::CommandLinkInfo, makeLinkPayload(1, 100, -10));
    UniRcProtocol::StreamParser parser;
    const auto firstPackets = parser.append(channelFrame + linkFrame.left(9));
    QCOMPARE(firstPackets.size(), 1);
    UniRcProtocol::Channels actualChannels{};
    QVERIFY(UniRcProtocol::parseChannelData(firstPackets.first(), &actualChannels));

    const auto nextPackets = parser.append(linkFrame.mid(9) + channelFrame + linkFrame);
    QCOMPARE(nextPackets.size(), 3);
    UniRcProtocol::LinkInfo actualLink;
    QVERIFY(UniRcProtocol::parseLinkInfo(nextPackets.at(0), &actualLink));
    QCOMPARE(actualLink.signalStrength, qint16(100));
    QCOMPARE(actualLink.signalQuality, qint8(-10));
    QVERIFY(UniRcProtocol::parseChannelData(nextPackets.at(1), &actualChannels));
    QVERIFY(UniRcProtocol::parseLinkInfo(nextPackets.at(2), &actualLink));
    QCOMPARE(actualChannels[8], qint16(1500));
    QCOMPARE(actualChannels[9], qint16(1500));
    QVERIFY(!UniRcProtocol::parseChannelData(nextPackets.at(0), &actualChannels));
    QVERIFY(!UniRcProtocol::parseLinkInfo(nextPackets.at(1), &actualLink));
}

void UniRcProtocolTest::zoomPolicyRequiresNeutralAfterStartupAndLoss()
{
    UniRcChannelPolicy policy;

    auto result = updatePolicy(policy, 1950, 1050);
    QVERIFY(result.channelsValid);
    QVERIFY(!result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);

    result = updatePolicy(policy, 1500, 1050);
    QVERIFY(result.channelsValid);
    QCOMPARE(result.zoomDirection, 0);

    result = updatePolicy(policy, 1525, 1050);
    QVERIFY(!result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);
    result = updatePolicy(policy, 1526, 1050);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 1);

    result = updatePolicy(policy, 1475, 1050);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);
    result = updatePolicy(policy, 1474, 1050);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, -1);

    result = policy.linkLost();
    QVERIFY(!result.channelsValid);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);

    result = updatePolicy(policy, 1050, 1050);
    QVERIFY(result.channelsValid);
    QVERIFY(!result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);
    updatePolicy(policy, 1500, 1050);
    result = updatePolicy(policy, 1050, 1050);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, -1);
}

void UniRcProtocolTest::zoomPolicyCanReverseDirection()
{
    UniRcChannelPolicy policy;

    // A deflected wheel still cannot start before a neutral sample.
    auto result = updatePolicy(policy, 1950, 1050, true);
    QVERIFY(result.channelsValid);
    QVERIFY(!result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);

    result = updatePolicy(policy, 1500, 1050, true);
    QVERIFY(result.channelsValid);
    QCOMPARE(result.zoomDirection, 0);

    result = updatePolicy(policy, 1525, 1050, true);
    QVERIFY(!result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);
    result = updatePolicy(policy, 1526, 1050, true);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, -1);

    result = updatePolicy(policy, 1475, 1050, true);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);

    result = updatePolicy(policy, 1474, 1050, true);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 1);

    // Runtime setting changes use the same linkLost/reset path: an active
    // direction stops, then the wheel must pass through neutral again.
    result = policy.linkLost();
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);
    result = updatePolicy(policy, 1050, 1050, true);
    QVERIFY(!result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);
    updatePolicy(policy, 1500, 1050, true);
    result = updatePolicy(policy, 1050, 1050, true);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 1);

    // CH10 remains edge-triggered and independent from zoom reversal.
    updatePolicy(policy, 1500, 1050, true);
    result = updatePolicy(policy, 1500, 1950, true);
    QVERIFY(result.ch10Pressed);
}

void UniRcProtocolTest::ch10PolicyUsesReleasedToPressedEdges()
{
    UniRcChannelPolicy policy;

    auto result = updatePolicy(policy, 1500, 1950);
    QVERIFY(result.channelsValid);
    QVERIFY(!result.ch10Pressed);

    result = updatePolicy(policy, 1500, 1250);
    QVERIFY(!result.ch10Pressed);
    result = updatePolicy(policy, 1500, 1750);
    QVERIFY(result.ch10Pressed);
    result = updatePolicy(policy, 1500, 1950);
    QVERIFY(!result.ch10Pressed);
    result = updatePolicy(policy, 1500, 1500);
    QVERIFY(!result.ch10Pressed);
    result = updatePolicy(policy, 1500, 1251);
    QVERIFY(!result.ch10Pressed);
    result = updatePolicy(policy, 1500, 1250);
    QVERIFY(!result.ch10Pressed);
    result = updatePolicy(policy, 1500, 1750);
    QVERIFY(result.ch10Pressed);

    policy.linkLost();
    result = updatePolicy(policy, 1500, 1950);
    QVERIFY(!result.ch10Pressed);
    updatePolicy(policy, 1500, 1050);
    result = updatePolicy(policy, 1500, 1950);
    QVERIFY(result.ch10Pressed);
}

void UniRcProtocolTest::ch10ResetRequiresNeutralBeforeWheelRestart()
{
    for (bool reversed : {false, true}) {
        UniRcChannelPolicy policy;
        updatePolicy(policy, 1500, 1200, reversed);
        const auto pressed = updatePolicy(policy, 1800, 1800, reversed);
        QVERIFY(pressed.ch10Pressed);
        QCOMPARE(pressed.zoomDirection, reversed ? -1 : 1);

        policy.noteCh10ZoomReset();
        QCOMPARE(policy.zoomDirection(), 0);
        const auto held = updatePolicy(policy, 1800, 1800, reversed);
        QVERIFY(!held.ch10Pressed);
        QCOMPARE(held.zoomDirection, 0);
        QCOMPARE(updatePolicy(policy, 1200, 1200, reversed).zoomDirection, 0);

        const auto nextPress = updatePolicy(policy, 1500, 1800, reversed);
        QVERIFY(nextPress.ch10Pressed);
        policy.noteCh10ZoomReset();
        QCOMPARE(updatePolicy(policy, 1800, 1800, reversed).zoomDirection, reversed ? -1 : 1);
    }
}

void UniRcProtocolTest::manualAttitudeDeadband_data()
{
    QTest::addColumn<qint16>("value");
    QTest::addColumn<bool>("manualInput");

    QTest::newRow("below-neutral-range") << qint16(1399) << true;
    QTest::newRow("lower-inclusive-boundary") << qint16(1400) << false;
    QTest::newRow("center") << qint16(1500) << false;
    QTest::newRow("upper-inclusive-boundary") << qint16(1600) << false;
    QTest::newRow("above-neutral-range") << qint16(1601) << true;
}

void UniRcProtocolTest::manualAttitudeDeadband()
{
    QFETCH(qint16, value);
    QFETCH(bool, manualInput);

    UniRcChannelPolicy ch7Policy;
    const auto ch7Result = ch7Policy.update(value, 1500, 1500, 1050);
    QCOMPARE(ch7Result.manualAttitudeInputDetected, manualInput);

    UniRcChannelPolicy ch8Policy;
    const auto ch8Result = ch8Policy.update(1500, value, 1500, 1050);
    QCOMPARE(ch8Result.manualAttitudeInputDetected, manualInput);
}

void UniRcProtocolTest::gimbalActionStateTransitions()
{
    using Action = Ch10GimbalActionState::Action;

    Ch10GimbalActionState state;
    QVERIFY(state.nextAction() == Action::Recenter);

    QVERIFY(state.recenterCommandDispatched());
    QVERIFY(state.nextAction() == Action::Pitch90);

    QVERIFY(state.yawLockCommandDispatched());
    QVERIFY(state.nextAction() == Action::Recenter);

    QVERIFY(state.recenterCommandDispatched());
    QVERIFY(state.pitch90CommandDispatched());
    QVERIFY(state.nextAction() == Action::Recenter);

    QVERIFY(state.recenterCommandDispatched());
    QVERIFY(state.manualAttitudeInputDetected());
    QVERIFY(state.nextAction() == Action::Recenter);

    QVERIFY(!state.pitch90CommandDispatched());
    QVERIFY(!state.yawLockCommandDispatched());
    QVERIFY(state.nextAction() == Action::Recenter);

    QVERIFY(state.recenterCommandDispatched());
    QVERIFY(state.reset());
    QVERIFY(state.nextAction() == Action::Recenter);
}

void UniRcProtocolTest::gimbalActionStateAlternatesOnlyAfterDispatch()
{
    using Action = Ch10GimbalActionState::Action;

    Ch10GimbalActionState state;
    const Action expectedActions[] = {
        Action::Recenter,
        Action::Pitch90,
        Action::Recenter,
        Action::Pitch90,
    };
    for (const Action expectedAction : expectedActions) {
        QVERIFY(state.nextAction() == expectedAction);
        if (expectedAction == Action::Recenter) {
            state.recenterCommandDispatched();
        } else {
            state.pitch90CommandDispatched();
        }
    }
    QVERIFY(state.nextAction() == Action::Recenter);

    // Selecting an action is read-only. Without a dispatched event, merely
    // reading the selection cannot advance it.
    state.recenterCommandDispatched();
    const Action selectedButNotDispatched = state.nextAction();
    QVERIFY(selectedButNotDispatched == Action::Pitch90);
    QVERIFY(state.nextAction() == selectedButNotDispatched);
}

void UniRcProtocolTest::gimbalActionAckPreservesNewerEvents()
{
    using Action = Ch10GimbalActionState::Action;
    Ch10GimbalActionState state;
    QVERIFY(state.commandAccepted(Action::Recenter, state.revision()));
    QCOMPARE(state.nextAction(), Action::Pitch90);
    QVERIFY(state.commandAccepted(Action::Pitch90, state.revision()));
    QCOMPARE(state.nextAction(), Action::Recenter);

    auto revision = state.revision();
    QVERIFY(!state.manualAttitudeInputDetected()); // Same enum, newer event.
    QVERIFY(!state.commandAccepted(Action::Recenter, revision));
    QCOMPARE(state.nextAction(), Action::Recenter);

    revision = state.revision();
    state.yawLockCommandDispatched();
    QVERIFY(!state.commandAccepted(Action::Recenter, revision));
    revision = state.revision();
    state.pitch90CommandDispatched();
    QVERIFY(!state.commandAccepted(Action::Recenter, revision));
    revision = state.revision();
    state.reset();
    QVERIFY(!state.commandAccepted(Action::Recenter, revision));

    state.recenterCommandDispatched();
    revision = state.revision();
    state.recenterCommandDispatched();
    QVERIFY(!state.commandAccepted(Action::Pitch90, revision));
    QCOMPARE(state.nextAction(), Action::Pitch90);
}

void UniRcProtocolTest::sameFrameManualInputPrecedesCh10()
{
    using Action = Ch10GimbalActionState::Action;

    UniRcChannelPolicy policy;
    Ch10GimbalActionState state;
    updatePolicy(policy, 1500, 1050);
    state.recenterCommandDispatched();
    QVERIFY(state.nextAction() == Action::Pitch90);

    auto result = policy.update(1399, 1500, 1950, 1750);
    QVERIFY(result.manualAttitudeInputDetected);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 1);
    QVERIFY(result.ch10Pressed);
    state.manualAttitudeInputDetected();
    QVERIFY(state.nextAction() == Action::Recenter);
    state.recenterCommandDispatched();
    QVERIFY(state.nextAction() == Action::Pitch90);

    result = policy.update(1400, 1600, 1500, 1050);
    QVERIFY(!result.manualAttitudeInputDetected);
    result = policy.update(1400, 1600, 1500, 1750);
    QVERIFY(result.ch10Pressed);
    QVERIFY(!result.manualAttitudeInputDetected);
    QVERIFY(state.nextAction() == Action::Pitch90);
    state.pitch90CommandDispatched();
    // Recreate Pitch90 as the next action for the independent CH8 case.
    state.recenterCommandDispatched();
    QVERIFY(state.nextAction() == Action::Pitch90);

    policy.update(1500, 1500, 1500, 1050);
    result = policy.update(1500, 1601, 1500, 1750);
    QVERIFY(result.manualAttitudeInputDetected);
    QVERIFY(result.ch10Pressed);
    state.manualAttitudeInputDetected();
    QVERIFY(state.nextAction() == Action::Recenter);
}

void UniRcProtocolTest::ch9DoesNotChangeGimbalAction()
{
    using Action = Ch10GimbalActionState::Action;

    UniRcChannelPolicy policy;
    Ch10GimbalActionState state;
    state.recenterCommandDispatched();
    QVERIFY(state.nextAction() == Action::Pitch90);

    auto result = policy.update(1400, 1600, 1500, 1050);
    QVERIFY(!result.manualAttitudeInputDetected);
    QVERIFY(state.nextAction() == Action::Pitch90);

    result = policy.update(1500, 1500, 1950, 1050);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 1);
    QVERIFY(!result.manualAttitudeInputDetected);
    QVERIFY(state.nextAction() == Action::Pitch90);

    result = policy.update(1600, 1400, 1050, 1050);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, -1);
    QVERIFY(!result.manualAttitudeInputDetected);
    QVERIFY(state.nextAction() == Action::Pitch90);
}

void UniRcProtocolTest::invalidAttitudeValuesAreIgnored()
{
    const qint16 invalidValues[] = {0, 899, 2101};
    for (const qint16 value : invalidValues) {
        QVERIFY(!UniRcChannelPolicy::isManualAttitudeInput(value));

        UniRcChannelPolicy policy;
        auto result = policy.update(value, 1500, 1500, 1050);
        QVERIFY(result.channelsValid);
        QVERIFY(!result.manualAttitudeInputDetected);
        result = policy.update(value, 1500, 1500, 1750);
        QVERIFY(result.ch10Pressed);
        QVERIFY(!result.manualAttitudeInputDetected);

        UniRcChannelPolicy ch8Policy;
        result = ch8Policy.update(1500, value, 1500, 1050);
        QVERIFY(result.channelsValid);
        QVERIFY(!result.manualAttitudeInputDetected);
    }
}

void UniRcProtocolTest::policyRejectsUnreasonableValues()
{
    UniRcChannelPolicy policy;
    updatePolicy(policy, 1500, 1050);
    auto result = updatePolicy(policy, 1950, 1050);
    QCOMPARE(result.zoomDirection, 1);

    result = policy.update(1399, 1500, 899, 1050);
    QVERIFY(!result.channelsValid);
    QVERIFY(result.zoomDirectionChanged);
    QCOMPARE(result.zoomDirection, 0);
    QVERIFY(!result.manualAttitudeInputDetected);

    result = policy.update(1500, 1601, 1500, 2101);
    QVERIFY(!result.channelsValid);
    QVERIFY(!result.ch10Pressed);
    QVERIFY(!result.manualAttitudeInputDetected);

    // Both controls must observe their safe position again after invalid data.
    result = updatePolicy(policy, 1950, 1950);
    QVERIFY(result.channelsValid);
    QCOMPARE(result.zoomDirection, 0);
    QVERIFY(!result.ch10Pressed);
    updatePolicy(policy, 1500, 1050);
    result = updatePolicy(policy, 1950, 1950);
    QCOMPARE(result.zoomDirection, 1);
    QVERIFY(result.ch10Pressed);
}

QTEST_APPLESS_MAIN(UniRcProtocolTest)

#include "UniRcProtocolTest.moc"
