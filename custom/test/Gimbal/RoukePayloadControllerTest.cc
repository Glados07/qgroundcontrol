#include "RoukePayloadController.h"
#include "RoukeProtocol.h"
#include "RoukeNativeMavlinkTrace.h"
#include "RoukeRawMavlinkTrace.h"
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLoggingCategory>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkDatagram>
#include <QtTest/QTest>
#include <QtTest/QSignalSpy>
#include <cstring>
#include <limits>

namespace {
// Capture only this controller's diagnostics; preserve QtTest's normal handler
// for assertions and unrelated categories. These UDP tests run on one thread.
class PayloadLogCapture {
public:
    PayloadLogCapture()
    {
        current = this;
        previous = qInstallMessageHandler(handleMessage);
    }
    ~PayloadLogCapture()
    {
        qInstallMessageHandler(previous);
        current = nullptr;
    }
    QStringList messages;

private:
    static void handleMessage(QtMsgType type, const QMessageLogContext &context, const QString &message)
    {
        if (current && (qstrcmp(context.category, "gcs.custom.gimbal.rouke.payload") == 0
                        || qstrcmp(context.category, "gcs.custom.gimbal.rouke.trace") == 0
                        || qstrcmp(context.category, "gcs.custom.gimbal.rouke.raw") == 0)) {
            current->messages.append(message);
        } else if (current && current->previous) {
            current->previous(type, context, message);
        }
    }
    inline static PayloadLogCapture *current = nullptr;
    QtMessageHandler previous = nullptr;
};

class PayloadTraceFilter {
public:
    PayloadTraceFilter() { QLoggingCategory::setFilterRules("gcs.custom.gimbal.rouke.trace.debug=true"); }
    ~PayloadTraceFilter() { QLoggingCategory::setFilterRules({}); }
};

class PayloadRawTraceFilter {
public:
    PayloadRawTraceFilter() {
        QLoggingCategory::setFilterRules("gcs.custom.gimbal.rouke.trace.debug=true\ngcs.custom.gimbal.rouke.raw.debug=true");
    }
    ~PayloadRawTraceFilter() { QLoggingCategory::setFilterRules({}); }
};

// Exact vendor DATA samples, not a claim that their complete outer wire header
// or checksum was supplied. Tests wrap these bytes with the real generated SDK.
QByteArray vendorRelayData(bool heartbeat)
{
    return QByteArray::fromHex(heartbeat
        ? "f0e06f007b22636d64223a22686561727462656174222c22636f6465223a302c2264617461223a7b2269734f73646b4f6e6c696e65223a747275657d2c226d7367223a22222c22736f75726365223a227073646b222c22746172676574223a226d73646b222c2274797065223a22726571227d00f1e1"
        : "22736f75726365223a227073646b222c22746172676574223a226d73646b222c2274797065223a2261636b227d00f1e1");
}

QByteArray loggedHex(const QStringList &lines, const QString &prefix)
{
    QByteArray hex;
    for (const auto &line : lines) {
        if (!line.startsWith(prefix)) continue;
        const int index = line.indexOf(" hex=");
        if (index >= 0) hex += line.mid(index + 5).section(' ', 0, 0).toLatin1();
    }
    return QByteArray::fromHex(hex);
}

// Deliberately independent of the production frame encoder and splitter.
QByteArray rawFrame(const QJsonObject &object)
{
    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    QByteArray frame = QByteArray::fromHex("f0e0");
    frame.append(static_cast<char>(json.size() & 0xff));
    frame.append(static_cast<char>((json.size() >> 8) & 0xff));
    frame.append(json);
    frame.append(QByteArray::fromHex("00f1e1"));
    return frame;
}

QByteArray fragmentBytes(const QByteArray &fragment, int address = 7, int system = 42,
                         int component = 77, int sequence = 0, int lengthOverride = -1, int reserve = 0)
{
    Q_ASSERT(fragment.size() <= 128);
    if (fragment.size() > 128) return {}; // Keep Release fixtures memory-safe too.
    mavlink_vk_payload_data_relay_t relay{};
    relay.payload_addr = static_cast<uint16_t>(address);
    relay.reserve = static_cast<uint8_t>(reserve);
    relay.data_len = static_cast<uint8_t>(lengthOverride < 0 ? fragment.size() : lengthOverride);
    std::memcpy(relay.data, fragment.constData(), static_cast<size_t>(fragment.size()));
    mavlink_message_t message{};
    mavlink_status_t status{};
    status.current_tx_seq = static_cast<uint8_t>(sequence);
    mavlink_msg_vk_payload_data_relay_encode_status(system, component, &status, &message, &relay);
    uint8_t bytes[MAVLINK_MAX_PACKET_LEN]{};
    const auto count = mavlink_msg_to_send_buffer(bytes, &message);
    return QByteArray(reinterpret_cast<char *>(bytes), count);
}

bool decodeMavlinkWire(const QByteArray &bytes, mavlink_message_t *message)
{
    mavlink_message_t rx{};
    mavlink_status_t parser{}, status{};
    int complete = 0;
    for (const char byte : bytes) {
        if (mavlink_frame_char_buffer(&rx, &parser, uint8_t(byte), message, &status) == MAVLINK_FRAMING_OK) ++complete;
    }
    return complete == 1;
}

QByteArray untrimmedRelayWire(const QByteArray &trimmed)
{
    const int payloadSize = uint8_t(trimmed.at(1));
    QByteArray wire = trimmed.left(10 + payloadSize);
    wire.append(QByteArray(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_LEN - payloadSize, '\0'));
    wire[1] = char(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_LEN);
    uint16_t crc = crc_calculate(reinterpret_cast<const uint8_t *>(wire.constData() + 1), uint16_t(wire.size() - 1));
    crc_accumulate(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_CRC, &crc);
    wire.append(char(crc & 0xff));
    wire.append(char(crc >> 8));
    return wire;
}

QByteArray messageBytes(const QJsonObject &object, int address = 7, int lengthOverride = -1)
{
    const auto frame = rawFrame(object);
    Q_ASSERT(frame.size() <= 128); // Long frames must use explicit fragment fixtures.
    if (frame.size() > 128) return {};
    return fragmentBytes(frame, address, 42, 77, 0, lengthOverride);
}

QByteArray ordinaryHeartbeatBytes()
{
    mavlink_message_t message{};
    mavlink_status_t status{};
    mavlink_heartbeat_t heartbeat{};
    mavlink_msg_heartbeat_encode_status(1, 1, &status, &message, &heartbeat);
    uint8_t bytes[MAVLINK_MAX_PACKET_LEN]{};
    const auto count = mavlink_msg_to_send_buffer(bytes, &message);
    return QByteArray(reinterpret_cast<char *>(bytes), count);
}

QJsonObject ack(const QString &command, int code = 0)
{
    return {{"source", "psdk"}, {"target", "msdk"}, {"type", "ack"},
            {"cmd", command}, {"code", code}, {"msg", ""}, {"data", QJsonObject{}}};
}

QJsonObject tofPush(const QJsonValue &distance = 42)
{
    return {{"source", "psdk"}, {"target", "msdk"}, {"type", "req"},
            {"cmd", "push_ranging_result"}, {"code", 0}, {"msg", ""},
            {"data", QJsonObject{{"distance", distance}}}};
}

QJsonObject takePhotoResultPush()
{
    return {{"source", "psdk"}, {"target", "msdk"}, {"type", "req"},
            {"cmd", "push_takephoto_result"}, {"code", 0}, {"msg", ""}, {"data", QJsonObject{}}};
}

void sendFragment(QUdpSocket &box, const RoukePayloadController &controller, const QByteArray &fragment,
                  int address = 7, int system = 42, int component = 77, int sequence = 0)
{
    const auto bytes = fragmentBytes(fragment, address, system, component, sequence);
    QCOMPARE(box.writeDatagram(bytes, QHostAddress::LocalHost, controller.boundPort()), qint64(bytes.size()));
}

void sendStream(QUdpSocket &box, const RoukePayloadController &controller,
                const QJsonObject &object, int address = 7)
{
    const auto frame = rawFrame(object);
    for (int offset = 0; offset < frame.size(); offset += 128) {
        sendFragment(box, controller, frame.mid(offset, 128), address);
    }
}

// The standalone onboard clock service has its own UDP port and MAVLink identity.
void sendTimeServiceFragment(QUdpSocket &service, const RoukePayloadController &controller,
                             const QByteArray &fragment, int address = 7)
{
    sendFragment(service, controller, fragment, address, 1, 192);
}

void sendTimeServiceReply(QUdpSocket &service, const RoukePayloadController &controller,
                          const QJsonObject &object, int address = 7)
{
    const auto frame = rawFrame(object);
    for (int offset = 0; offset < frame.size(); offset += 128) {
        sendTimeServiceFragment(service, controller, frame.mid(offset, 128), address);
    }
}

QJsonObject sdCardAck(const QJsonObject &capacity = {{"total_capacity", 32000}, {"free_capacity", 17000}},
                      int code = 0)
{
    auto response = ack("get_sdcard_capacity", code);
    response["data"] = capacity;
    return response;
}

bool receiveRelay(QUdpSocket &box, mavlink_message_t *message, mavlink_vk_payload_data_relay_t *relay,
                  QHostAddress *sender = nullptr, quint16 *senderPort = nullptr)
{
    if (!box.hasPendingDatagrams() && !box.waitForReadyRead(1000)) return false;
    const auto datagram = box.receiveDatagram();
    if (sender) *sender = datagram.senderAddress();
    if (senderPort) *senderPort = datagram.senderPort();
    mavlink_message_t rx{};
    mavlink_status_t status{}, result{};
    int packets = 0;
    for (const char byte : datagram.data()) {
        if (mavlink_frame_char_buffer(&rx, &status, static_cast<uint8_t>(byte), message, &result)
            == MAVLINK_FRAMING_OK) ++packets;
    }
    if (packets != 1 || message->magic != MAVLINK_STX
        || message->msgid != MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY
        || datagram.data().size() != message->len + MAVLINK_NUM_NON_PAYLOAD_BYTES) return false;
    mavlink_msg_vk_payload_data_relay_decode(message, relay);
    return true;
}

void send(QUdpSocket &box, const RoukePayloadController &controller,
          const QJsonObject &object, int address = 7, int lengthOverride = -1)
{
    const auto bytes = messageBytes(object, address, lengthOverride);
    QCOMPARE(box.writeDatagram(bytes, QHostAddress::LocalHost, controller.boundPort()), qint64(bytes.size()));
}

QJsonObject receiveRequest(QUdpSocket &box)
{
    if (!box.hasPendingDatagrams()) box.waitForReadyRead(1000);
    const auto datagram = box.receiveDatagram();
    mavlink_message_t rx{}, message{};
    mavlink_status_t status{}, result{};
    for (const char byte : datagram.data()) {
        if (mavlink_frame_char_buffer(&rx, &status, static_cast<uint8_t>(byte), &message, &result)
            != MAVLINK_FRAMING_OK) continue;
        if (message.magic != MAVLINK_STX || message.msgid != MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY) return {};
        mavlink_vk_payload_data_relay_t relay{};
        mavlink_msg_vk_payload_data_relay_decode(&message, &relay);
        if (relay.payload_addr != 7 || relay.reserve != 0) return {};
        QJsonObject object;
        if (RoukeProtocol::decodeFrame(QByteArray(reinterpret_cast<char *>(relay.data), relay.data_len), &object)) return object;
    }
    return {};
}

QJsonObject receiveStreamRequest(QUdpSocket &box, QHostAddress *sender = nullptr, quint16 *senderPort = nullptr)
{
    QByteArray frame;
    for (int index = 0; index < 16; ++index) {
        mavlink_message_t message{};
        mavlink_vk_payload_data_relay_t relay{};
        if (!receiveRelay(box, &message, &relay, sender, senderPort) || relay.payload_addr != 7
            || relay.reserve != 0 || relay.data_len < 1 || relay.data_len > 128) return {};
        frame.append(reinterpret_cast<const char *>(relay.data), relay.data_len);
        if (frame.size() < 4) continue;
        const int length = static_cast<quint8>(frame.at(2))
            | (static_cast<quint8>(frame.at(3)) << 8);
        if (frame.size() < length + 7) continue;
        QJsonObject object;
        return RoukeProtocol::decodeFrame(frame, &object) ? object : QJsonObject{};
    }
    return {};
}

QJsonObject parameterReport(const QJsonObject &request, int value)
{
    const QString command = request.value("cmd").toString();
    auto response = ack(command);
    response["data"] = QJsonObject{{command == QStringLiteral("lr1_image_size") ? "size" : "value", value}};
    return response;
}

void completeParameterInitialization(QUdpSocket &box, RoukePayloadController &controller)
{
    QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
    const QStringList commands{"lr1_iso", "lr1_white_balance", "lr1_focus_value_get", "lr1_image_size"};
    const QList<int> values{2, 3, 100, 1};
    controller.initializeCameraParameters();
    for (int i = 0; i < commands.size(); ++i) {
        QTRY_VERIFY(box.hasPendingDatagrams());
        const auto request = receiveStreamRequest(box);
        QCOMPARE(request.value("cmd").toString(), commands.at(i));
        sendStream(box, controller, parameterReport(request, values.at(i)));
        QTRY_COMPARE(finished.count(), i + 1);
    }
    QTRY_VERIFY(!controller.pending());
    QCOMPARE(controller.cameraParameters().size(), 4);
}
}

namespace {
void waitForOfflineTimeRoute(RoukePayloadController &controller)
{
    QTRY_VERIFY_WITH_TIMEOUT(controller.timeSyncStates().value("osdk").toMap().value("routeReady").toBool(), 11000);
    QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("routePort").toUInt(), uint(14603));
    QVERIFY(!controller.responding());
}

QJsonObject clockVersionReply()
{
    auto reply = ack("get_version");
    reply["source"] = "osdk";
    return reply;
}

QJsonObject clockHeartbeat(const QString &source = QStringLiteral("psdk"))
{
    auto reply = ack("heartbeat");
    reply["type"] = "req";
    reply["source"] = source;
    if (source == QStringLiteral("psdk")) reply["data"] = QJsonObject{{"isOsdkOnline", true}};
    return reply;
}

// The independent service learns the return endpoint from get_version and then
// sends one heartbeat per second, without a get_version acknowledgement.
struct ClockWirePeer {
    explicit ClockWirePeer(RoukePayloadController &controller) : controller(&controller)
    {
        heartbeatTimer.setInterval(1000);
        QObject::connect(&heartbeatTimer, &QTimer::timeout, &socket, [this]() {
            reply(clockHeartbeat("osdk"));
        });
        QObject::connect(&socket, &QUdpSocket::readyRead, &socket, [this]() {
            while (socket.hasPendingDatagrams()) {
                QHostAddress sender;
                quint16 senderPort = 0;
                const auto request = receiveStreamRequest(socket, &sender, &senderPort);
                valid = valid && !request.isEmpty();
                const QString command = request.value("cmd").toString();
                if (command == QStringLiteral("time_sync")) syncs.append(request);
                else if (command == QStringLiteral("get_version")) {
                    probes.append(request);
                    if (heartbeatServiceEnabled && socket.localPort() == 14603
                        && request.value("target").toString() == QStringLiteral("osdk")) {
                        returnAddress = sender;
                        returnPort = senderPort;
                        if (!heartbeatTimer.isActive()) heartbeatTimer.start();
                        reply(clockHeartbeat("osdk"));
                    }
                } else other.append(request);
            }
        });
    }
    bool bind(quint16 port = 0) { return socket.bind(QHostAddress(QHostAddress::LocalHost), port, QUdpSocket::DontShareAddress); }
    void setHeartbeatServiceEnabled(bool enabled) {
        heartbeatServiceEnabled = enabled;
        if (!enabled) {
            heartbeatTimer.stop();
            returnAddress.clear();
            returnPort = 0;
        }
    }
    void reply(const QJsonObject &object) {
        const auto frame = rawFrame(object);
        const bool service = socket.localPort() == 14603;
        const QHostAddress address = service && returnPort ? returnAddress : QHostAddress(QHostAddress::LocalHost);
        const quint16 port = service && returnPort ? returnPort : controller->boundPort();
        for (int offset = 0; offset < frame.size(); offset += 128) {
            const auto bytes = fragmentBytes(frame.mid(offset, 128), 7, service ? 1 : 42, service ? 192 : 77);
            QCOMPARE(socket.writeDatagram(bytes, address, port), qint64(bytes.size()));
        }
    }
    int count(const QString &target) const {
        int result = 0;
        for (const auto &request : syncs) if (request.value("target").toString() == target) ++result;
        return result;
    }
    void confirm(const QString &source, int code = 0) {
        auto response = ack("time_sync", code);
        response["source"] = source;
        reply(response);
    }
    RoukePayloadController *controller;
    QUdpSocket socket;
    QTimer heartbeatTimer;
    QHostAddress returnAddress;
    quint16 returnPort = 0;
    QList<QJsonObject> syncs, probes, other;
    bool heartbeatServiceEnabled = false;
    bool valid = true;
};

void keepPayloadAlive(QTimer &timer, ClockWirePeer &box)
{
    timer.setInterval(1000);
    QObject::connect(&timer, &QTimer::timeout, &timer, [&box]() { box.reply(clockHeartbeat()); });
    timer.start();
    box.reply(clockHeartbeat());
}
}

class RoukePayloadControllerTest : public QObject
{
    Q_OBJECT
private slots:
    void tofPushReassemblesAndPublishesOnlyTelemetryChanges()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy state(&controller, &RoukePayloadController::stateChanged);
        QSignalSpy values(&controller, &RoukePayloadController::tofDistanceChanged);
        QVERIFY(!controller.tofDistanceKnown());

        const auto frame = rawFrame(tofPush());
        auto wire = fragmentBytes(frame.left(41), 7, 42, 77, 0, -1, 0xA1);
        QCOMPARE(box.writeDatagram(wire, QHostAddress::LocalHost, controller.boundPort()), qint64(wire.size()));
        QTest::qWait(30);
        QVERIFY(!controller.tofDistanceKnown());
        QVERIFY(!controller.responding());
        wire = fragmentBytes(frame.mid(41), 7, 42, 77, 1, -1, 0xC1);
        QCOMPARE(box.writeDatagram(wire, QHostAddress::LocalHost, controller.boundPort()), qint64(wire.size()));
        QTRY_VERIFY(controller.tofDistanceKnown());
        QCOMPARE(controller.tofDistanceMeters(), 42);
        QVERIFY(controller.responding());
        QCOMPARE(values.count(), 1);
        QCOMPARE(state.count(), 1);

        for (int index = 0; index < 20; ++index) sendStream(box, controller, tofPush());
        QTest::qWait(50);
        QCOMPARE(values.count(), 1); // Same reading refreshes freshness without repainting.
        QCOMPARE(state.count(), 1);
        sendStream(box, controller, tofPush(0));
        QTRY_COMPARE(controller.tofDistanceMeters(), 0);
        QVERIFY(controller.tofDistanceKnown());
        QCOMPARE(values.count(), 2);
        QCOMPARE(state.count(), 1);
        sendStream(box, controller, tofPush(std::numeric_limits<int>::max()));
        QTRY_COMPARE(controller.tofDistanceMeters(), std::numeric_limits<int>::max());
        QCOMPARE(state.count(), 1);
        QVERIFY(!box.hasPendingDatagrams()); // Push reception issues no query or ACK.
    }

    void tofPushRejectsInvalidEnvelopeAndValues_data()
    {
        QTest::addColumn<QJsonObject>("object");
        const auto add = [](const char *name, const char *field, const QJsonValue &value) {
            auto object = tofPush();
            object[field] = value;
            QTest::newRow(name) << object;
        };
        add("target-osdk", "target", "osdk");
        add("source-osdk", "source", "osdk");
        add("ack", "type", "ack");
        add("error-code", "code", 1);
        add("fractional-code", "code", 0.5);
        add("string-code", "code", "0");
        add("missing-code", "code", QJsonValue());
        add("missing-distance", "data", QJsonObject{});
        for (const auto &entry : QList<QPair<const char *, QJsonValue>>{
                 {"negative", -1}, {"fraction", 1.25}, {"text", "42"}, {"boolean", true},
                 {"null", QJsonValue()}, {"overflow", double(std::numeric_limits<int>::max()) + 1}}) {
            QTest::newRow(entry.first) << tofPush(entry.second);
        }
    }

    void tofPushRejectsInvalidEnvelopeAndValues()
    {
        QFETCH(QJsonObject, object);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy values(&controller, &RoukePayloadController::tofDistanceChanged);
        sendStream(box, controller, object);
        QTest::qWait(30);
        QVERIFY(!controller.responding());
        QVERIFY(!controller.tofDistanceKnown());
        QCOMPARE(values.count(), 0);
        sendStream(box, controller, tofPush(23));
        QTRY_VERIFY(controller.tofDistanceKnown());
        sendStream(box, controller, object);
        QTest::qWait(30);
        QCOMPARE(controller.tofDistanceMeters(), 23);
        QCOMPARE(values.count(), 1);
    }

    void tofPushDoesNotCompleteOrModifyCameraCommand()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter("whiteBalance", 5));
        QCOMPARE(receiveRequest(box).value("cmd").toString(), QStringLiteral("lr1_white_balance"));
        QVERIFY(!controller.setCameraParameter("unknown", 1));
        const QString error = controller.lastError();
        const auto parameters = controller.cameraParameters();
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        sendStream(box, controller, tofPush(30));
        QTRY_VERIFY(controller.tofDistanceKnown());
        QVERIFY(controller.pending());
        QCOMPARE(controller.pendingParameter(), QStringLiteral("whiteBalance"));
        QCOMPARE(controller.cameraParameters(), parameters);
        QCOMPARE(controller.lastError(), error);
        QCOMPARE(finished.count(), 0);
    }

    void tofPushKeepsNormalEndpointAndPayloadFilters()
    {
        QUdpSocket box, service;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(service.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        sendTimeServiceReply(service, controller, tofPush());
        sendStream(box, controller, tofPush(), 8);
        auto wire = fragmentBytes(rawFrame(tofPush()));
        wire[wire.size() - 1] = wire.at(wire.size() - 1) ^ 1;
        box.writeDatagram(wire, QHostAddress::LocalHost, controller.boundPort());
        QTest::qWait(50);
        QVERIFY(!controller.responding());
        QVERIFY(!controller.tofDistanceKnown());
        sendStream(box, controller, tofPush());
        QTRY_VERIFY(controller.tofDistanceKnown());
    }

    void tofPushClearsOnEndpointChangeAndDisable()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        sendStream(box, controller, tofPush());
        QTRY_VERIFY(controller.tofDistanceKnown());
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 8);
        QVERIFY(!controller.tofDistanceKnown());
        sendStream(box, controller, tofPush(11), 8);
        QTRY_VERIFY(controller.tofDistanceKnown());
        QCOMPARE(controller.tofDistanceMeters(), 11);
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 8);
        QVERIFY(!controller.tofDistanceKnown());
    }

    void tofPushExpiresIndependentlyOfHeartbeat_data()
    {
        QTest::addColumn<bool>("keepAlive");
        QTest::newRow("heartbeat-continues") << true;
        QTest::newRow("payload-disconnected") << false;
    }

    void tofPushExpiresIndependentlyOfHeartbeat()
    {
        QFETCH(bool, keepAlive);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        sendStream(box, controller, tofPush());
        QTRY_VERIFY(controller.tofDistanceKnown());
        QTimer traffic;
        connect(&traffic, &QTimer::timeout, &traffic, [&]() {
            if (keepAlive) sendStream(box, controller, clockHeartbeat());
            // Invalid readings must not extend the measurement's lifetime.
            sendStream(box, controller, tofPush(-1));
        });
        traffic.start(500);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.tofDistanceKnown(), 11500);
        QCOMPARE(controller.responding(), keepAlive);
    }

    void programRestartUsesPayloadWireAndKeepsExitIndependent()
    {
        QUdpSocket box, stranger;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(stranger.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        QCOMPARE(controller.programRestartStatus(), QString("idle"));
        QVERIFY(controller.exitPayloadProgram());
        receiveStreamRequest(box);
        QVERIFY(!controller.restartPayloadProgram());
        QCOMPARE(controller.programRestartStatus(), QString("idle"));
        QCOMPARE(controller.programExitStatus(), QString("pending"));
        sendStream(box, controller, ack("program_restart"));
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("idle"));
        QCOMPARE(finished.count(), 0);
        sendStream(box, controller, ack("program_exit"));
        QTRY_COMPARE(controller.programExitStatus(), QString("success"));
        controller.refreshCameraParameters(); // Cancel queued work on restart too.
        QVERIFY(controller.restartPayloadProgram());
        QCOMPARE(controller.pendingCommand(), QString("program_restart"));
        QCOMPARE(controller.programRestartStatus(), QString("pending"));
        const QJsonObject expected{{"source", "msdk"}, {"target", "psdk"}, {"type", "req"},
                                   {"cmd", "program_restart"}, {"code", 0}, {"msg", ""}, {"data", QJsonObject{}}};
        QCOMPARE(receiveStreamRequest(box), expected);
        QVERIFY(!controller.restartPayloadProgram());
        QVERIFY(!controller.exitPayloadProgram());
        QCOMPARE(controller.programExitStatus(), QString("success"));
        sendStream(stranger, controller, ack("program_restart"));
        sendStream(box, controller, ack("program_restart"), 8);
        auto wrong = ack("program_restart");
        wrong["source"] = "osdk";
        sendStream(box, controller, wrong);
        wrong = ack("program_restart");
        wrong["target"] = "osdk";
        sendStream(box, controller, wrong);
        sendStream(box, controller, ack("program_exit"));
        QTest::qWait(40);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(controller.programRestartStatus(), QString("pending"));
        QVERIFY(!box.hasPendingDatagrams());
        sendStream(box, controller, ack("program_restart"));
        QTRY_COMPARE(finished.count(), 2);
        QCOMPARE(finished.last().at(0).toString(), QString("program_restart"));
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(controller.programRestartStatus(), QString("success"));
        QCOMPARE(controller.programExitStatus(), QString("success"));
        controller.notifyVideoFrameReceived();
        controller.initializeCameraParameters();
        sendStream(box, controller, ack("program_restart"));
        QTest::qWait(40);
        QCOMPARE(finished.count(), 2);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void programRestartRejectionCanBeExplicitlyRetried()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.restartPayloadProgram());
        receiveStreamRequest(box);
        sendStream(box, controller, ack("program_restart", 1));
        QTRY_COMPARE(controller.programRestartStatus(), QString("failed"));
        QCOMPARE(controller.programExitStatus(), QString("idle"));
        QVERIFY(!controller.pending());
        QVERIFY(!controller.lastError().isEmpty());
        QTest::qWait(30);
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.restartPayloadProgram());
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("program_restart"));
        sendStream(box, controller, ack("program_restart"));
        QTRY_COMPARE(controller.programRestartStatus(), QString("success"));
        QVERIFY(controller.lastError().isEmpty());
    }

    void programRestartTimeoutDoesNotRetryOrConfirmLateAcknowledgements()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        QVERIFY(controller.restartPayloadProgram());
        receiveStreamRequest(box);
        QTRY_COMPARE_WITH_TIMEOUT(controller.programRestartStatus(), QString("timeout"), 4500);
        QCOMPARE(finished.count(), 1);
        QVERIFY(!finished.last().at(1).toBool());
        QCOMPARE(controller.programExitStatus(), QString("idle"));
        QVERIFY(!box.hasPendingDatagrams());
        sendStream(box, controller, ack("program_restart"));
        QTest::qWait(30);
        QCOMPARE(controller.programRestartStatus(), QString("timeout"));
        QCOMPARE(finished.count(), 1);
        QVERIFY(controller.restartPayloadProgram());
        receiveStreamRequest(box);
        sendStream(box, controller, ack("program_restart"));
        QTRY_COMPARE(finished.count(), 2);
        QCOMPARE(controller.programRestartStatus(), QString("uncertain"));
        QVERIFY(!finished.last().at(1).toBool());
        // A restart timeout must not poison the distinct exit command.
        QVERIFY(controller.exitPayloadProgram());
        receiveStreamRequest(box);
        sendStream(box, controller, ack("program_exit"));
        QTRY_COMPARE(controller.programExitStatus(), QString("success"));
        QCOMPARE(controller.programRestartStatus(), QString("uncertain"));
    }

    void programRestartSubmissionAndEndpointChangesKeepStatusHonest()
    {
        QUdpSocket box, other;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(other.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QVERIFY(!controller.restartPayloadProgram());
        QCOMPARE(controller.programRestartStatus(), QString("failed"));
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QCOMPARE(controller.programRestartStatus(), QString("idle"));
        QVERIFY(controller.restartPayloadProgram());
        receiveStreamRequest(box);
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 7);
        QCOMPARE(controller.programRestartStatus(), QString("failed"));
        QVERIFY(!controller.pending());
        controller.setConfiguration(true, "127.0.0.1", other.localPort(), 0, 7);
        QCOMPARE(controller.programRestartStatus(), QString("idle"));
        QCOMPARE(controller.programExitStatus(), QString("idle"));
    }

    void programExitUsesPayloadWireAndRequiresMatchingAck()
    {
        QUdpSocket box, stranger;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(stranger.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        QCOMPARE(controller.programExitStatus(), QString("idle"));
        QVERIFY(!controller.responding());
        controller.initializeCameraParameters(); // Queued reads must be retired by exit.
        QVERIFY(controller.exitPayloadProgram());
        QCOMPARE(controller.pendingCommand(), QString("program_exit"));
        QCOMPARE(controller.programExitStatus(), QString("pending"));
        const QJsonObject expected{{"source", "msdk"}, {"target", "psdk"}, {"type", "req"},
                                   {"cmd", "program_exit"}, {"code", 0}, {"msg", ""}, {"data", QJsonObject{}}};
        QCOMPARE(receiveStreamRequest(box), expected);
        QVERIFY(!controller.exitPayloadProgram());
        QCOMPARE(controller.programExitStatus(), QString("pending"));
        sendStream(stranger, controller, ack("program_exit"));
        sendStream(box, controller, ack("program_exit"), 8);
        auto wrong = ack("program_exit");
        wrong["source"] = "osdk";
        sendStream(box, controller, wrong);
        wrong = ack("program_exit");
        wrong["target"] = "osdk";
        sendStream(box, controller, wrong);
        sendStream(box, controller, ack("lr1_take_photo"));
        QTest::qWait(40);
        QCOMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("idle"));
        QCOMPARE(finished.count(), 0);
        QVERIFY(controller.pending());
        QVERIFY(!box.hasPendingDatagrams());
        sendStream(box, controller, ack("program_exit"));
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(finished.last().at(0).toString(), QString("program_exit"));
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(controller.programExitStatus(), QString("success"));
        QVERIFY(!controller.pending());
        controller.notifyVideoFrameReceived();
        controller.initializeCameraParameters();
        sendStream(box, controller, ack("program_exit"));
        QTest::qWait(50);
        QCOMPARE(finished.count(), 1);
        QVERIFY(!box.hasPendingDatagrams()); // No parameter reads, time sync, or exit retry.
    }

    void programExitRejectionCanBeExplicitlyRetried()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.exitPayloadProgram());
        receiveStreamRequest(box);
        sendStream(box, controller, ack("program_exit", 1));
        QTRY_COMPARE(controller.programExitStatus(), QString("failed"));
        QVERIFY(!controller.pending());
        QVERIFY(!controller.lastError().isEmpty());
        QTest::qWait(30);
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.exitPayloadProgram());
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("program_exit"));
        sendStream(box, controller, ack("program_exit"));
        QTRY_COMPARE(controller.programExitStatus(), QString("success"));
        QVERIFY(controller.lastError().isEmpty());
    }

    void programExitTimeoutNeverRetriesOrClaimsLateAckSuccess()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        QVERIFY(controller.exitPayloadProgram());
        receiveStreamRequest(box);
        QTRY_COMPARE_WITH_TIMEOUT(controller.programExitStatus(), QString("timeout"), 4500);
        QCOMPARE(finished.count(), 1);
        QVERIFY(!finished.last().at(1).toBool());
        QVERIFY(!box.hasPendingDatagrams());
        sendStream(box, controller, ack("program_exit"));
        QTest::qWait(30);
        QCOMPARE(controller.programExitStatus(), QString("timeout"));
        QCOMPARE(finished.count(), 1);
        QVERIFY(controller.exitPayloadProgram());
        receiveStreamRequest(box);
        sendStream(box, controller, ack("program_exit"));
        QTRY_COMPARE(finished.count(), 2);
        QCOMPARE(controller.programExitStatus(), QString("uncertain"));
        QVERIFY(!finished.last().at(1).toBool());
    }

    void programExitSubmissionAndEndpointChangesKeepStatusHonest()
    {
        QUdpSocket box, other;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(other.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QVERIFY(!controller.exitPayloadProgram());
        QCOMPARE(controller.programExitStatus(), QString("failed"));
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QCOMPARE(controller.programExitStatus(), QString("idle"));
        QVERIFY(controller.exitPayloadProgram());
        receiveStreamRequest(box);
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 7);
        QCOMPARE(controller.programExitStatus(), QString("failed"));
        QVERIFY(!controller.pending());
        controller.setConfiguration(true, "127.0.0.1", other.localPort(), 0, 7);
        QCOMPARE(controller.programExitStatus(), QString("idle"));
    }

    void automaticTimeSyncWaitsForIndependentComputerEvidence()
    {
        RoukePayloadController controller;
        ClockWirePeer box(controller), service(controller);
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        controller.enableStartupTimeSync();
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        QTimer payloadAlive;
        keepPayloadAlive(payloadAlive, box);
        const auto ordinary = ordinaryHeartbeatBytes();
        QCOMPARE(box.socket.writeDatagram(ordinary, QHostAddress::LocalHost, controller.boundPort()), qint64(ordinary.size()));
        box.reply(ack("get_version"));
        box.reply(clockVersionReply());
        box.reply(clockHeartbeat("osdk")); // Shared-router traffic does not identify the independent service.
        service.reply(clockVersionReply()); // A version ACK does not substitute for its periodic heartbeat.
        box.confirm("osdk"); // An unsolicited clock ACK is not an online probe.
        QTest::qWait(10500);
        QVERIFY(box.valid && service.valid);
        QVERIFY(!box.probes.isEmpty());
        QVERIFY(!service.probes.isEmpty());
        QCOMPARE(service.probes.first().value("target").toString(), QString("osdk"));
        QCOMPARE(box.syncs.size(), 0);
        QCOMPARE(service.syncs.size(), 0);
        for (const auto &probe : box.probes) QCOMPARE(probe.value("target").toString(), QString("psdk"));
        const int priorProbes = service.probes.size();
        // QGC was already running when the computer finally came online.
        // The next query registers the actual return endpoint and starts heartbeats.
        service.setHeartbeatServiceEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(service.probes.size() > priorProbes, 6000);
        QCOMPARE(service.returnPort, controller.boundPort());
        QCOMPARE(service.returnAddress, QHostAddress(QHostAddress::LocalHost));
        QTRY_COMPARE(box.count("osdk"), 1);
        QTRY_COMPARE(box.count("psdk"), 1);
        QVERIFY(service.syncs.isEmpty());
    }

    void automaticTimeSyncAcceptsEitherHeartbeatOrder_data()
    {
        QTest::addColumn<bool>("payloadFirst");
        QTest::newRow("payload-first") << true;
        QTest::newRow("computer-first") << false;
    }

    void automaticTimeSyncAcceptsEitherHeartbeatOrder()
    {
        QFETCH(bool, payloadFirst);
        RoukePayloadController controller;
        ClockWirePeer box(controller), service(controller);
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        controller.enableStartupTimeSync();
        const auto computer = clockHeartbeat("osdk");
        if (payloadFirst) box.reply(clockHeartbeat());
        else service.reply(computer);
        QTest::qWait(100);
        QVERIFY(box.syncs.isEmpty() && service.syncs.isEmpty());
        if (payloadFirst) service.reply(computer);
        else box.reply(clockHeartbeat());
        QTRY_COMPARE(box.count("osdk"), 1);
        QTRY_COMPARE(box.count("psdk"), 1);
        QVERIFY(service.syncs.isEmpty());
        QCOMPARE(box.syncs.first().value("source").toString(), QString("msdk"));
        QCOMPARE(box.syncs.first().value("type").toString(), QString("req"));
        QCOMPARE(box.syncs.first().value("data").toObject().size(), 6);
        box.confirm("osdk");
        box.confirm("psdk");
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QTRY_COMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("success"));
        for (int i = 0; i < 3; ++i) {
            service.reply(computer);
            box.reply(clockHeartbeat());
            controller.enableStartupTimeSync();
        }
        QTest::qWait(100);
        QCOMPARE(box.syncs.size(), 2);
        QVERIFY(service.syncs.isEmpty());
        // Rebinding the same endpoint while both peers remain alive does not
        // represent another device power-up or grant a second automatic send.
        controller.setConfiguration(false, "127.0.0.1", box.socket.localPort(), 0, 7);
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        service.reply(computer);
        box.reply(clockHeartbeat());
        QTest::qWait(100);
        QCOMPARE(box.syncs.size(), 2);
        QVERIFY(service.syncs.isEmpty());
    }

    void automaticTimeSyncDirectWindowThenLatePayload_data()
    {
        QTest::addColumn<bool>("confirmComputer");
        QTest::newRow("confirmed-computer") << true;
        QTest::newRow("computer-timeout-not-retried") << false;
    }

    void automaticTimeSyncDirectWindowThenLatePayload()
    {
        QFETCH(bool, confirmComputer);
        RoukePayloadController controller;
        ClockWirePeer box(controller), service(controller);
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        service.setHeartbeatServiceEnabled(true);
        controller.enableStartupTimeSync();
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        QTRY_VERIFY(!service.probes.isEmpty());
        // Continuous heartbeats keep OSDK online without moving the original
        // ten-second payload-observation deadline.
        QTest::qWait(9000);
        QCOMPARE(service.syncs.size(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(service.count("osdk"), 1, 2500);
        QVERIFY(box.syncs.isEmpty());
        QVERIFY(!controller.responding());
        if (confirmComputer) {
            service.confirm("osdk");
            QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        } else {
            QTRY_COMPARE_WITH_TIMEOUT(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("timeout"), 4500);
        }
        QTimer payloadAlive;
        keepPayloadAlive(payloadAlive, box);
        QTRY_COMPARE(box.count("psdk"), 1);
        QCOMPARE(box.count("osdk"), 0);
        box.confirm("psdk", 1); // Rejection, like a timeout, consumes this cycle's single attempt.
        QTRY_COMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("failed"));
        QTest::qWait(4200);
        QCOMPARE(service.count("osdk"), 1);
        QCOMPARE(box.count("psdk"), 1);
        QCOMPARE(box.count("osdk"), 0);
        QVERIFY(controller.synchronizeTime("osdk")); // Manual uses the current cached payload route.
        QTRY_COMPARE(box.count("osdk"), 1);
        box.confirm("osdk");
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(box.valid && service.valid);
    }

    void automaticTimeSyncValidatesIndependentComputerReply()
    {
        RoukePayloadController controller;
        ClockWirePeer box(controller), service(controller);
        QUdpSocket stranger;
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        QVERIFY(stranger.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        controller.enableStartupTimeSync();
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        box.reply(clockHeartbeat());
        const auto heartbeat = clockHeartbeat("osdk");
        sendTimeServiceReply(stranger, controller, heartbeat);
        sendTimeServiceReply(service.socket, controller, heartbeat, 8);
        sendStream(service.socket, controller, heartbeat); // Wrong service SYSID/COMPID.
        auto invalid = heartbeat;
        invalid["code"] = 1;
        service.reply(invalid);
        invalid["code"] = true;
        service.reply(invalid);
        invalid = heartbeat;
        invalid["source"] = "psdk";
        service.reply(invalid);
        invalid = heartbeat;
        invalid["target"] = "osdk";
        service.reply(invalid);
        invalid = heartbeat;
        invalid["type"] = "ack";
        service.reply(invalid);
        auto corrupt = fragmentBytes(rawFrame(heartbeat), 7, 1, 192);
        corrupt[corrupt.size() - 1] = char(corrupt.back() ^ 1);
        QCOMPARE(service.socket.writeDatagram(corrupt, QHostAddress::LocalHost, controller.boundPort()), qint64(corrupt.size()));
        QTest::qWait(100);
        QVERIFY(box.syncs.isEmpty() && service.syncs.isEmpty());
        const auto frame = rawFrame(heartbeat);
        sendTimeServiceFragment(service.socket, controller, frame.left(20));
        QTest::qWait(30);
        QVERIFY(box.syncs.isEmpty());
        sendTimeServiceFragment(box.socket, controller, frame.mid(20)); // Different source port cannot complete it.
        QTest::qWait(30);
        QVERIFY(box.syncs.isEmpty());
        sendTimeServiceFragment(service.socket, controller, frame.mid(20));
        QTRY_COMPARE(box.count("osdk"), 1);
        QTRY_COMPARE(box.count("psdk"), 1);
        QVERIFY(service.syncs.isEmpty());
    }

    void automaticTimeSyncQueuedAcksCannotConfirmNewRequests()
    {
        RoukePayloadController controller;
        ClockWirePeer box(controller), service(controller);
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        auto computerAck = ack("time_sync");
        computerAck["source"] = "osdk";
        const auto batch = messageBytes(clockHeartbeat())
            + messageBytes(computerAck) + messageBytes(ack("time_sync"));
        service.reply(clockHeartbeat("osdk"));
        QCOMPARE(box.socket.writeDatagram(batch, QHostAddress::LocalHost, controller.boundPort()), qint64(batch.size()));
        controller.enableStartupTimeSync();
        QTRY_COMPARE(box.syncs.size(), 2);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        QCOMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("pending"));
        box.confirm("osdk");
        box.confirm("psdk");
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QTRY_COMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(service.syncs.isEmpty());
    }

    void automaticTimeSyncDoesNotReplacePendingDirectRequest()
    {
        RoukePayloadController controller;
        ClockWirePeer box(controller), service(controller);
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        QVERIFY(controller.synchronizeTime("osdk"));
        QTRY_COMPARE(service.count("osdk"), 1);
        controller.enableStartupTimeSync();
        service.reply(clockHeartbeat("osdk"));
        box.reply(clockHeartbeat());
        QTRY_COMPARE(box.count("psdk"), 1);
        QCOMPARE(box.count("osdk"), 0);
        box.confirm("osdk"); // Current request is still pinned to 14603.
        box.confirm("psdk");
        QTest::qWait(100);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        QCOMPARE(box.count("osdk"), 0);
        service.confirm("osdk");
        QTRY_COMPARE(box.count("osdk"), 1); // Manual completion did not consume automatic work.
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        box.confirm("osdk");
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(controller.synchronizeTime("osdk"));
        QTRY_COMPARE(box.count("osdk"), 2);
        box.confirm("osdk");
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QCOMPARE(service.count("osdk"), 1);
    }

    void automaticTimeSyncRenewsOnlyDisconnectedDevice_data()
    {
        QTest::addColumn<bool>("computerDisconnects");
        QTest::newRow("computer-cycle") << true;
        QTest::newRow("payload-cycle") << false;
    }

    void automaticTimeSyncRenewsOnlyDisconnectedDevice()
    {
        QFETCH(bool, computerDisconnects);
        RoukePayloadController controller;
        ClockWirePeer box(controller), service(controller);
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        service.setHeartbeatServiceEnabled(true);
        controller.enableStartupTimeSync();
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        QTimer payloadAlive;
        keepPayloadAlive(payloadAlive, box);
        QTRY_COMPARE(box.count("osdk"), 1);
        QTRY_COMPARE(box.count("psdk"), 1);
        box.confirm("osdk");
        box.confirm("psdk");
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QTRY_COMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("success"));
        if (computerDisconnects) service.setHeartbeatServiceEnabled(false);
        else payloadAlive.stop();
        QTimer unrelatedTraffic;
        unrelatedTraffic.setInterval(1000);
        connect(&unrelatedTraffic, &QTimer::timeout, &unrelatedTraffic, [&]() {
            box.reply(clockHeartbeat("osdk"));
            service.reply(clockVersionReply());
        });
        unrelatedTraffic.start();
        QTest::qWait(11200);
        QCOMPARE(box.count("osdk"), 1);
        QCOMPARE(box.count("psdk"), 1);
        if (computerDisconnects) {
            service.setHeartbeatServiceEnabled(true);
            service.reply(clockHeartbeat("osdk"));
        } else box.reply(clockHeartbeat());
        QTRY_COMPARE(box.count(computerDisconnects ? "osdk" : "psdk"), 2);
        QCOMPARE(box.count(computerDisconnects ? "psdk" : "osdk"), 1);
        QVERIFY(service.syncs.isEmpty());
    }

    void automaticTimeSyncPowerCycleWithoutPayload_data()
    {
        QTest::addColumn<bool>("reopenQgc");
        QTest::newRow("qgc-keeps-running") << false;
        QTest::newRow("qgc-reopened-new-return-port") << true;
    }

    void automaticTimeSyncPowerCycleWithoutPayload()
    {
        QFETCH(bool, reopenQgc);
        RoukePayloadController first, reopened;
        RoukePayloadController *controller = &first;
        ClockWirePeer box(first), service(first);
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        service.setHeartbeatServiceEnabled(true);
        first.enableStartupTimeSync();
        first.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        QTimer payloadAlive;
        keepPayloadAlive(payloadAlive, box);
        QTRY_COMPARE(box.count("osdk"), 1);
        QTRY_COMPARE(box.count("psdk"), 1);
        box.confirm("osdk");
        box.confirm("psdk");
        QTRY_COMPARE(first.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QTRY_COMPARE(first.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("success"));
        const quint16 oldReturnPort = service.returnPort;
        QCOMPARE(oldReturnPort, first.boundPort());

        // Both devices lose power. The next power-up has no payload attached.
        payloadAlive.stop();
        service.setHeartbeatServiceEnabled(false);
        QTest::qWait(11200);
        QCOMPARE(box.syncs.size(), 2);
        QVERIFY(service.syncs.isEmpty());
        service.setHeartbeatServiceEnabled(true);
        QTRY_COMPARE_WITH_TIMEOUT(service.returnPort, first.boundPort(), 6000);
        if (reopenQgc) {
            // Keep the old socket bound until the new process's endpoint is
            // allocated, so the return-port update is deterministic.
            reopened.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
            QVERIFY(reopened.boundPort() != oldReturnPort);
            first.setConfiguration(false, "127.0.0.1", box.socket.localPort(), 0, 7);
            controller = &reopened;
            box.controller = controller;
            service.controller = controller;
            reopened.enableStartupTimeSync();
        }
        QTRY_COMPARE_WITH_TIMEOUT(service.returnPort, controller->boundPort(), 6000);
        QTest::qWait(9000);
        QVERIFY(service.syncs.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(service.count("osdk"), 1, 2500);
        QCOMPARE(box.count("osdk"), 1);
        QCOMPARE(box.count("psdk"), 1);
        QVERIFY(!controller->responding());
        QCOMPARE(controller->timeSyncStates().value("osdk").toMap().value("routePort").toUInt(), uint(14603));
        service.confirm("osdk");
        QTRY_COMPARE(controller->timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QTest::qWait(1200);
        QCOMPARE(service.count("osdk"), 1);

        // Automatic completion leaves manual synchronization available on the
        // cached direct route; the payload remains offline throughout.
        QVERIFY(controller->synchronizeTime("osdk"));
        QTRY_COMPARE(service.count("osdk"), 2);
        service.confirm("osdk");
        QTRY_COMPARE(controller->timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QTest::qWait(1200);
        QCOMPARE(service.count("osdk"), 2);
        QCOMPARE(box.syncs.size(), 2);
        QVERIFY(box.valid && service.valid);
    }

    void automaticTimeSyncMaintenanceSuppressesCurrentPayloadCycle()
    {
        RoukePayloadController controller;
        ClockWirePeer box(controller), service(controller);
        QVERIFY(box.bind());
        QVERIFY(service.bind(14603));
        service.setHeartbeatServiceEnabled(true);
        controller.enableStartupTimeSync();
        controller.setConfiguration(true, "127.0.0.1", box.socket.localPort(), 0, 7);
        QVERIFY(controller.exitPayloadProgram());
        QTRY_COMPARE(box.other.size(), 1);
        QCOMPARE(box.other.first().value("cmd").toString(), QString("program_exit"));
        box.reply(ack("program_exit"));
        box.reply(clockHeartbeat());
        QTRY_COMPARE(box.count("osdk"), 1);
        QCOMPARE(box.count("psdk"), 0);
        box.confirm("osdk");
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QTest::qWait(11200); // No PSDK heartbeat for a full offline interval.
        box.reply(clockHeartbeat());
        QTRY_COMPARE(box.count("psdk"), 1);
        QCOMPARE(box.count("osdk"), 1);
        QVERIFY(service.syncs.isEmpty());
    }

    void timeSyncTargetsAndCameraRemainIndependent()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QUdpSocket timeService;
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        const QDateTime local(QDate(2028, 2, 29), QTime(23, 59, 58), Qt::OffsetFromUTC, 8 * 3600);
        const QJsonObject fields{{"year", 2028}, {"month", 2}, {"day", 29},
                                 {"hour", 23}, {"minute", 59}, {"second", 58}};
        for (const QString &target : {QString("osdk"), QString("psdk")}) {
            QVERIFY(controller.synchronizeTime(target, local));
            const auto request = receiveStreamRequest(target == "osdk" ? timeService : box);
            QCOMPARE(request.value("cmd").toString(), QString("time_sync"));
            QCOMPARE(request.value("source").toString(), QString("msdk"));
            QCOMPARE(request.value("target").toString(), target);
            QCOMPARE(request.value("type").toString(), QString("req"));
            QCOMPARE(request.value("data").toObject(), fields);
            QVERIFY(!controller.synchronizeTime(target, local));
        }
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(!controller.pending());
        QVERIFY(controller.takePhoto());
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_take_photo"));
        QVERIFY(controller.sendGimbalSpeed(350, -350));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("gimbal_speed_ctrl"));
        QVERIFY(controller.requestSdCardStatus());
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("get_sdcard_capacity"));
        auto reply = ack("time_sync");
        reply["source"] = "osdk";
        sendTimeServiceReply(timeService, controller, reply);
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(!controller.responding());
        QCOMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("pending"));
        QCOMPARE(controller.pendingCommand(), QString("lr1_take_photo"));
        QVERIFY(controller.sdCardQueryPending());
        auto foreignCameraAck = ack("lr1_take_photo");
        foreignCameraAck["source"] = "osdk";
        sendStream(box, controller, foreignCameraAck);
        QTest::qWait(20);
        QCOMPARE(controller.pendingCommand(), QString("lr1_take_photo"));
        QVERIFY(!controller.responding());
        sendStream(box, controller, ack("time_sync", 1));
        QTRY_COMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("failed"));
        QVERIFY(controller.responding());
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        sendStream(box, controller, ack("lr1_take_photo"));
        QTRY_COMPARE(controller.photoCount(), 1);
        QVERIFY(controller.synchronizeTime("psdk", local.addSecs(1)));
        receiveStreamRequest(box);
        sendStream(box, controller, ack("time_sync"));
        QTRY_COMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(controller.timeSyncStates().value("psdk").toMap().value("time").toString().contains("23:59:59"));
    }

    void timeSyncRejectsInvalidAndUnrelatedReplies()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QUdpSocket timeService;
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        QVERIFY(!controller.synchronizeTime("psdk"));
        QCOMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("failed"));
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        QVERIFY(!controller.synchronizeTime("msdk"));
        QVERIFY(!controller.synchronizeTime("osdk", QDateTime{}));
        QVERIFY(!controller.sendCommand("time_sync"));
        QVERIFY(!controller.pending());
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.synchronizeTime("osdk"));
        receiveStreamRequest(timeService);
        auto reply = ack("time_sync");
        sendTimeServiceReply(timeService, controller, reply); // psdk cannot acknowledge osdk.
        reply["source"] = "osdk";
        sendTimeServiceReply(timeService, controller, reply, 8);
        reply["target"] = "psdk";
        sendTimeServiceReply(timeService, controller, reply);
        reply["target"] = "msdk";
        reply["type"] = "req";
        sendTimeServiceReply(timeService, controller, reply);
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        reply["type"] = "ack";
        sendTimeServiceReply(timeService, controller, reply);
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        reply["code"] = 1;
        sendTimeServiceReply(timeService, controller, reply); // No pending operation: retain result.
        QTest::qWait(20);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
    }

    void timeSyncRetiresPartialReplyAndResetsEndpoint()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QUdpSocket timeService;
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        auto reply = ack("time_sync");
        reply["source"] = "osdk";
        const auto bytes = rawFrame(reply);
        sendTimeServiceFragment(timeService, controller, bytes.left(20));
        QTest::qWait(30);
        QVERIFY(controller.synchronizeTime("osdk"));
        receiveStreamRequest(timeService);
        sendTimeServiceFragment(timeService, controller, bytes.mid(20));
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        sendTimeServiceReply(timeService, controller, reply);
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(controller.synchronizeTime("psdk"));
        receiveStreamRequest(box);
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 7);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QCOMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("failed"));
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        sendTimeServiceReply(timeService, controller, reply);
        QTest::qWait(20);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
    }

    void timeSyncTimeoutAfterManualRetry_data()
    {
        QTest::addColumn<int>("replyCode");
        QTest::addColumn<QString>("expectedStatus");
        QTest::addColumn<QString>("expectedMessage");
        QTest::newRow("accepted") << 0 << QString("success")
            << QString("Time synchronization confirmed by the device.");
        QTest::newRow("rejected") << 1 << QString("failed")
            << QString("The device rejected time synchronization.");
    }

    void timeSyncTimeoutAfterManualRetry()
    {
        QFETCH(int, replyCode);
        QFETCH(QString, expectedStatus);
        QFETCH(QString, expectedMessage);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QUdpSocket timeService;
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        QVERIFY(controller.synchronizeTime("osdk"));
        receiveStreamRequest(timeService);
        QTRY_COMPARE_WITH_TIMEOUT(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("timeout"), 4500);
        QVERIFY(!box.hasPendingDatagrams());
        auto reply = ack("time_sync");
        reply["source"] = "osdk";
        sendTimeServiceReply(timeService, controller, reply);
        QTest::qWait(20);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("timeout"));
        QVERIFY(!box.hasPendingDatagrams()); // A late ACK never retries or confirms an expired attempt.
        QVERIFY(controller.synchronizeTime("osdk"));
        receiveStreamRequest(timeService);
        reply["code"] = replyCode;
        sendTimeServiceReply(timeService, controller, reply);
        QTRY_VERIFY(controller.timeSyncStates().value("osdk").toMap().value("status").toString() != QString("pending"));
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), expectedStatus);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("message").toString(), expectedMessage);
        QVERIFY(!controller.responding());
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.synchronizeTime("psdk"));
        receiveStreamRequest(box);
        sendStream(box, controller, ack("time_sync"));
        QTRY_COMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("success"));
    }

    void timeSyncManualRetryRetiresOldPartialAck()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QUdpSocket timeService;
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        QVERIFY(controller.synchronizeTime("osdk"));
        receiveStreamRequest(timeService);
        auto reply = ack("time_sync");
        reply["source"] = "osdk";
        const auto frame = rawFrame(reply);
        // Keep this old partial frame fresh when the request times out, so
        // the request serial, not stream expiry, rejects its delayed tail.
        QTest::qWait(1000);
        sendTimeServiceFragment(timeService, controller, frame.left(20));
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        QTRY_COMPARE_WITH_TIMEOUT(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("timeout"), 3500);
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.synchronizeTime("osdk"));
        receiveStreamRequest(timeService);
        sendTimeServiceFragment(timeService, controller, frame.mid(20));
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(!controller.responding());
        sendTimeServiceReply(timeService, controller, reply);
        QTRY_VERIFY(controller.timeSyncStates().value("osdk").toMap().value("status").toString() != QString("pending"));
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("message").toString(),
                 QString("Time synchronization confirmed by the device."));
        QCOMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("idle"));
        QVERIFY(!controller.responding());
    }

    void timeSyncRoutesWithPayloadStateAndPinsPendingEndpoint()
    {
        QUdpSocket box, timeService;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        const QDateTime local(QDate(2026, 11, 23), QTime(10, 36, 2));

        QVERIFY(!controller.responding());
        QVERIFY(controller.synchronizeTime("osdk", local));
        const auto directRequest = receiveStreamRequest(timeService);
        QCOMPARE(directRequest.value("cmd").toString(), QString("time_sync"));
        QCOMPARE(directRequest.value("target").toString(), QString("osdk"));
        QCOMPARE(directRequest.value("data").toObject().value("second").toInt(), 2);
        QVERIFY(!box.hasPendingDatagrams());

        // A payload arriving during the direct request does not move its ACK route.
        auto heartbeat = ack("heartbeat");
        heartbeat["type"] = "req";
        sendStream(box, controller, heartbeat);
        QTRY_VERIFY(controller.responding());
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("routePort").toUInt(), uint(box.localPort()));
        auto reply = ack("time_sync");
        reply["source"] = "osdk";
        sendTimeServiceReply(box, controller, reply); // Same 1/192 identity, wrong endpoint.
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        sendTimeServiceReply(timeService, controller, reply);
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));

        // The next request uses the router because payload communication is now live.
        QVERIFY(controller.synchronizeTime("osdk", local.addSecs(1)));
        const auto routedRequest = receiveStreamRequest(box);
        QCOMPARE(routedRequest.value("cmd").toString(), QString("time_sync"));
        QCOMPARE(routedRequest.value("target").toString(), QString("osdk"));
        QCOMPARE(routedRequest.value("data").toObject().value("second").toInt(), 3);
        QVERIFY(!timeService.hasPendingDatagrams());
        sendTimeServiceReply(timeService, controller, reply);
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        sendStream(box, controller, reply); // The original router identity stays supported.
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));

        QVERIFY(controller.synchronizeTime("psdk", local));
        QCOMPARE(receiveStreamRequest(box).value("target").toString(), QString("psdk"));
        QVERIFY(!timeService.hasPendingDatagrams());
        sendStream(box, controller, ack("time_sync"));
        QTRY_COMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("success"));
    }

    void timeSyncServiceRequiresIdentityAndReplyRoute()
    {
        QUdpSocket box, timeService, stranger;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(stranger.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        QVERIFY(controller.synchronizeTime("osdk"));
        QCOMPARE(receiveStreamRequest(timeService).value("target").toString(), QString("osdk"));
        auto reply = ack("time_sync");
        reply["source"] = "osdk";
        const auto frame = rawFrame(reply);
        QVERIFY(frame.size() <= 128);
        sendFragment(timeService, controller, frame, 7, 2, 192);
        sendFragment(timeService, controller, frame, 7, 1, 191);
        sendTimeServiceReply(stranger, controller, reply);
        sendTimeServiceReply(box, controller, reply);
        sendTimeServiceReply(timeService, controller, reply, 8);
        auto badCrc = fragmentBytes(frame, 7, 1, 192);
        badCrc[badCrc.size() - 1] = char(badCrc.back() ^ 1);
        QCOMPARE(timeService.writeDatagram(badCrc, QHostAddress::LocalHost, controller.boundPort()), qint64(badCrc.size()));

        auto wrongRoute = reply;
        wrongRoute["target"] = "psdk";
        sendTimeServiceReply(timeService, controller, wrongRoute);
        wrongRoute = reply;
        wrongRoute["type"] = "req";
        sendTimeServiceReply(timeService, controller, wrongRoute);
        wrongRoute = reply;
        wrongRoute["source"] = "psdk";
        sendTimeServiceReply(timeService, controller, wrongRoute);
        wrongRoute["cmd"] = "heartbeat";
        wrongRoute["type"] = "req";
        sendTimeServiceReply(timeService, controller, wrongRoute);
        wrongRoute = reply;
        wrongRoute["cmd"] = "get_version";
        sendTimeServiceReply(timeService, controller, wrongRoute);
        const auto heartbeat = ordinaryHeartbeatBytes();
        QCOMPARE(timeService.writeDatagram(heartbeat, QHostAddress::LocalHost, controller.boundPort()), qint64(heartbeat.size()));
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        QCOMPARE(controller.timeSyncStates().value("psdk").toMap().value("status").toString(), QString("idle"));
        QVERIFY(!controller.responding());
        QVERIFY(!box.hasPendingDatagrams());

        sendTimeServiceReply(timeService, controller, reply);
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(!controller.responding());
        reply["code"] = 1;
        sendTimeServiceReply(timeService, controller, reply);
        QTest::qWait(20);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
    }

    void timeSyncResponseFragmentsAreIsolatedAcrossPorts()
    {
        QUdpSocket box, timeService;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        waitForOfflineTimeRoute(controller);
        auto reply = ack("time_sync");
        reply["source"] = "osdk";
        const auto frame = rawFrame(reply);
        QVERIFY(controller.synchronizeTime("osdk"));
        QCOMPARE(receiveStreamRequest(timeService).value("target").toString(), QString("osdk"));

        // Both endpoints use identical MAVLink and payload identities.
        sendTimeServiceFragment(timeService, controller, frame.left(20));
        sendTimeServiceFragment(box, controller, frame.mid(20));
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        sendTimeServiceFragment(timeService, controller, frame.mid(20));
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));

        QVERIFY(controller.synchronizeTime("osdk"));
        QCOMPARE(receiveStreamRequest(timeService).value("target").toString(), QString("osdk"));
        sendTimeServiceFragment(box, controller, frame.left(20));
        sendTimeServiceFragment(timeService, controller, frame.mid(20));
        QTest::qWait(30);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("pending"));
        sendTimeServiceReply(timeService, controller, reply);
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(!controller.responding());
    }

    void timeSyncUsesServiceAfterPayloadLivenessExpires()
    {
        QUdpSocket box, timeService;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(timeService.bind(QHostAddress(QHostAddress::LocalHost), quint16(14603), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        auto heartbeat = ack("heartbeat");
        heartbeat["type"] = "req";
        sendStream(box, controller, heartbeat);
        QTRY_VERIFY(controller.responding());
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("routePort").toUInt(), uint(box.localPort()));
        QTest::qWait(9000);
        QVERIFY(controller.responding());
        QTRY_VERIFY_WITH_TIMEOUT(!controller.responding(), 2000);
        QCOMPARE(controller.timeSyncStates().value("osdk").toMap().value("routePort").toUInt(), uint(14603));
        QVERIFY(controller.timeSyncStates().value("osdk").toMap().value("routeReady").toBool());
        QVERIFY(controller.synchronizeTime("osdk"));
        QCOMPARE(receiveStreamRequest(timeService).value("target").toString(), QString("osdk"));
        QVERIFY(!box.hasPendingDatagrams());
        auto reply = ack("time_sync");
        reply["source"] = "osdk";
        sendTimeServiceReply(timeService, controller, reply);
        QTRY_COMPARE(controller.timeSyncStates().value("osdk").toMap().value("status").toString(), QString("success"));
        QVERIFY(!controller.responding());
    }

    void rawSampleCapKeepsExactMatchCountersAndNativeRepresentation()
    {
        mavlink_message_t heartbeat{}, tail{}, unrelated{};
        QVERIFY(decodeMavlinkWire(untrimmedRelayWire(fragmentBytes(vendorRelayData(true), 0, 42, 77, 0, -1, 0xa1)), &heartbeat));
        QVERIFY(decodeMavlinkWire(fragmentBytes(vendorRelayData(false), 0, 42, 77, 0, -1, 0xc1), &tail));
        auto altered = vendorRelayData(true); altered[20] = char(altered.at(20) ^ 1);
        QVERIFY(decodeMavlinkWire(fragmentBytes(altered, 0, 42, 77, 0, -1, 0xa1), &unrelated));
        RoukeRawMavlinkTrace trace;
        const auto first = trace.observe(heartbeat, 0, false);
        QVERIFY(first.log);
        QCOMPARE(first.match, QString("a1-heartbeat"));
        const auto native = trace.sampleLines(first, heartbeat, "native", 1, " channel=0 linkType=1");
        QVERIFY(native.join('\n').contains("representation=decoded"));
        QVERIFY(native.filter("ROUKE_WIRE_FRAME").isEmpty());
        QCOMPARE(loggedHex(native, "ROUKE_WIRE_PAYLOAD"), QByteArray(_MAV_PAYLOAD(&heartbeat), heartbeat.len));
        QCOMPARE(loggedHex(native, "ROUKE_WIRE_DATA"), vendorRelayData(true));
        QVERIFY(!trace.observe(heartbeat, 10).log); // Same bucket suppressed, still counted.
        QVERIFY(trace.observe(tail, 10).log);      // Other reserve bucket remains visible.
        trace.reset();
        for (quint64 i = 0; i < RoukeRawMavlinkTrace::SampleLimit + 40; ++i) {
            const auto sample = trace.observe(i % 2 ? tail : heartbeat, qint64(i * 1000), i % 2 == 0);
            QCOMPARE(sample.log, i < RoukeRawMavlinkTrace::SampleLimit);
            QCOMPARE(sample.match, i % 2 ? QString("c1-ack-tail") : QString("a1-heartbeat"));
        }
        QCOMPARE(trace.counters().valid53022, quint64(280));
        QCOMPARE(trace.counters().a1Heartbeat, quint64(140));
        QCOMPARE(trace.counters().c1AckTail, quint64(140));
        QCOMPARE(trace.counters().peerRejected, quint64(140));
        QCOMPARE(trace.counters().emitted, quint64(240));
        QCOMPARE(trace.counters().suppressed, quint64(40));
        const auto changed = trace.observe(unrelated, 300000);
        QVERIFY(!changed.log);
        QCOMPARE(changed.match, QString("none"));
        QCOMPARE(trace.counters().reserveA1, quint64(141));
        QCOMPARE(trace.counters().a1Heartbeat, quint64(140));
        QVERIFY(trace.summary("payload", 3).contains("valid53022=281"));
        QVERIFY(trace.summary("payload", 3).contains("emitted=240 suppressed=41 cap=240"));
        trace.reset();
        QCOMPARE(trace.counters().valid53022, quint64(0));
        QVERIFY(trace.observe(heartbeat, 0).log);
    }

    void vendorReserveSamplesKeepHeartbeatAndAckSemantics_data()
    {
        QTest::addColumn<bool>("heartbeat");
        QTest::newRow("a1-heartbeat") << true;
        QTest::newRow("c1-ack-tail") << false;
    }

    void vendorReserveSamplesKeepHeartbeatAndAckSemantics()
    {
        QFETCH(bool, heartbeat);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadRawTraceFilter trace;
        PayloadLogCapture logs;
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 0);
        QVERIFY(controller.requestCameraParameter("iso"));
        QTRY_VERIFY(box.hasPendingDatagrams());
        while (box.hasPendingDatagrams()) box.receiveDatagram();
        logs.messages.clear();
        const QByteArray data = vendorRelayData(heartbeat);
        QCOMPARE(data.size(), heartbeat ? 118 : 48);
        const QByteArray wire = fragmentBytes(data, 0, 42, 77, 0, -1, heartbeat ? 0xa1 : 0xc1);
        mavlink_message_t decoded{};
        QVERIFY(decodeMavlinkWire(wire, &decoded));
        QCOMPARE(decoded.msgid, uint32_t(53022));
        QCOMPARE(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_CRC, 37);
        QCOMPARE(box.writeDatagram(wire, QHostAddress::LocalHost, controller.boundPort()), qint64(wire.size()));
        QTRY_COMPARE(logs.messages.filter("ROUKE_WIRE_RX").size(), 1);
        QString output = logs.messages.join('\n');
        QVERIFY(output.contains(heartbeat ? "sampleMatch=a1-heartbeat" : "sampleMatch=c1-ack-tail"));
        QVERIFY(output.contains(heartbeat ? "reserve=a1" : "reserve=c1"));
        QVERIFY(output.contains(QString("dataLen=%1").arg(data.size())));
        QVERIFY(output.contains("decision=outer-pass"));
        QCOMPARE(loggedHex(logs.messages, "ROUKE_WIRE_DATA"), data);
        QCOMPARE(loggedHex(logs.messages, "ROUKE_WIRE_FRAME"), wire);
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.join('\n').contains("relay=1 invalidRelay=0"), 1500);
        QVERIFY(controller.pending());
        QCOMPARE(controller.responding(), heartbeat);
        QCOMPARE(finished.count(), 0);
        QVERIFY(controller.cameraParameters().isEmpty());
        QCOMPARE(controller.photoCount(), 0);
        for (const auto &line : logs.messages.filter("ROUKE_WIRE_")) QVERIFY2(line.toUtf8().size() < 600, qPrintable(line));
    }

    void differentNonzeroReserveFragmentsReassembleExactVendorAckTail()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadRawTraceFilter trace;
        PayloadLogCapture logs;
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 0);
        QVERIFY(controller.requestCameraParameter("iso"));
        QTRY_VERIFY(box.hasPendingDatagrams());
        while (box.hasPendingDatagrams()) box.receiveDatagram();

        auto response = ack("lr1_iso");
        response["data"] = QJsonObject{{"value", 12}};
        const QByteArray frame = rawFrame(response);
        const QByteArray tail = vendorRelayData(false);
        QCOMPARE(frame.right(tail.size()), tail); // Exactly the merchant's 48 DATA bytes.
        const QByteArray prefix = frame.left(frame.size() - tail.size());
        QVERIFY(!prefix.isEmpty() && prefix.size() <= 128);
        const auto firstWire = fragmentBytes(prefix, 0, 42, 77, 0, -1, 0xa1);
        const auto lastWire = fragmentBytes(tail, 0, 42, 77, 1, -1, 0xc1);
        QCOMPARE(box.writeDatagram(firstWire, QHostAddress::LocalHost, controller.boundPort()), qint64(firstWire.size()));
        QTRY_COMPARE(logs.messages.filter("ROUKE_WIRE_RX").size(), 1);
        QVERIFY(controller.pending());
        QVERIFY(!controller.responding());
        QVERIFY(controller.cameraParameters().isEmpty());
        QCOMPARE(finished.count(), 0);

        QCOMPARE(box.writeDatagram(lastWire, QHostAddress::LocalHost, controller.boundPort()), qint64(lastWire.size()));
        QTRY_COMPARE(finished.count(), 1);
        QVERIFY(!controller.pending());
        QVERIFY(controller.responding());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 12);
        QVERIFY(logs.messages.join('\n').contains("sampleMatch=c1-ack-tail"));
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.join('\n').contains("relay=2 invalidRelay=0"), 1500);
        QCOMPARE(controller.photoCount(), 0);
    }

    void invalidRelayLengthsStillRejected_data()
    {
        QTest::addColumn<int>("dataLength");
        QTest::newRow("zero") << 0;
        QTest::newRow("over-capacity") << 129;
    }

    void invalidRelayLengthsStillRejected()
    {
        QFETCH(int, dataLength);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadRawTraceFilter trace;
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 0);
        QVERIFY(controller.requestCameraParameter("iso"));
        QTRY_VERIFY(box.hasPendingDatagrams());
        while (box.hasPendingDatagrams()) box.receiveDatagram();
        const auto wire = fragmentBytes(vendorRelayData(true), 0, 42, 77, 0, dataLength, 0xa1);
        QCOMPARE(box.writeDatagram(wire, QHostAddress::LocalHost, controller.boundPort()), qint64(wire.size()));
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.join('\n').contains("relay=1 invalidRelay=1"), 1500);
        QVERIFY(logs.messages.join('\n').contains("decision=data-length"));
        QVERIFY(controller.pending());
        QVERIFY(!controller.responding());
        QVERIFY(controller.cameraParameters().isEmpty());
    }

    void rawIngressObservesForeignPeerBeforeAddressAndPortFilter_data()
    {
        QTest::addColumn<QString>("sourceAddress");
        QTest::addColumn<QString>("rejectionCounter");
        QTest::newRow("wrong-port") << QString("127.0.0.1") << QString("rejectPort=1");
        QTest::newRow("wrong-address") << QString("127.0.0.2") << QString("rejectAddress=1");
    }

    void rawIngressObservesForeignPeerBeforeAddressAndPortFilter()
    {
        QFETCH(QString, sourceAddress);
        QFETCH(QString, rejectionCounter);
        QUdpSocket box, foreign;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(foreign.bind(QHostAddress(sourceAddress), quint16(0)));
        PayloadRawTraceFilter trace;
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 0);
        logs.messages.clear();
        const auto wire = fragmentBytes(vendorRelayData(true), 0, 42, 77, 0, -1, 0xa1);
        QCOMPARE(foreign.writeDatagram(wire, QHostAddress::LocalHost, controller.boundPort()), qint64(wire.size()));
        QTRY_COMPARE(logs.messages.filter("ROUKE_WIRE_RX").size(), 1);
        const QString output = logs.messages.join('\n');
        QVERIFY(output.contains("sampleMatch=a1-heartbeat"));
        QVERIFY(output.contains(QString("%1:%2").arg(sourceAddress).arg(foreign.localPort())));
        QCOMPARE(loggedHex(logs.messages, "ROUKE_WIRE_FRAME"), wire);
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.join('\n').contains(rejectionCounter), 1500);
        QVERIFY(logs.messages.join('\n').contains("relay=0 invalidRelay=0"));
        QVERIFY(logs.messages.join('\n').contains("peerRejected=1"));
        QVERIFY(!controller.responding());
        QVERIFY(controller.cameraParameters().isEmpty());
    }

    void rawIngressPreservesWireTailZeros()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadRawTraceFilter trace;
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 0);
        logs.messages.clear();
        const auto wire = untrimmedRelayWire(fragmentBytes(vendorRelayData(true), 0, 42, 77, 0, -1, 0xa1));
        QCOMPARE(wire.size(), 144);
        mavlink_message_t decoded{};
        QVERIFY(decodeMavlinkWire(wire, &decoded));
        QCOMPARE(decoded.len, uint8_t(132));
        QCOMPARE(box.writeDatagram(wire, QHostAddress::LocalHost, controller.boundPort()), qint64(wire.size()));
        QTRY_COMPARE(logs.messages.filter("ROUKE_WIRE_RX").size(), 1);
        QCOMPARE(loggedHex(logs.messages, "ROUKE_WIRE_FRAME"), wire);
        QVERIFY(logs.messages.join('\n').contains("representation=udp-bytes"));
        QCOMPARE(loggedHex(logs.messages, "ROUKE_WIRE_DATA"), vendorRelayData(true));
        QTRY_VERIFY(controller.responding());
    }

    void initializationStagesCoalesceAndConfirmedValuesAreSkipped()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        controller.initializeCameraParameters();
        controller.notifyVideoFrameReceived();
        controller.initializeCameraParameters();
        controller.notifyVideoFrameReceived();
        controller.refreshCameraParameters();
        controller.cancelCameraParameterRefresh(); // Cannot cancel initialization.
        completeParameterInitialization(box, controller);
        controller.initializeCameraParameters();
        controller.notifyVideoFrameReceived();
        sendStream(box, controller, sdCardAck());
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 2);
    }

    void initializationFailureWaitsForRemainingOneShotStages()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.initializeCameraParameters();
        // A disconnected startup exhausts exactly four attempts. No timer
        // periodically retries the parameter batch after those deadlines.
        const QStringList commands{"lr1_iso", "lr1_white_balance", "lr1_focus_value_get", "lr1_image_size"};
        for (int i = 0; i < 4; ++i) {
            QTRY_VERIFY(box.hasPendingDatagrams());
            QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), commands.at(i));
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), i + 1, 4200);
        }
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        controller.initializeCameraParameters();
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        // The first valid communication report grants one later batch only.
        sendStream(box, controller, sdCardAck());
        for (int i = 0; i < 4; ++i) {
            QTRY_VERIFY(box.hasPendingDatagrams());
            const auto request = receiveStreamRequest(box);
            QCOMPARE(request.value("cmd").toString(), commands.at(i));
            send(box, controller, ack(commands.at(i), 1));
            QTRY_COMPARE(finished.count(), i + 5);
        }
        sendStream(box, controller, sdCardAck());
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        controller.notifyVideoFrameReceived();
        completeParameterInitialization(box, controller);
        controller.notifyVideoFrameReceived();
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void videoStageFillsOnlyUnknownParametersAndManualRefreshIsForced()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.initializeCameraParameters();
        for (int i = 0; i < 4; ++i) {
            QTRY_VERIFY(box.hasPendingDatagrams());
            const auto request = receiveStreamRequest(box);
            sendStream(box, controller, i == 0 ? parameterReport(request, 2) : ack(request.value("cmd").toString(), 1));
            QTRY_COMPARE(finished.count(), i + 1);
        }
        controller.notifyVideoFrameReceived();
        for (int i = 0; i < 3; ++i) {
            QTRY_VERIFY(box.hasPendingDatagrams());
            const auto request = receiveStreamRequest(box);
            QVERIFY(request.value("cmd").toString() != "lr1_iso");
            sendStream(box, controller, parameterReport(request, 1));
            QTRY_COMPARE(finished.count(), i + 5);
        }
        controller.refreshCameraParameters();
        QTRY_VERIFY(box.hasPendingDatagrams());
        const auto request = receiveStreamRequest(box);
        QCOMPARE(request.value("cmd").toString(), QString("lr1_iso"));
        controller.cancelCameraParameterRefresh();
        sendStream(box, controller, parameterReport(request, 4));
        QTRY_VERIFY(!controller.pending());
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 4);
    }

    void endpointSessionRetiresQueuedInitializationAndLateResponses()
    {
        QUdpSocket first, second;
        QVERIFY(first.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(second.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", first.localPort(), 0, 7);
        controller.initializeCameraParameters();
        QTRY_VERIFY(first.hasPendingDatagrams());
        const auto stale = receiveStreamRequest(first);
        controller.setConfiguration(true, "127.0.0.1", second.localPort(), 0, 7);
        controller.initializeCameraParameters();
        sendStream(first, controller, parameterReport(stale, 12));
        completeParameterInitialization(second, controller);
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 2);
        QVERIFY(!first.hasPendingDatagrams());
        controller.setConfiguration(false, "127.0.0.1", second.localPort(), 0, 7);
        QVERIFY(controller.cameraParameters().isEmpty());
        QVERIFY(controller.cameraParameterVerification().isEmpty());
        controller.setConfiguration(true, "127.0.0.1", second.localPort(), 0, 7);
        completeParameterInitialization(second, controller);
    }

    void readableWriteRequiresOneForcedVerification_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<int>("target");
        QTest::addColumn<int>("actual");
        QTest::addColumn<QString>("outcome");
        QTest::newRow("iso-equal-number-is-only-report") << QString("iso") << 8 << 8 << QString("reported");
        QTest::newRow("iso-physical-value") << QString("iso") << 8 << 1600 << QString("reported");
        QTest::newRow("wb-match") << QString("whiteBalance") << 4 << 4 << QString("verified");
        QTest::newRow("focus-match") << QString("focusValue") << 200 << 200 << QString("verified");
        QTest::newRow("size-match") << QString("imageSize") << 2 << 2 << QString("verified");
        QTest::newRow("different-report") << QString("whiteBalance") << 8 << 5 << QString("mismatch");
        QTest::newRow("invalid-report") << QString("whiteBalance") << 8 << 80 << QString("unverified");
        QTest::newRow("missing-report") << QString("iso") << 8 << -1 << QString("unverified");
    }

    void readableWriteRequiresOneForcedVerification()
    {
        QFETCH(QString, key);
        QFETCH(int, target);
        QFETCH(int, actual);
        QFETCH(QString, outcome);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        const QVariant old = controller.cameraParameters().value(key);
        QVERIFY(controller.setCameraParameter(key, target));
        QCOMPARE(controller.cameraParameterVerification().value(key).toString(), QString("applying"));
        const auto write = receiveStreamRequest(box);
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        send(box, controller, ack(write.value("cmd").toString()));
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(controller.cameraParameters().value(key), old);
        QCOMPARE(controller.cameraParameterVerification().value(key).toString(), QString("verifying"));
        controller.cancelCameraParameterRefresh(); // Cannot cancel verification.
        QTRY_VERIFY(box.hasPendingDatagrams());
        const auto read = receiveStreamRequest(box);
        if (key == "focusValue") QCOMPARE(read.value("cmd").toString(), QString("lr1_focus_value_get"));
        else QCOMPARE(read.value("data").toObject().value(key == "imageSize" ? "operate" : "action").toInt(-1), 0);
        sendStream(box, controller, actual < 0 ? ack(read.value("cmd").toString()) : parameterReport(read, actual));
        QTRY_COMPARE(finished.count(), 2);
        QCOMPARE(controller.cameraParameterVerification().value(key).toString(), outcome);
        QCOMPARE(controller.cameraParameters().value(key), outcome == "unverified" ? old : QVariant(actual));
        QCOMPARE(finished.last().at(1).toBool(), outcome == "verified" || outcome == "reported");
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void verificationTimeoutRetainsCacheAndManualReadCanFinishVerification()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        QVERIFY(controller.setCameraParameter("iso", 8));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_iso"));
        QTRY_VERIFY(box.hasPendingDatagrams());
        const auto read = receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4200);
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 2);
        QCOMPARE(controller.cameraParameterVerification().value("iso").toString(), QString("unverified"));
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        sendStream(box, controller, parameterReport(read, 1600));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 1600);
        QCOMPARE(controller.cameraParameterVerification().value("iso").toString(), QString("reported"));
    }

    void writeTimeoutNeverRetriesOrReadsBackAndKeepsWriteUncertainty()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        QVERIFY(controller.setCameraParameter("iso", 8));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4200);
        QVERIFY(!controller.cameraParameters().contains("iso"));
        QCOMPARE(controller.cameraParameterVerification().value("iso").toString(), QString("unverified"));
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.requestCameraParameter("iso"));
        const auto read = receiveStreamRequest(box);
        sendStream(box, controller, parameterReport(read, 1600));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameterVerification().value("iso").toString(), QString("reported"));
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 1600);
        QVERIFY(controller.setCameraParameter("iso", 9));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_iso"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.cameraParameters().contains("iso"));
        QCOMPARE(controller.cameraParameterVerification().value("iso").toString(), QString("unverified"));
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void rejectedWriteRetainsTargetForManualVerification()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        QVERIFY(controller.setCameraParameter("whiteBalance", 8));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_white_balance", 1));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("whiteBalance").toInt(), 3);
        QCOMPARE(controller.cameraParameterVerification().value("whiteBalance").toString(), QString("unverified"));
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.requestCameraParameter("whiteBalance"));
        const auto read = receiveStreamRequest(box);
        sendStream(box, controller, parameterReport(read, 2));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameterVerification().value("whiteBalance").toString(), QString("mismatch"));
    }

    void manualRefreshRechecksTheLastSubmittedTarget()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        QVERIFY(controller.setCameraParameter("whiteBalance", 8));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_white_balance"));
        QTRY_VERIFY(box.hasPendingDatagrams());
        const auto read = receiveStreamRequest(box);
        sendStream(box, controller, parameterReport(read, 8));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameterVerification().value("whiteBalance").toString(), QString("verified"));
        QVERIFY(controller.requestCameraParameter("whiteBalance"));
        receiveStreamRequest(box);
        sendStream(box, controller, parameterReport(read, 5));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("whiteBalance").toInt(), 5);
        QCOMPARE(controller.cameraParameterVerification().value("whiteBalance").toString(), QString("mismatch"));
        QVERIFY(controller.requestCameraParameter("whiteBalance"));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_white_balance", 1));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("whiteBalance").toInt(), 5);
        QCOMPARE(controller.cameraParameterVerification().value("whiteBalance").toString(), QString("unverified"));
        QVERIFY(controller.requestCameraParameter("whiteBalance"));
        receiveStreamRequest(box);
        sendStream(box, controller, parameterReport(read, 8));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameterVerification().value("whiteBalance").toString(), QString("verified"));
    }

    void recordingStopPrecedesQueuedVerificationAndReentrantEndpointReset()
    {
        QUdpSocket box, replacement;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(replacement.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        QVERIFY(controller.setCameraParameter("iso", 8));
        receiveStreamRequest(box);
        QVERIFY(controller.setRecording(false));
        send(box, controller, ack("lr1_iso"));
        QTRY_VERIFY(box.hasPendingDatagrams());
        const auto stop = receiveStreamRequest(box);
        QCOMPARE(stop.value("cmd").toString(), QString("lr1_record"));
        QCOMPARE(stop.value("data").toObject().value("action").toInt(), 1);
        QCOMPARE(controller.cameraParameterVerification().value("iso").toString(), QString("verifying"));
        bool reset = false;
        connect(&controller, &RoukePayloadController::commandFinished, &controller,
                [&](const QString &command, bool success) {
                    if (!reset && command == "lr1_record" && success) {
                        reset = true;
                        controller.setConfiguration(true, "127.0.0.1", replacement.localPort(), 0, 7);
                        controller.initializeCameraParameters();
                    }
                });
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(reset);
        QVERIFY(controller.cameraParameters().isEmpty());
        QVERIFY(controller.cameraParameterVerification().isEmpty());
        completeParameterInitialization(replacement, controller);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void onlyDocumentedReadbacksFollowSuccessfulActions()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        QVERIFY(controller.setCameraParameter("triggerPhoto", 0));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_trigger_photo"));
        QTRY_VERIFY(!controller.pending());
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        for (const QString &command : {QString("lr1_focus_mode"), QString("lr1_focus")}) {
            QVERIFY(command == "lr1_focus" ? controller.autoFocus() : controller.setCameraParameter("focusMode", 0));
            receiveStreamRequest(box);
            send(box, controller, ack(command));
            QTRY_VERIFY(box.hasPendingDatagrams());
            const auto read = receiveStreamRequest(box);
            QCOMPARE(read.value("cmd").toString(), QString("lr1_focus_value_get"));
            QVERIFY(!controller.cameraParameters().contains("focusValue"));
            QCOMPARE(controller.cameraParameterVerification().value("focusValue").toString(), QString("verifying"));
            sendStream(box, controller, parameterReport(read, 123));
            QTRY_VERIFY(!controller.pending());
            QCOMPARE(controller.cameraParameters().value("focusValue").toInt(), 123);
        }
    }

    void nativeTraceSamplesChannelsIndependentlyAndResetsDestroyedLinks()
    {
        RoukeNativeMavlinkTrace trace;
        QObject second;
        auto *first = new QObject;
        QVERIFY(!trace.observe(nullptr, 0, 0).log);
        QVERIFY(!trace.observe(first, -1, 0).log);
        QVERIFY(!trace.observe(first, RoukeNativeMavlinkTrace::ChannelCount, 0).log);
        auto sample = trace.observe(first, 0, 0);
        QVERIFY(sample.log);
        QCOMPARE(sample.count, quint64(1));
        for (int i = 1; i < 20; ++i) QVERIFY(!trace.observe(first, 0, i * 50).log);
        sample = trace.observe(&second, 1, 999);
        QVERIFY(sample.log); // Another channel is never hidden by channel 0.
        QCOMPARE(sample.count, quint64(1));
        sample = trace.observe(first, 0, 1000);
        QVERIFY(sample.log);
        QCOMPARE(sample.count, quint64(21));
        delete first;
        first = new QObject;
        sample = trace.observe(first, 0, 1001);
        QVERIFY(sample.log);
        QCOMPARE(sample.count, quint64(1));
        sample = trace.observe(&second, 0, 1002);
        QVERIFY(sample.log); // Reassigning a live channel also resets it.
        QCOMPARE(sample.count, quint64(1));
        trace.reset();
        QVERIFY(trace.observe(&second, 0, 0).log);
        delete first;
    }

    void unrelatedMavlinkHeadersAreBoundedAndNeverConfirmPayloadState()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        logs.messages.clear();
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        const auto sendHeartbeat = [&](int system) {
            mavlink_message_t message{};
            mavlink_status_t status{};
            mavlink_heartbeat_t heartbeat{};
            if (system == 2) status.flags = MAVLINK_STATUS_FLAG_OUT_MAVLINK1;
            mavlink_msg_heartbeat_encode_status(static_cast<uint8_t>(system), 1, &status, &message, &heartbeat);
            uint8_t bytes[MAVLINK_MAX_PACKET_LEN]{};
            const auto count = mavlink_msg_to_send_buffer(bytes, &message);
            QCOMPARE(box.writeDatagram(reinterpret_cast<const char *>(bytes), count,
                                      QHostAddress::LocalHost, controller.boundPort()), qint64(count));
        };
        // Seventeen different header tuples exceed the sixteen-entry budget;
        // an already tracked tuple must still accumulate after the limit.
        for (int system = 1; system <= 17; ++system) sendHeartbeat(system);
        sendHeartbeat(1);
        sendHeartbeat(1);
        QTest::qWait(30);
        QVERIFY(!controller.responding());
        QVERIFY(controller.pending());
        QVERIFY(controller.cameraParameters().isEmpty());
        // The first valid packet reports transport readiness once; subsequent
        // telemetry must not generate a log for every message.
        QCOMPARE(logs.messages.size(), 1);
        QVERIFY(logs.messages.first().contains("ROUKE_TIME_SYNC onboard-transport-ready"));
        logs.messages.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QCOMPARE(logs.messages.size(), 19); // Three stages and sixteen bounded header records.
        const QString summary = logs.messages.join('\n');
        QVERIFY(summary.contains("peer=19"));
        QVERIFY(summary.contains("other=19 relay=0"));
        QVERIFY(summary.contains("badCrc=0"));
        QVERIFY(summary.contains("id=0 magic=253 sys=1 comp=1 count=3"));
        QVERIFY(summary.contains("id=0 magic=254 sys=2 comp=1 count=1"));
        QVERIFY(!summary.contains("sys=17 "));
        QVERIFY(summary.contains("otherOverflow=1"));
        QVERIFY(summary.contains("valid=0"));
        for (const QString &line : logs.messages) {
            QVERIFY(line.toUtf8().size() < 600); // Leave room for Android's timestamp/category context.
            QVERIFY(line.contains("session=1 report=1"));
        }
        QVERIFY(!controller.responding());
        // Header accounting never loosens the relay filter or blocks a later
        // genuine 53022 value report from the same peer.
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        auto response = ack("lr1_iso");
        response["data"] = QJsonObject{{"value", 5}};
        sendStream(box, controller, response);
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.responding());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 5);
    }

    void explicitTraceReportsSafeValuesAndThrottlesSpeed()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        logs.messages.clear();
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        auto response = ack("lr1_iso");
        response["data"] = QJsonObject{{"value", 12}, {"private_note", "do-not-log-this-data"}};
        response["msg"] = "do-not-log-this-message";
        sendStream(box, controller, response);
        QTRY_VERIFY(!controller.pending());
        QVERIFY(logs.messages.isEmpty()); // The new trace category defaults off.

        PayloadTraceFilter trace;
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        const QByteArray frame = rawFrame(response);
        for (int offset = 0; offset < frame.size(); offset += 128) {
            sendFragment(box, controller, frame.mid(offset, 128), 7, 42, 77, 51 + offset / 128);
        }
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 12);
        QString output = logs.messages.join('\n');
        QVERIFY(output.contains("ROUKE_TX cmd \"lr1_iso\" operation read"));
        QVERIFY(output.contains("action=0"));
        QVERIFY(output.contains("ROUKE_TX_FRAGMENT"));
        QVERIFY(output.contains("ROUKE_RX cmd \"lr1_iso\" ack true accepted true"));
        QVERIFY(output.contains("value=12"));
        QVERIFY(output.contains("seq=51,data_len=128"));
        QVERIFY(output.contains("seq=52,data_len="));
        QVERIFY(output.contains("ROUKE_RX_RESULT cmd \"lr1_iso\" success true"));
        QVERIFY(!output.contains("do-not-log"));
        QVERIFY(!output.contains("private_note"));
        QVERIFY(!output.contains("{\""));

        logs.messages.clear();
        QVERIFY(controller.setCameraParameter("iso", 8));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_iso"));
        QTRY_VERIFY(!controller.pending());
        output = logs.messages.join('\n');
        QVERIFY(output.contains("operation write"));
        QVERIFY(output.contains("value=8"));
        QVERIFY(output.contains("action=1"));
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 8);

        logs.messages.clear();
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        sendStream(box, controller, sdCardAck());
        QTRY_VERIFY(!controller.sdCardQueryPending());
        output = logs.messages.join('\n');
        QVERIFY(output.contains("lane storage serial 2"));
        QVERIFY(output.contains("lane storage frameSerial 2 currentSerial 2 pendingMatch true"));
        QVERIFY(output.contains("accepted true code 0"));
        logs.messages.clear();
        QVERIFY(controller.centerGimbal());
        receiveStreamRequest(box);
        send(box, controller, ack("gimbal_center"));
        QTRY_VERIFY(!controller.gimbalCenterPending());
        output = logs.messages.join('\n');
        QVERIFY(output.contains("lane center serial 2"));
        QVERIFY(output.contains("lane center frameSerial 2 currentSerial 2 pendingMatch true"));

        logs.messages.clear();
        for (int i = 1; i <= 20; ++i) {
            QVERIFY(controller.sendGimbalSpeed(35 * (i % 15 + 1), -35 * (i % 15 + 1)));
            receiveStreamRequest(box);
            send(box, controller, ack("gimbal_speed_ctrl"));
        }
        QTest::qWait(30);
        QCOMPARE(logs.messages.filter("ROUKE_TX cmd").size(), 1);
        QCOMPARE(logs.messages.filter("ROUKE_TX_FRAGMENT").size(), 2);
        QCOMPARE(logs.messages.filter("ROUKE_RX cmd").size(), 1);
        QVERIFY(controller.sendGimbalSpeed(0, 0));
        receiveStreamRequest(box);
        QCOMPARE(logs.messages.filter("ROUKE_TX cmd").size(), 2); // Stop is immediate, not sampled away.
    }

    void diagnosticsSummarizeRejectedPacketsWithoutLoggingPayloads()
    {
        QUdpSocket box, foreign;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(foreign.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(logs.messages.join('\n').contains(QString("boundLocalPort %1").arg(controller.boundPort())));
        QVERIFY(logs.messages.join('\n').contains("ROUKE_DIAGNOSTICS schema=5 msgid=53022 len=132 crc=37 scope=build-contract"));
        QVERIFY(logs.messages.join('\n').contains("raw53022=1 reservePolicy=ignored"));
        QVERIFY(logs.messages.join('\n').contains(QString("remotePort %1").arg(box.localPort())));
        QVERIFY(logs.messages.join('\n').contains("payloadAddress 7"));
        logs.messages.clear();
        QVERIFY(controller.takePhoto());
        receiveStreamRequest(box);
        send(foreign, controller, ack("lr1_take_photo"));
        QVERIFY(box.writeDatagram("invalid-mavlink", QHostAddress::LocalHost, controller.boundPort()) > 0);
        auto corrupt = messageBytes(ack("lr1_take_photo"));
        corrupt[corrupt.size() - 1] = static_cast<char>(corrupt.at(corrupt.size() - 1) ^ 1);
        QCOMPARE(box.writeDatagram(corrupt, QHostAddress::LocalHost, controller.boundPort()), qint64(corrupt.size()));
        send(box, controller, ack("lr1_take_photo"), 7, 129);
        auto malformed = ack("lr1_take_photo");
        malformed["code"] = 3; // Valid MAVLink, rejected inner envelope.
        malformed["msg"] = "private-payload-note";
        sendStream(box, controller, malformed);
        auto wrongRoute = ack("lr1_take_photo");
        wrongRoute["target"] = "osdk";
        send(box, controller, wrongRoute);
        send(box, controller, ack("lr1_take_photo"), 8);
        // Ordinary speed traffic produces no per-packet or per-command logs.
        for (int i = 0; i < 20; ++i) {
            QVERIFY(controller.sendGimbalSpeed(35 * (i % 15 + 1), -35 * (i % 15 + 1)));
            receiveStreamRequest(box);
            send(box, controller, ack("gimbal_speed_ctrl"));
        }
        QTRY_VERIFY(controller.responding());
        QVERIFY(logs.messages.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QCOMPARE(logs.messages.size(), 3);
        const QString summary = logs.messages.join('\n');
        QVERIFY(summary.contains("reason=timeout cmd=lr1_take_photo"));
        QVERIFY(summary.contains("rejectPort=1"));
        QVERIFY(summary.contains("badCrc=1"));
        QVERIFY(summary.contains("incomplete=2"));
        QVERIFY(summary.contains("invalidRelay=1"));
        QVERIFY(!summary.contains("resync=0"));
        QVERIFY(summary.contains("rejectRoute=1"));
        QVERIFY(summary.contains("rejectPayload=1"));
        QVERIFY(summary.contains("matched=20"));
        QVERIFY(!summary.contains("private-payload-note"));
        QVERIFY(!summary.contains("{\""));
        QCOMPARE(controller.photoCount(), 0);
    }

    void mixedDatagramAndRejectedInnerFramesStillCountOuterRelay()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadTraceFilter trace;
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        logs.messages.clear();
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        mavlink_message_t heartbeatMessage{};
        mavlink_status_t heartbeatStatus{};
        mavlink_heartbeat_t heartbeat{};
        mavlink_msg_heartbeat_encode_status(1, 1, &heartbeatStatus, &heartbeatMessage, &heartbeat);
        uint8_t wire[MAVLINK_MAX_PACKET_LEN]{};
        const auto count = mavlink_msg_to_send_buffer(wire, &heartbeatMessage);
        QByteArray datagram(reinterpret_cast<const char *>(wire), count);
        auto response = ack("lr1_iso");
        response["data"] = QJsonObject{{"value", 12}};
        datagram += messageBytes(response);
        QCOMPARE(box.writeDatagram(datagram, QHostAddress::LocalHost, controller.boundPort()), qint64(datagram.size()));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 12);
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.join('\n').contains("other=1 relay=1 invalidRelay=0"), 1500);
        QString output = logs.messages.join('\n');
        QVERIFY(output.contains(QString("udp=1 bytes=%1 peer=1").arg(datagram.size())));
        QVERIFY(output.contains("valid=1 matched=1"));
        QCOMPARE(logs.messages.filter("ROUKE_RX_RELAY_FIRST").size(), 1);
        QVERIFY(!output.contains("lastRelayMs=-1"));

        logs.messages.clear();
        // Valid MAVLink with invalid inner bytes, then invalid relay length.
        // Neither can acknowledge a camera request, but both reached 53022.
        const QByteArray badInner = fragmentBytes("not-an-inner-frame");
        QCOMPARE(box.writeDatagram(badInner, QHostAddress::LocalHost, controller.boundPort()), qint64(badInner.size()));
        send(box, controller, response, 7, 129);
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.join('\n').contains("other=1 relay=3 invalidRelay=1"), 1500);
        output = logs.messages.join('\n');
        QVERIFY(output.contains("valid=1 matched=1"));
        QVERIFY(!output.contains("resync=0"));
        QVERIFY(logs.messages.filter("ROUKE_RX_RELAY_FIRST").isEmpty());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 12);
        for (const QString &line : logs.messages) QVERIFY(line.toUtf8().size() < 600);
    }

    void receiveSnapshotsAreOptInPeriodicAndResetWithConfiguration()
    {
        QUdpSocket box, nextBox, foreign;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(nextBox.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(foreign.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        logs.messages.clear();
        QTest::qWait(1100);
        QVERIFY(logs.messages.isEmpty()); // Snapshot timer does not opt in to debug output.
        PayloadTraceFilter trace;
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.filter("ROUKE_RX_SNAPSHOT").size() == 1, 1500);
        QString output = logs.messages.join('\n');
        QVERIFY(output.contains("reason=periodic"));
        QVERIFY(output.contains("udp=0 bytes=0 peer=0"));
        QVERIFY(output.contains("lastUdpMs=-1 lastPeerMs=-1 lastRelayMs=-1 lastMatchedMs=-1"));
        for (const QString &line : logs.messages) QVERIFY(line.contains("session=1 report=1"));

        for (int i = 0; i < 20; ++i) send(box, controller, ack("gimbal_speed_ctrl"));
        QTRY_VERIFY(controller.responding());
        QTest::qWait(200);
        QCOMPARE(logs.messages.filter("ROUKE_RX_SNAPSHOT").size(), 1); // Burst never starts extra snapshots.
        QCOMPARE(logs.messages.filter("ROUKE_RX_RELAY_FIRST").size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.join('\n').contains("other=0 relay=20 invalidRelay=0"), 1500);
        QCOMPARE(logs.messages.filter("ROUKE_RX_SNAPSHOT").size(), 2);

        logs.messages.clear();
        send(foreign, controller, ack("gimbal_speed_ctrl"));
        QTRY_VERIFY_WITH_TIMEOUT(logs.messages.join('\n').contains("rejectPort=1"), 1500);
        output = logs.messages.join('\n');
        QVERIFY(output.contains(QString("lastSource=127.0.0.1:%1").arg(foreign.localPort())));
        QVERIFY(output.contains("peer=20"));
        QVERIFY(output.contains("relay=20")); // Rejected peer is visible but never decoded/admitted.

        logs.messages.clear();
        controller.setConfiguration(true, "127.0.0.1", nextBox.localPort(), 0, 7);
        output = logs.messages.join('\n');
        QVERIFY(output.contains(QString("ROUKE_RX_CONFIG session=2 peer=127.0.0.1:%1 localPort=%2")
                                    .arg(nextBox.localPort()).arg(controller.boundPort())));
        QVERIFY(output.contains("session=2 report=1 reason=configured"));
        QVERIFY(output.contains("udp=0 bytes=0 peer=0"));
        QVERIFY(output.contains("lastUdpMs=-1 lastPeerMs=-1 lastRelayMs=-1 lastMatchedMs=-1"));
        QVERIFY(!controller.responding());
        send(nextBox, controller, ack("gimbal_speed_ctrl"));
        QTRY_VERIFY(controller.responding());
        QCOMPARE(logs.messages.filter("ROUKE_RX_RELAY_FIRST").size(), 1);
        QVERIFY(logs.messages.filter("ROUKE_RX_RELAY_FIRST").first().contains("session=2"));

        controller.setConfiguration(false, {}, 0, 0, -1);
        logs.messages.clear();
        QTest::qWait(1100);
        QVERIFY(logs.messages.isEmpty()); // Disabled endpoint has no periodic timer output.
    }

    void zeroReceiveTimeoutProducesShortCorrelatedStages()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        PayloadLogCapture logs;
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        logs.messages.clear();
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QCOMPARE(logs.messages.size(), 3);
        const QString output = logs.messages.join('\n');
        QVERIFY(output.contains("reason=timeout cmd=lr1_iso"));
        QVERIFY(output.contains("udp=0 bytes=0 peer=0"));
        QVERIFY(output.contains("other=0 relay=0 invalidRelay=0"));
        QVERIFY(output.contains("lastRelayMs=-1"));
        QVERIFY(output.contains("valid=0 matched=0"));
        for (const QString &line : logs.messages) {
            QVERIFY(line.contains("session=1 report=1"));
            QVERIFY(line.toUtf8().size() < 600);
        }
        QVERIFY(controller.cameraParameters().isEmpty());
    }

    void singleRecordingButtonStopsWhileStartIsPending()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(!controller.recordingStopRequired());
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("action").toInt(), 0);
        QVERIFY(controller.recordingStopRequired());
        QVERIFY(!controller.recordingKnown());
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QVERIFY(controller.recordingStopQueued());
        QVERIFY(!box.hasPendingDatagrams());
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.recordingStopQueued());
        QVERIFY(controller.recordingStopRequired());
        QVERIFY(controller.recording());
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("action").toInt(), 1);
        // Repeated clicks during STOP cannot enqueue another STOP or a START.
        for (int i = 0; i < 3; ++i) QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QVERIFY(!controller.recordingStopQueued());
        QVERIFY(!box.hasPendingDatagrams());
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.recordingStopRequired());
        QVERIFY(controller.recordingKnown());
        QVERIFY(!controller.recording());
        QVERIFY(!box.hasPendingDatagrams());
    }

    void singleRecordingButtonStartTimeoutNeverRestarts()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(controller.recordingStopRequired());
        QVERIFY(!controller.recordingKnown());
        QVERIFY(!controller.setRecording(true)); // Explicit API also respects the latch.
        QVERIFY(!box.hasPendingDatagrams());
        for (int i = 0; i < 2; ++i) {
            QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
            QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("action").toInt(), 1);
            send(box, controller, ack("lr1_record")); // Could still be a delayed START ACK.
            QTRY_VERIFY(!controller.pending());
            QVERIFY(controller.recordingStopRequired());
            QVERIFY(!controller.recordingKnown());
        }
    }

    void singleRecordingButtonRejectedStartAndStop()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_record", 1));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.recordingStopRequired());
        QVERIFY(!controller.recording());
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("action").toInt(), 0);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recording());
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_record", 1));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.recordingStopRequired());
        QVERIFY(controller.recording()); // Refused STOP did not report a stopped camera.
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("action").toInt(), 1);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.recordingStopRequired());
        QVERIFY(!controller.recording());
    }

    void rejectedStartCannotCancelQueuedStopIntent()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveStreamRequest(box);
        QVERIFY(controller.setRecording(false));
        send(box, controller, ack("lr1_record", 1));
        QTRY_VERIFY(!controller.recordingStopQueued());
        QVERIFY(controller.pending());
        QVERIFY(controller.recordingStopRequired());
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("action").toInt(), 1);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.recordingStopRequired());
    }

    void singleRecordingButtonRetriesStopAfterStopTimeout()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recording());
        QVERIFY(controller.setRecording(false));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(controller.recordingStopRequired());
        QVERIFY(!controller.recordingKnown());
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("action").toInt(), 1);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.recordingStopRequired());
        QVERIFY(controller.recordingKnown());
        QVERIFY(!controller.recording());
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("action").toInt(), 0);
    }

    void recordingStopIntentFollowsThePhysicalEndpoint()
    {
        QUdpSocket first, second, localReservation;
        QVERIFY(first.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(second.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(localReservation.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        const auto changedLocalPort = localReservation.localPort();
        localReservation.close();
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", first.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveStreamRequest(first);
        send(first, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recording());
        controller.setConfiguration(false, "127.0.0.1", first.localPort(), 0, 7);
        QVERIFY(controller.recordingStopRequired());
        QVERIFY(!controller.recordingKnown());
        controller.setConfiguration(true, "127.0.0.1", first.localPort(), changedLocalPort, 7);
        QVERIFY(controller.recordingStopRequired()); // Changing only the local socket preserves ownership.
        controller.setConfiguration(true, "127.0.0.1", first.localPort(), 0, 8);
        QVERIFY(!controller.recordingStopRequired()); // A different payload address is independent.
        controller.setConfiguration(true, "127.0.0.1", second.localPort(), 0, 7);
        QVERIFY(!controller.recordingStopRequired());
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QCOMPARE(receiveStreamRequest(second).value("data").toObject().value("action").toInt(), 0);
        controller.setConfiguration(true, "127.0.0.1", first.localPort(), 0, 7);
        QVERIFY(controller.recordingStopRequired());
        QVERIFY(controller.setRecording(!controller.recordingStopRequired()));
        QCOMPARE(receiveStreamRequest(first).value("data").toObject().value("action").toInt(), 1);
        send(first, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.recordingStopRequired());
        controller.setConfiguration(true, "127.0.0.1", second.localPort(), 0, 7);
        QVERIFY(controller.recordingStopRequired()); // The interrupted second endpoint also keeps STOP.
    }

    void failedRecordingSubmissionDoesNotInventASession()
    {
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", 0, 0, 7);
        QVERIFY(!controller.setRecording(true));
        QVERIFY(!controller.recordingStopRequired());
        QVERIFY(!controller.recordingKnown());
        QVERIFY(!controller.setRecording(false));
        QVERIFY(!controller.recordingStopRequired());
    }

    void sdCardCapacity_data()
    {
        QTest::addColumn<QJsonObject>("data");
        QTest::addColumn<int>("code");
        QTest::addColumn<bool>("known");
        QTest::newRow("present") << QJsonObject({{"total_capacity", 32000}, {"free_capacity", 17000}}) << 0 << true;
        QTest::newRow("full-is-present") << QJsonObject({{"total_capacity", 32000}, {"free_capacity", 0}}) << 0 << true;
        QTest::newRow("long-not-int32") << QJsonObject({{"total_capacity", 4294967296.0}, {"free_capacity", 1}}) << 0 << true;
        QTest::newRow("zero-is-unknown") << QJsonObject({{"total_capacity", 0}, {"free_capacity", 0}}) << 0 << false;
        QTest::newRow("missing") << QJsonObject{} << 0 << false;
        QTest::newRow("missing-free") << QJsonObject({{"total_capacity", 32000}}) << 0 << false;
        QTest::newRow("negative") << QJsonObject({{"total_capacity", 32000}, {"free_capacity", -1}}) << 0 << false;
        QTest::newRow("free-exceeds-total") << QJsonObject({{"total_capacity", 32000}, {"free_capacity", 32001}}) << 0 << false;
        QTest::newRow("fractional") << QJsonObject({{"total_capacity", 32000.5}, {"free_capacity", 1}}) << 0 << false;
        QTest::newRow("string") << QJsonObject({{"total_capacity", "32000"}, {"free_capacity", 1}}) << 0 << false;
        QTest::newRow("bool") << QJsonObject({{"total_capacity", true}, {"free_capacity", 0}}) << 0 << false;
        QTest::newRow("not-exact-json-integer") << QJsonObject({{"total_capacity", 9007199254740992.0}, {"free_capacity", 1}}) << 0 << false;
        QTest::newRow("rejected") << QJsonObject({{"total_capacity", 32000}, {"free_capacity", 17000}}) << 1 << false;
    }

    void sdCardCapacity()
    {
        QFETCH(QJsonObject, data);
        QFETCH(int, code);
        QFETCH(bool, known);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(!controller.sdCardStatusKnown());
        QVERIFY(!controller.sdCardInserted());
        QVERIFY(controller.requestSdCardStatus());
        QVERIFY(!controller.requestSdCardStatus());
        QVERIFY(!controller.pending());
        const auto request = receiveStreamRequest(box);
        QCOMPARE(request.value("cmd").toString(), QString("get_sdcard_capacity"));
        QCOMPARE(request.value("data").toObject(), QJsonObject{});
        sendStream(box, controller, sdCardAck(data, code));
        QTRY_VERIFY(!controller.sdCardQueryPending());
        QCOMPARE(controller.sdCardStatusKnown(), known);
        QCOMPARE(controller.sdCardInserted(), known);
        QCOMPARE(controller.lastError(), QString());
        QVERIFY(finished.isEmpty());
    }

    void sdCardQueryDoesNotOwnCameraLane()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter("iso", 4));
        receiveStreamRequest(box);
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        QCOMPARE(controller.pendingParameter(), QString("iso"));
        sendStream(box, controller, sdCardAck());
        QTRY_VERIFY(controller.sdCardInserted());
        QVERIFY(controller.pending());
        QVERIFY(controller.setRecording(false));
        send(box, controller, ack("lr1_iso"));
        QTRY_COMPARE(controller.pendingCommand(), QString("lr1_record"));
        const auto stop = receiveStreamRequest(box);
        QCOMPARE(stop.value("data").toObject().value("action").toInt(), 1);
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 4);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        QVERIFY(controller.setRecording(false)); // SD query itself never queues STOP.
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_record"));
        QVERIFY(controller.sdCardQueryPending());
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.sdCardQueryPending());
    }

    void sdCardFailureIsIndependentAndCanRecover()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(!controller.setCameraParameter("iso", -1));
        const auto cameraError = controller.lastError();
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.sdCardQueryPending(), 4500);
        QVERIFY(!controller.sdCardStatusKnown());
        QVERIFY(!controller.sdCardInserted());
        QVERIFY(!controller.sdCardError().isEmpty());
        QCOMPARE(controller.lastError(), cameraError);
        sendStream(box, controller, sdCardAck()); // No outstanding query: ignore late ACK.
        QTest::qWait(30);
        QVERIFY(!controller.sdCardStatusKnown());
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        sendStream(box, controller, sdCardAck());
        QTRY_VERIFY(controller.sdCardInserted());
        QVERIFY(controller.sdCardError().isEmpty());
        QCOMPARE(controller.lastError(), cameraError);
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        sendStream(box, controller, sdCardAck({}, 1));
        QTRY_VERIFY(!controller.sdCardQueryPending());
        QVERIFY(!controller.sdCardStatusKnown());
        QVERIFY(!controller.sdCardInserted());
        QCOMPARE(controller.lastError(), cameraError);
    }

    void sdCardRouteAndSplitSerialAreChecked()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        sendStream(box, controller, sdCardAck(), 8);
        auto wrongTarget = sdCardAck();
        wrongTarget["target"] = "osdk";
        sendStream(box, controller, wrongTarget);
        auto wrongSource = sdCardAck();
        wrongSource["source"] = "osdk";
        sendStream(box, controller, wrongSource);
        QTest::qWait(30);
        QVERIFY(controller.sdCardQueryPending());
        QVERIFY(!controller.sdCardStatusKnown());
        sendStream(box, controller, sdCardAck());
        QTRY_VERIFY(!controller.sdCardQueryPending());
        const auto duplicate = rawFrame(sdCardAck());
        sendFragment(box, controller, duplicate.left(80));
        QTest::qWait(30);
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        sendFragment(box, controller, duplicate.mid(80));
        QTest::qWait(30);
        QVERIFY(controller.sdCardQueryPending());
        sendStream(box, controller, sdCardAck());
        QTRY_VERIFY(!controller.sdCardQueryPending());
        QVERIFY(controller.sdCardInserted());
    }

    void sdCardFreshnessAndEndpointReset()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        sendStream(box, controller, sdCardAck());
        QTRY_VERIFY(controller.sdCardInserted());
        QTimer heartbeat;
        heartbeat.setInterval(1000);
        connect(&heartbeat, &QTimer::timeout, this, [&]() { send(box, controller, ack("lr1_focus")); });
        heartbeat.start();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.sdCardStatusKnown(), 27000);
        QVERIFY(controller.responding()); // Camera traffic cannot refresh SD telemetry.
        QVERIFY(!controller.sdCardInserted());
        heartbeat.stop();
        QVERIFY(controller.requestSdCardStatus());
        receiveStreamRequest(box);
        sendStream(box, controller, sdCardAck());
        QTRY_VERIFY(controller.sdCardInserted());
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 8);
        QVERIFY(!controller.sdCardStatusKnown());
        QVERIFY(!controller.sdCardInserted());
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 8);
        QVERIFY(!controller.sdCardQueryPending());
    }

    void photoCaptureModeSequence()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(!controller.setPhotoCaptureMode(true));
        QVERIFY(!box.hasPendingDatagrams());
        send(box, controller, ack("heartbeat"));
        QTRY_VERIFY(controller.responding());
        bool laneWasReleased = false;
        connect(&controller, &RoukePayloadController::stateChanged, &controller, [&]() {
            if (controller.photoCaptureModePending() && !controller.pending()) laneWasReleased = true;
        });
        for (bool tof : {true, false}) {
            QVERIFY(controller.setPhotoCaptureMode(tof));
            QVERIFY(controller.photoCaptureModePending());
            QCOMPARE(controller.pendingParameter(), QString("photoMode"));
            const auto mode = receiveStreamRequest(box);
            QCOMPARE(mode.value("cmd").toString(), QString("lr1_photo_mode"));
            QCOMPARE(mode.value("data").toObject(), QJsonObject({{"mode", tof ? 1 : 0}}));
            QVERIFY(!controller.setPhotoCaptureMode(!tof));
            QVERIFY(!controller.setCameraParameter("triggerPhoto", 0));
            QVERIFY(!controller.saveFocusValue());
            QVERIFY(!box.hasPendingDatagrams());
            send(box, controller, ack("lr1_photo_mode"));
            QTRY_COMPARE(controller.pendingParameter(), QString("triggerPhoto"));
            QVERIFY(controller.photoCaptureModePending());
            QCOMPARE(controller.cameraParameters().value("photoMode").toInt(), tof ? 1 : 0);
            const auto trigger = receiveStreamRequest(box);
            QCOMPARE(trigger.value("cmd").toString(), QString("lr1_trigger_photo"));
            QCOMPARE(trigger.value("data").toObject(), QJsonObject({{"enable", tof ? 1 : 0}}));
            QVERIFY(!controller.setCameraParameter("photoMode", tof ? 0 : 1));
            send(box, controller, ack("lr1_trigger_photo"));
            QTRY_VERIFY(!controller.pending());
            QVERIFY(!controller.photoCaptureModePending());
            QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), tof ? 1 : 0);
            QVERIFY(controller.lastError().isEmpty());
        }
        QVERIFY(!laneWasReleased);
        // Settings continue to write the same cache independently of shortcuts.
        QVERIFY(controller.setCameraParameter("photoMode", 1));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_photo_mode"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("photoMode").toInt(), 1);
        QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), 0);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void photoCaptureCompletionRearmsTof()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        send(box, controller, ack("heartbeat"));
        QTRY_VERIFY(controller.responding());

        for (int cycle = 1; cycle <= 2; ++cycle) {
            QSignalSpy completed(&controller, &RoukePayloadController::photoCaptureCompleted);
            QVERIFY(controller.setPhotoCaptureMode(true));
            const auto mode = receiveStreamRequest(box);
            QCOMPARE(mode.value("cmd").toString(), QString("lr1_photo_mode"));
            QCOMPARE(mode.value("data").toObject(), QJsonObject({{"mode", 1}}));
            send(box, controller, ack("lr1_photo_mode"));
            QTRY_COMPARE(controller.pendingParameter(), QString("triggerPhoto"));
            const auto trigger = receiveStreamRequest(box);
            QCOMPARE(trigger.value("cmd").toString(), QString("lr1_trigger_photo"));
            QCOMPARE(trigger.value("data").toObject(), QJsonObject({{"enable", 1}}));
            send(box, controller, ack("lr1_trigger_photo"));
            QTRY_VERIFY(!controller.pending());
            QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), 1);

            QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
            sendStream(box, controller, takePhotoResultPush());
            QTRY_COMPARE(controller.cameraParameters().value("triggerPhoto", -1).toInt(), 0);
            QCOMPARE(controller.cameraParameters().value("photoMode").toInt(), 1);
            const auto parameters = controller.cameraParameters();
            sendStream(box, controller, takePhotoResultPush());
            sendStream(box, controller, tofPush(cycle)); // Wait for the duplicate to pass through the UDP reader.
            QTRY_COMPARE(controller.tofDistanceMeters(), cycle);
            QCOMPARE(controller.cameraParameters(), parameters);
            QCOMPARE(completed.count(), 1);
            QVERIFY(!controller.pending());
            QVERIFY(!controller.photoCaptureModePending());
            QCOMPARE(finished.count(), 0);
            QVERIFY(!box.hasPendingDatagrams());
        }
    }

    void photoCaptureCompletionRequiresValidRoute()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter("triggerPhoto", 1));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_trigger_photo"));
        send(box, controller, ack("lr1_trigger_photo"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), 1);

        const auto sendInvalid = [&](const char *field, const QJsonValue &value) {
            auto push = takePhotoResultPush();
            push[field] = value;
            sendStream(box, controller, push);
        };
        sendInvalid("source", "osdk");
        sendInvalid("target", "osdk");
        sendInvalid("type", "ack");
        sendInvalid("code", 1);
        sendInvalid("code", "0");
        sendStream(box, controller, takePhotoResultPush(), 8);
        sendStream(box, controller, tofPush(42));
        QTRY_COMPARE(controller.tofDistanceMeters(), 42);
        QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), 1);
        QVERIFY(!box.hasPendingDatagrams());

        QVERIFY(controller.setCameraParameter("whiteBalance", 5));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_white_balance"));
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        sendStream(box, controller, takePhotoResultPush());
        QTRY_COMPARE(controller.cameraParameters().value("triggerPhoto", -1).toInt(), 0);
        QVERIFY(controller.pending());
        QCOMPARE(controller.pendingParameter(), QString("whiteBalance"));
        QCOMPARE(finished.count(), 0);
        QVERIFY(!box.hasPendingDatagrams());
        send(box, controller, ack("lr1_white_balance"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(controller.cameraParameters().value("whiteBalance").toInt(), 5);
        QCOMPARE(controller.cameraParameters().value("triggerPhoto", -1).toInt(), 0);
    }

    void photoCaptureCompletionBeforeTriggerAck()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        send(box, controller, ack("heartbeat"));
        QTRY_VERIFY(controller.responding());
        QVERIFY(controller.setPhotoCaptureMode(true));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_photo_mode"));
        send(box, controller, ack("lr1_photo_mode"));
        QTRY_COMPARE(controller.pendingParameter(), QString("triggerPhoto"));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_trigger_photo"));
        sendStream(box, controller, takePhotoResultPush());
        send(box, controller, ack("lr1_trigger_photo"));
        sendStream(box, controller, tofPush(23));
        QTRY_COMPARE(controller.tofDistanceMeters(), 23);
        QVERIFY(!controller.pending());
        QVERIFY(!controller.photoCaptureModePending());
        QCOMPARE(controller.cameraParameters().value("photoMode").toInt(), 1);
        QCOMPARE(controller.cameraParameters().value("triggerPhoto", -1).toInt(), 0);
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.setPhotoCaptureMode(true));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_photo_mode"));
    }

    void photoCaptureCompletionAfterTriggerTimeout()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter("triggerPhoto", 1));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 5000);
        QVERIFY(!controller.lastError().isEmpty());
        sendStream(box, controller, takePhotoResultPush());
        QTRY_COMPARE(controller.cameraParameters().value("triggerPhoto", -1).toInt(), 0);
        QVERIFY(controller.lastError().isEmpty());
        QVERIFY(controller.setPhotoCaptureMode(true));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_photo_mode"));
        send(box, controller, ack("lr1_photo_mode"));
        QTRY_COMPARE(controller.pendingParameter(), QString("triggerPhoto"));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_trigger_photo"));
        send(box, controller, ack("lr1_trigger_photo"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), 1);
        QVERIFY(controller.lastError().isEmpty());
    }

    void photoCaptureCompletionSplitAcrossTriggerWrites()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy completed(&controller, &RoukePayloadController::photoCaptureCompleted);
        const auto frame = rawFrame(takePhotoResultPush());
        sendFragment(box, controller, frame.left(32));
        // Another MAVLink component confirms that the first fragment reached the reader.
        sendFragment(box, controller, rawFrame(tofPush(11)), 7, 42, 78);
        QTRY_COMPARE(controller.tofDistanceMeters(), 11);
        QVERIFY(controller.setCameraParameter("triggerPhoto", 1));
        receiveStreamRequest(box);
        sendFragment(box, controller, frame.mid(32));
        send(box, controller, ack("lr1_trigger_photo"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("triggerPhoto", -1).toInt(), 1);
        QCOMPARE(completed.count(), 0);
    }

    void photoCaptureModeFailure_data()
    {
        QTest::addColumn<bool>("secondStep");
        QTest::addColumn<QString>("failure");
        for (bool second : {false, true}) {
            for (const char *failure : {"reject", "timeout", "opposite", "malformed"}) {
                const QByteArray name = QByteArray(second ? "trigger-" : "mode-") + failure;
                QTest::newRow(name.constData()) << second << QString::fromLatin1(failure);
            }
        }
    }

    void photoCaptureModeFailure()
    {
        QFETCH(bool, secondStep);
        QFETCH(QString, failure);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        send(box, controller, ack("heartbeat"));
        QTRY_VERIFY(controller.responding());
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        QVERIFY(controller.setPhotoCaptureMode(true));
        receiveStreamRequest(box);
        if (secondStep) {
            send(box, controller, ack("lr1_photo_mode"));
            QTRY_COMPARE(controller.pendingParameter(), QString("triggerPhoto"));
            receiveStreamRequest(box);
        }
        const QString command = secondStep ? "lr1_trigger_photo" : "lr1_photo_mode";
        const QString key = secondStep ? "triggerPhoto" : "photoMode";
        if (failure != "timeout") {
            auto response = ack(command, failure == "reject" ? 1 : 0);
            if (failure == "opposite" || failure == "malformed") {
                response["data"] = QJsonObject{{secondStep ? "enable" : "mode", failure == "opposite" ? 0 : 2}};
            }
            send(box, controller, response);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 5000);
        QVERIFY(!controller.photoCaptureModePending());
        QVERIFY(!controller.lastError().isEmpty());
        QVERIFY(!finished.last().at(1).toBool());
        if (failure == "opposite") QCOMPARE(controller.cameraParameters().value(key).toInt(), 0);
        else QVERIFY(!controller.cameraParameters().contains(key));
        if (secondStep) QCOMPARE(controller.cameraParameters().value("photoMode").toInt(), 1);
        else QVERIFY(!controller.cameraParameters().contains("triggerPhoto"));
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        if (failure == "timeout") {
            // A late success cannot resume the cancelled two-command operation.
            send(box, controller, ack(command));
            QTest::qWait(80);
            QVERIFY(!controller.photoCaptureModePending());
            QVERIFY(!controller.cameraParameters().contains(key));
            QVERIFY(!box.hasPendingDatagrams());
        }
    }

    void photoCaptureModeReset_data()
    {
        QTest::addColumn<bool>("secondStep");
        QTest::newRow("mode") << false;
        QTest::newRow("trigger") << true;
    }

    void photoCaptureModeReset()
    {
        QFETCH(bool, secondStep);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        send(box, controller, ack("heartbeat"));
        QTRY_VERIFY(controller.responding());
        QVERIFY(controller.setPhotoCaptureMode(true));
        receiveStreamRequest(box);
        if (secondStep) {
            send(box, controller, ack("lr1_photo_mode"));
            QTRY_COMPARE(controller.pendingParameter(), QString("triggerPhoto"));
            receiveStreamRequest(box);
        }
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(!controller.pending());
        QVERIFY(!controller.photoCaptureModePending());
        QVERIFY(controller.cameraParameters().isEmpty());
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 8);
        send(box, controller, ack(secondStep ? "lr1_trigger_photo" : "lr1_photo_mode"));
        QTest::qWait(80);
        QVERIFY(controller.cameraParameters().isEmpty());
        QVERIFY(!box.hasPendingDatagrams());
    }

    void photoCaptureModeKeepsQueuedWorkOutsideSequence()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        send(box, controller, ack("heartbeat"));
        QTRY_VERIFY(controller.responding());
        QVERIFY(controller.setPhotoCaptureMode(true));
        receiveStreamRequest(box);
        controller.refreshCameraParameters();
        QVERIFY(controller.setRecording(false));
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams());
        send(box, controller, ack("lr1_photo_mode"));
        QTRY_COMPARE(controller.pendingParameter(), QString("triggerPhoto"));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_trigger_photo"));
        QVERIFY(controller.recordingStopQueued());
        send(box, controller, ack("lr1_trigger_photo"));
        QTRY_COMPARE(controller.pendingCommand(), QString("lr1_record"));
        QVERIFY(!controller.photoCaptureModePending());
        const auto stop = receiveStreamRequest(box);
        QCOMPARE(stop.value("data").toObject(), QJsonObject({{"action", 1}}));
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(box.hasPendingDatagrams());
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_iso"));
    }

    void cameraParameters_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<int>("value");
        QTest::addColumn<QString>("command");
        QTest::addColumn<QJsonObject>("data");
        QTest::newRow("iso") << QString("iso") << 34 << QString("lr1_iso")
            << QJsonObject({{"action", 1}, {"value", 34}});
        QTest::newRow("white-balance") << QString("whiteBalance") << 14 << QString("lr1_white_balance")
            << QJsonObject({{"action", 1}, {"value", 14}});
        QTest::newRow("focus-mode") << QString("focusMode") << 4 << QString("lr1_focus_mode")
            << QJsonObject({{"mode", 4}});
        QTest::newRow("shutter-index") << QString("shutterSpeed") << 5 << QString("lr1_shutter_speed")
            << QJsonObject({{"shutter_speed", 5}});
        QTest::newRow("shutter-4000") << QString("shutterSpeed") << 52 << QString("lr1_shutter_speed")
            << QJsonObject({{"shutter_speed", 52}});
        QTest::newRow("shutter-6000") << QString("shutterSpeed") << 53 << QString("lr1_shutter_speed")
            << QJsonObject({{"shutter_speed", 53}});
        QTest::newRow("shutter-8000") << QString("shutterSpeed") << 54 << QString("lr1_shutter_speed")
            << QJsonObject({{"shutter_speed", 54}});
        QTest::newRow("focus-raw") << QString("focusValue") << 1200 << QString("lr1_focus_value_set")
            << QJsonObject({{"value", 1200}});
        QTest::newRow("aperture-index") << QString("aperture") << 3 << QString("lr1_aperture")
            << QJsonObject({{"aperture_index", 3}});
        QTest::newRow("aperture-f1.8") << QString("aperture") << 0 << QString("lr1_aperture")
            << QJsonObject({{"aperture_index", 0}});
        QTest::newRow("aperture-f3.5") << QString("aperture") << 6 << QString("lr1_aperture")
            << QJsonObject({{"aperture_index", 6}});
        QTest::newRow("aperture-f22") << QString("aperture") << 22 << QString("lr1_aperture")
            << QJsonObject({{"aperture_index", 22}});
        QTest::newRow("quality") << QString("imageQuality") << 4 << QString("lr1_image_quality")
            << QJsonObject({{"quality", 4}});
        QTest::newRow("size-zero-is-large") << QString("imageSize") << 0 << QString("lr1_image_size")
            << QJsonObject({{"operate", 1}, {"size", 0}});
        QTest::newRow("photo-mode-manual") << QString("photoMode") << 0 << QString("lr1_photo_mode")
            << QJsonObject({{"mode", 0}});
        QTest::newRow("photo-mode-tof") << QString("photoMode") << 1 << QString("lr1_photo_mode")
            << QJsonObject({{"mode", 1}});
        QTest::newRow("trigger-off") << QString("triggerPhoto") << 0 << QString("lr1_trigger_photo")
            << QJsonObject({{"enable", 0}});
        QTest::newRow("trigger-on") << QString("triggerPhoto") << 1 << QString("lr1_trigger_photo")
            << QJsonObject({{"enable", 1}});
        QTest::newRow("threshold-80-metres") << QString("distanceThreshold") << 8000 << QString("lr1_distance_threshold")
            << QJsonObject({{"distance_cm", 8000}});
        QTest::newRow("threshold-centimetres") << QString("distanceThreshold") << 15000 << QString("lr1_distance_threshold")
            << QJsonObject({{"distance_cm", 15000}});
    }

    void cameraParameters()
    {
        QFETCH(QString, key);
        QFETCH(int, value);
        QFETCH(QString, command);
        QFETCH(QJsonObject, data);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.cameraParameters().isEmpty());
        QVERIFY(!box.hasPendingDatagrams()); // In particular, no automatic trigger enable.
        QVERIFY(controller.setCameraParameter(key, value));
        QCOMPARE(controller.pendingParameter(), key);
        QVERIFY(!controller.cameraParameters().contains(key));
        const auto request = receiveStreamRequest(box);
        QCOMPARE(request.value("source").toString(), QString("msdk"));
        QCOMPARE(request.value("target").toString(), QString("psdk"));
        QCOMPARE(request.value("cmd").toString(), command);
        QCOMPARE(request.value("data").toObject(), data);
        send(box, controller, ack(command));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.pendingParameter(), QString());
        QCOMPARE(controller.cameraParameters().value(key).toInt(), value);
        QVERIFY(finished.last().at(1).toBool());
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.cameraParameters().isEmpty());
    }

    void photoModeAndTriggerRemainIndependentOfManualCapture()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        QVERIFY(!controller.cameraParameters().contains("photoMode"));
        QVERIFY(!controller.cameraParameters().contains("triggerPhoto"));

        QVERIFY(controller.setCameraParameter("photoMode", 1));
        auto request = receiveStreamRequest(box);
        QCOMPARE(request.value("cmd").toString(), QString("lr1_photo_mode"));
        QCOMPARE(request.value("data").toObject(), QJsonObject({{"mode", 1}}));
        QVERIFY(!controller.cameraParameters().contains("photoMode"));
        sendStream(box, controller, ack("lr1_photo_mode"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("photoMode").toInt(), 1);
        QVERIFY(!controller.cameraParameters().contains("triggerPhoto"));
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams()); // No trigger change or unsupported mode read.

        QVERIFY(controller.setCameraParameter("triggerPhoto", 1));
        request = receiveStreamRequest(box);
        QCOMPARE(request.value("cmd").toString(), QString("lr1_trigger_photo"));
        QCOMPARE(request.value("data").toObject(), QJsonObject({{"enable", 1}}));
        sendStream(box, controller, ack("lr1_trigger_photo"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), 1);
        QCOMPARE(controller.cameraParameters().value("photoMode").toInt(), 1);
        QTest::qWait(80);
        QVERIFY(!box.hasPendingDatagrams()); // Enabling the trigger does not resend the mode.

        QVERIFY(controller.takePhoto());
        request = receiveStreamRequest(box);
        QCOMPARE(request.value("source").toString(), QString("msdk"));
        QCOMPARE(request.value("target").toString(), QString("psdk"));
        QCOMPARE(request.value("cmd").toString(), QString("lr1_take_photo"));
        QVERIFY(request.value("data").toObject().isEmpty());
        sendStream(box, controller, ack("lr1_take_photo"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.photoCount(), 1);
        QCOMPARE(controller.cameraParameters().value("photoMode").toInt(), 1);
        QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), 1);
    }

    void cameraParameterReads_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QString>("command");
        QTest::addColumn<QJsonObject>("requestData");
        QTest::addColumn<QJsonObject>("responseData");
        QTest::newRow("iso") << QString("iso") << QString("lr1_iso")
            << QJsonObject({{"action", 0}, {"value", 0}}) << QJsonObject({{"value", 1600}});
        QTest::newRow("white-balance") << QString("whiteBalance") << QString("lr1_white_balance")
            << QJsonObject({{"action", 0}, {"value", 0}}) << QJsonObject({{"value", 3}});
        QTest::newRow("white-balance-zero") << QString("whiteBalance") << QString("lr1_white_balance")
            << QJsonObject({{"action", 0}, {"value", 0}}) << QJsonObject({{"value", 0}});
        QTest::newRow("focus-value") << QString("focusValue") << QString("lr1_focus_value_get")
            << QJsonObject{} << QJsonObject({{"value", 1200}});
        QTest::newRow("image-size") << QString("imageSize") << QString("lr1_image_size")
            << QJsonObject({{"operate", 0}, {"size", 0}}) << QJsonObject({{"size", 2}});
    }

    void isoPhysicalReportReassemblesAndContinuesInitialization()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        controller.initializeCameraParameters();
        QTRY_VERIFY(box.hasPendingDatagrams());
        const auto request = receiveStreamRequest(box);
        QCOMPARE(request.value("cmd").toString(), QString("lr1_iso"));
        QCOMPARE(request.value("data").toObject().value("action").toInt(-1), 0);
        auto response = ack("lr1_iso");
        response["msg"] = QString::fromUtf8("\xe8\x8e\xb7\xe5\x8f\x96ISO"); // 获取ISO, as captured.
        response["data"] = QJsonObject{{"action", 0}, {"value", 1600}};
        const auto frame = rawFrame(response);
        QCOMPARE(frame.size(), 129); // The field capture's 128-byte + 1-byte ACK.
        sendFragment(box, controller, frame.left(128), 7, 255, 190, 106);
        QTest::qWait(30);
        QVERIFY(controller.pending());
        QCOMPARE(finished.count(), 0);
        QVERIFY(!controller.cameraParameters().contains("iso"));
        sendFragment(box, controller, frame.mid(128), 7, 255, 190, 107);
        QTRY_COMPARE(finished.count(), 1);
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 1600);

        const QStringList commands{"lr1_white_balance", "lr1_focus_value_get", "lr1_image_size"};
        const QList<int> values{0, 3214, 0};
        for (int i = 0; i < commands.size(); ++i) {
            QTRY_VERIFY(box.hasPendingDatagrams());
            const auto next = receiveStreamRequest(box);
            QCOMPARE(next.value("cmd").toString(), commands.at(i));
            sendStream(box, controller, parameterReport(next, values.at(i)));
            QTRY_COMPARE(finished.count(), i + 2);
            QVERIFY(finished.last().at(1).toBool());
        }
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().size(), 4);
        QTest::qWait(50);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void isoReadAcceptsReportedIntegerDomain_data()
    {
        QTest::addColumn<int>("value");
        QTest::newRow("zero") << 0;
        QTest::newRow("above-write-index-range") << 35;
        QTest::newRow("maximum-wire-integer") << std::numeric_limits<int>::max();
    }

    void isoReadAcceptsReportedIntegerDomain()
    {
        QFETCH(int, value);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestCameraParameter("iso"));
        const auto request = receiveStreamRequest(box);
        sendStream(box, controller, parameterReport(request, value));
        QTRY_COMPARE(finished.count(), 1);
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), value);
        QVERIFY(controller.lastError().isEmpty());
    }

    void isoReadIgnoresExplicitWriteOperation_data()
    {
        QTest::addColumn<int>("code");
        QTest::addColumn<QJsonValue>("action");
        QTest::newRow("successful-set") << 0 << QJsonValue(1);
        QTest::newRow("rejected-set") << 1 << QJsonValue(1);
        QTest::newRow("malformed-operation") << 0 << QJsonValue(QString("0"));
    }

    void isoReadIgnoresExplicitWriteOperation()
    {
        QFETCH(int, code);
        QFETCH(QJsonValue, action);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        auto response = ack("lr1_iso", code);
        response["data"] = QJsonObject{{"action", action}, {"value", 1600}};
        sendStream(box, controller, response);
        QTRY_VERIFY(controller.responding());
        QVERIFY(controller.pending());
        QCOMPARE(finished.count(), 0);
        QVERIFY(!controller.cameraParameters().contains("iso"));

        response["code"] = 0;
        response["data"] = QJsonObject{{"action", 0}, {"value", 1600}};
        sendStream(box, controller, response);
        QTRY_COMPARE(finished.count(), 1);
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 1600);
    }

    void cameraParameterReads()
    {
        QFETCH(QString, key);
        QFETCH(QString, command);
        QFETCH(QJsonObject, requestData);
        QFETCH(QJsonObject, responseData);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestCameraParameter(key));
        QCOMPARE(controller.pendingParameter(), key);
        const auto request = receiveStreamRequest(box);
        QCOMPARE(request.value("cmd").toString(), command);
        QCOMPARE(request.value("data").toObject(), requestData);
        QVERIFY(!controller.cameraParameters().contains(key));
        auto response = ack(command);
        response["data"] = responseData;
        const auto frame = rawFrame(response);
        for (int offset = 0; offset < frame.size(); offset += 128) sendFragment(box, controller, frame.mid(offset, 128));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value(key, -1).toInt(), responseData.begin().value().toInt());
        QVERIFY(finished.last().at(1).toBool());
        // A failed read preserves the previous confirmed report.
        QVERIFY(controller.requestCameraParameter(key));
        receiveStreamRequest(box);
        send(box, controller, ack(command));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value(key, -1).toInt(), responseData.begin().value().toInt());
        QVERIFY(!finished.last().at(1).toBool());
        QVERIFY(!controller.lastError().isEmpty());
    }

    void parameterReadRecoversAfterTimeout_data()
    {
        cameraParameterReads_data();
    }

    void parameterReadRecoversAfterTimeout()
    {
        QFETCH(QString, key);
        QFETCH(QString, command);
        QFETCH(QJsonObject, requestData);
        QFETCH(QJsonObject, responseData);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestCameraParameter(key));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject(), requestData);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(!finished.last().at(1).toBool());

        QVERIFY(controller.requestCameraParameter(key));
        receiveStreamRequest(box);
        auto response = ack(command);
        response["data"] = responseData;
        sendStream(box, controller, response);
        QTRY_VERIFY(!controller.pending());
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(controller.cameraParameters().value(key).toInt(), responseData.begin().value().toInt());
        QVERIFY(controller.lastError().isEmpty());
        QVERIFY(!box.hasPendingDatagrams()); // No hidden retry or follow-up write.
    }

    void readAfterUncertainWriteRequiresValueAndPreservesWriteLock_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QString>("command");
        QTest::addColumn<QString>("field");
        QTest::newRow("iso") << QString("iso") << QString("lr1_iso") << QString("value");
        QTest::newRow("white-balance") << QString("whiteBalance") << QString("lr1_white_balance") << QString("value");
        QTest::newRow("image-size") << QString("imageSize") << QString("lr1_image_size") << QString("size");
    }

    void readAfterUncertainWriteRequiresValueAndPreservesWriteLock()
    {
        QFETCH(QString, key);
        QFETCH(QString, command);
        QFETCH(QString, field);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter(key, 1));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);

        QVERIFY(controller.requestCameraParameter(key));
        receiveStreamRequest(box);
        const int completionCount = finished.count();
        sendStream(box, controller, ack(command)); // Delayed empty SET ACK, not a GET result.
        QTRY_VERIFY(controller.responding());
        QVERIFY(controller.pending());
        QCOMPARE(finished.count(), completionCount);
        QVERIFY(!controller.cameraParameters().contains(key));
        auto invalid = ack(command);
        invalid["data"] = QJsonObject{{field, -1}};
        sendStream(box, controller, invalid);
        QTest::qWait(20);
        QVERIFY(controller.pending());
        QCOMPARE(finished.count(), completionCount);

        auto report = ack(command);
        const int reportedValue = key == "iso" ? 1600 : 2;
        report["data"] = QJsonObject{{field, reportedValue}};
        sendStream(box, controller, report);
        QTRY_VERIFY(!controller.pending());
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(controller.cameraParameters().value(key).toInt(), reportedValue);

        // Reporting a value did not prove the timed-out write outcome. A new
        // same-command SET still cannot consume an ambiguous delayed ACK.
        QVERIFY(controller.setCameraParameter(key, 3));
        receiveStreamRequest(box);
        sendStream(box, controller, ack(command));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!finished.last().at(1).toBool());
        QVERIFY(!controller.cameraParameters().contains(key));
    }

    void readTimeoutDoesNotPoisonLaterWrite_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QString>("command");
        QTest::addColumn<QString>("field");
        QTest::addColumn<bool>("emptyAck");
        const QList<QPair<QString, QString>> parameters = {
            {"iso", "lr1_iso"}, {"whiteBalance", "lr1_white_balance"}, {"imageSize", "lr1_image_size"},
        };
        for (const auto &parameter : parameters) {
            for (bool empty : {false, true}) {
                const QString row = parameter.first + (empty ? "-empty-set-ack" : "-target-value-report");
                QTest::newRow(qPrintable(row)) << parameter.first << parameter.second
                    << QString(parameter.first == "imageSize" ? "size" : "value") << empty;
            }
        }
    }

    void readTimeoutDoesNotPoisonLaterWrite()
    {
        QFETCH(QString, key);
        QFETCH(QString, command);
        QFETCH(QString, field);
        QFETCH(bool, emptyAck);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestCameraParameter(key)); // Offline automatic read.
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(!controller.responding());
        QVERIFY(controller.setCameraParameter(key, 2)); // Device comes online.
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value(field).toInt(), 2);
        const int completionCount = finished.count();
        auto oldRead = ack(command);
        oldRead["data"] = QJsonObject{{field, 1}};
        sendStream(box, controller, oldRead);
        QTRY_VERIFY(controller.responding());
        QVERIFY(controller.pending());
        QCOMPARE(finished.count(), completionCount);
        QVERIFY(!controller.cameraParameters().contains(key));
        oldRead["data"] = QJsonObject{{field, -1}};
        sendStream(box, controller, oldRead);
        QTest::qWait(20);
        QVERIFY(controller.pending());

        auto response = ack(command);
        if (!emptyAck) response["data"] = QJsonObject{{field, 2}};
        sendStream(box, controller, response);
        QTRY_VERIFY(!controller.pending());
        QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(controller.cameraParameters().value(key).toInt(), 2);
        QVERIFY(controller.lastError().isEmpty());
        QVERIFY(!box.hasPendingDatagrams());
    }

    void lateReadDoesNotExtendWriteDeadlineOrClearWriteUncertainty()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(controller.setCameraParameter("iso", 3));
        receiveStreamRequest(box);
        QTest::qWait(2700);
        auto oldRead = ack("lr1_iso");
        oldRead["data"] = QJsonObject{{"value", 1}};
        sendStream(box, controller, oldRead);
        QTRY_VERIFY(controller.responding());
        QVERIFY(controller.pending());
        // A late GET must not restart the original 3.5-second SET deadline.
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 1600);
        QVERIFY(!finished.last().at(1).toBool());
        QVERIFY(!controller.cameraParameters().contains("iso"));

        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        auto report = ack("lr1_iso");
        report["data"] = QJsonObject{{"value", 2}};
        sendStream(box, controller, report);
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 2);
        for (bool emptyAck : {false, true}) {
            QVERIFY(controller.setCameraParameter("iso", 3));
            receiveStreamRequest(box);
            auto response = ack("lr1_iso");
            if (!emptyAck) response["data"] = QJsonObject{{"value", 3}};
            sendStream(box, controller, response);
            QTRY_VERIFY(!controller.pending());
            QVERIFY(!finished.last().at(1).toBool());
            QVERIFY(!controller.cameraParameters().contains("iso"));
        }
    }

    void parameterReportCannotCompletePhotoCommand()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.takePhoto());
        receiveStreamRequest(box);
        auto report = ack("lr1_iso");
        report["data"] = QJsonObject{{"value", 4}};
        sendStream(box, controller, report);
        QTRY_VERIFY(controller.responding());
        QCOMPARE(controller.pendingCommand(), QString("lr1_take_photo"));
        QCOMPARE(controller.photoCount(), 0);
        QVERIFY(!controller.cameraParameters().contains("iso"));
        sendStream(box, controller, ack("lr1_take_photo"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.photoCount(), 1);
    }

    void invalidCameraParametersSendNothing()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        const QList<QPair<QString, QVariant>> invalid = {
            {"iso", -1}, {"iso", 35}, {"iso", 1600}, {"whiteBalance", 15}, {"focusMode", 5},
            {"photoMode", -1}, {"photoMode", 2}, {"photoMode", 0.5},
            {"photoMode", QString("1")}, {"photoMode", true},
            {"imageQuality", 0}, {"imageQuality", 5}, {"imageSize", 4}, {"triggerPhoto", 2},
            {"shootingDistance", 20}, // Removed parameter, including a previously valid value.
            {"distanceThreshold", 29}, {"distanceThreshold", 15001},
            {"shutterSpeed", -1}, {"shutterSpeed", 55}, {"shutterSpeed", 8000},
            {"aperture", -1}, {"aperture", 23}, {"aperture", 3.5}, {"focusValue", -1},
            {"iso", 2.5}, {"iso", QString("2")}, {"iso", true}, {"missing", 0},
            {"aperture", 2147483648.0}, {"focusValue", std::numeric_limits<double>::infinity()},
        };
        for (const auto &item : invalid) {
            QVERIFY2(!controller.setCameraParameter(item.first, item.second), qPrintable(item.first));
            QVERIFY(!controller.pending());
        }
        QVERIFY(!controller.requestCameraParameter("photoMode"));
        QVERIFY(!controller.requestCameraParameter("triggerPhoto"));
        QVERIFY(!controller.requestCameraParameter("shutterSpeed"));
        QVERIFY(!controller.requestCameraParameter("aperture"));
        QVERIFY(!controller.requestCameraParameter("missing"));
        QTest::qWait(30);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void cameraParameterFailuresKeepStateHonest()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter("iso", 7));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_iso"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 7);

        QVERIFY(controller.setCameraParameter("iso", 8));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_iso", 1));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("iso").toInt(), 7);
        QVERIFY(!finished.last().at(1).toBool());

        QVERIFY(controller.setCameraParameter("iso", 9));
        receiveStreamRequest(box);
        QVERIFY(controller.setRecording(false)); // Stop waits for camera ACK.
        QTRY_VERIFY_WITH_TIMEOUT(controller.pendingCommand() == QString("lr1_record"), 4500);
        QVERIFY(!controller.cameraParameters().contains("iso"));
        QCOMPARE(controller.pendingParameter(), QString());
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());

        QVERIFY(controller.setCameraParameter("iso", 10));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_iso")); // Could be the previous delayed setter.
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.cameraParameters().contains("iso"));
        QVERIFY(!finished.last().at(1).toBool());
    }

    void malformedParameterReadValuesAreNotConfirmed_data()
    {
        QTest::addColumn<QJsonValue>("value");
        QTest::newRow("missing") << QJsonValue(QJsonValue::Undefined);
        QTest::newRow("null") << QJsonValue();
        QTest::newRow("string") << QJsonValue(QString("2"));
        QTest::newRow("bool") << QJsonValue(true);
        QTest::newRow("fractional") << QJsonValue(2.5);
        QTest::newRow("negative") << QJsonValue(-1);
        QTest::newRow("integer-overflow") << QJsonValue(2147483648.0);
    }

    void ambiguousFocusWriteInvalidatesLaterRead()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter("focusValue", 1200));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(controller.requestCameraParameter("focusValue"));
        receiveStreamRequest(box);
        auto response = ack("lr1_focus_value_get");
        response["data"] = QJsonObject{{"value", 1300}};
        const auto frame = rawFrame(response);
        for (int offset = 0; offset < frame.size(); offset += 128) sendFragment(box, controller, frame.mid(offset, 128));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("focusValue").toInt(), 1300);
        QVERIFY(controller.setCameraParameter("focusValue", 1400));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_focus_value_set"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.cameraParameters().contains("focusValue"));
        QVERIFY(!controller.lastError().isEmpty());
    }

    void focusModeToggleUsesConfirmedSettingsAndRetriesTheSameTarget()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QCOMPARE(controller.focusMode(), 4);
        QVERIFY(!controller.cameraParameters().contains("focusMode"));
        QVERIFY(!controller.autoFocus());
        QVERIFY(!box.hasPendingDatagrams());
        const auto toggle = [&](int target) {
            QVERIFY(controller.toggleFocusMode());
            QCOMPARE(controller.pendingParameter(), QString("focusMode"));
            const auto request = receiveRequest(box);
            QCOMPARE(request.value("cmd").toString(), QString("lr1_focus_mode"));
            QCOMPARE(request.value("data").toObject(), QJsonObject({{"mode", target}}));
            QCOMPARE(request.value("target").toString(), QString("psdk"));
            QCOMPARE(request.value("source").toString(), QString("msdk"));
        };
        toggle(0);
        QCOMPARE(controller.focusMode(), 4);
        QVERIFY(!controller.cameraParameters().contains("focusMode"));
        send(box, controller, ack("lr1_focus_mode"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("focusMode", -1).toInt(), 0);
        QCOMPARE(controller.focusMode(), 0);

        toggle(4);
        QCOMPARE(controller.focusMode(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(!controller.cameraParameters().contains("focusMode"));
        QCOMPARE(controller.focusMode(), -1);
        QVERIFY(!controller.autoFocus());
        QVERIFY(!box.hasPendingDatagrams());
        toggle(4);
        auto stale = ack("lr1_focus_mode");
        stale["data"] = QJsonObject{{"mode", 0}};
        send(box, controller, stale);
        QTest::qWait(40);
        QVERIFY(controller.pending());
        send(box, controller, ack("lr1_focus_mode"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("focusMode").toInt(), 4);
        QCOMPARE(controller.focusMode(), 4);
        toggle(0);
        send(box, controller, ack("lr1_focus_mode", 1));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("focusMode").toInt(), 4);
        toggle(0);
        send(box, controller, ack("lr1_focus_mode"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.cameraParameters().value("focusMode", -1).toInt(), 0);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 8);
        QCOMPARE(controller.focusMode(), 4);
        QVERIFY(!controller.cameraParameters().contains("focusMode"));
        QVERIFY(!controller.autoFocus());
        QVERIFY(!box.hasPendingDatagrams());
    }

    void focusModeEchoResolvesTimedOutDifferentTarget()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.toggleFocusMode());
        QCOMPARE(receiveRequest(box).value("data").toObject(), QJsonObject({{"mode", 0}}));
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QCOMPARE(controller.focusMode(), -1);
        QVERIFY(controller.setCameraParameter("focusMode", 4));
        QCOMPARE(receiveRequest(box).value("data").toObject(), QJsonObject({{"mode", 4}}));
        auto response = ack("lr1_focus_mode");
        response["data"] = QJsonObject{{"mode", 0}};
        send(box, controller, response);
        QTest::qWait(40);
        QVERIFY(controller.pending());
        QCOMPARE(controller.focusMode(), -1);
        response["data"] = QJsonObject{{"mode", 4}};
        send(box, controller, response);
        QTRY_COMPARE(controller.focusMode(), 4);
        QCOMPARE(controller.cameraParameters().value("focusMode", -1).toInt(), 4);
        QVERIFY(!controller.pending());
    }

    void autofocusRespectsModesSelectedInSettings()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        for (int mode : {0, 1, 2, 3, 4}) {
            QVERIFY(controller.setCameraParameter("focusMode", mode));
            QCOMPARE(receiveRequest(box).value("cmd").toString(), QString("lr1_focus_mode"));
            send(box, controller, ack("lr1_focus_mode"));
            QTRY_VERIFY(!controller.pending());
            QCOMPARE(controller.focusMode(), mode);
            if (mode < 3) {
                QVERIFY(controller.autoFocus());
                QCOMPARE(receiveRequest(box).value("cmd").toString(), QString("lr1_focus"));
                send(box, controller, ack("lr1_focus"));
                QTRY_VERIFY(!controller.pending());
            } else {
                QVERIFY(!controller.autoFocus());
                QVERIFY(!box.hasPendingDatagrams());
            }
        }
        QVERIFY(controller.toggleFocusMode());
        QCOMPARE(receiveRequest(box).value("data").toObject(), QJsonObject({{"mode", 0}}));
    }

    void saveFocusValueUsesEmptyPayloadAndRequiresMatchingAck()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        completeParameterInitialization(box, controller);
        const auto before = controller.cameraParameters();
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        const QString command = "lr1_save_focus_value";
        for (int code : {1, 0}) {
            QVERIFY(controller.saveFocusValue());
            const auto request = receiveRequest(box);
            QCOMPARE(request.value("source").toString(), QString("msdk"));
            QCOMPARE(request.value("target").toString(), QString("psdk"));
            QCOMPARE(request.value("type").toString(), QString("req"));
            QCOMPARE(request.value("cmd").toString(), command);
            QCOMPARE(request.value("data"), QJsonValue(QJsonObject{}));
            QCOMPARE(rawFrame(request).size(), 110);
            QVERIFY(!controller.saveFocusValue());
            send(box, controller, ack("lr1_focus"));
            QTest::qWait(40);
            QVERIFY(controller.pending());
            QVERIFY(finished.isEmpty());
            send(box, controller, ack(command, code));
            QTRY_COMPARE(finished.count(), 1);
            const auto result = finished.takeFirst();
            QCOMPARE(result.at(0).toString(), command);
            QCOMPARE(result.at(1).toBool(), code == 0);
            QCOMPARE(controller.cameraParameters(), before);
            QVERIFY(!box.hasPendingDatagrams());
        }
    }

    void focusActionsAllowManualRetryAfterTimeout()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.toggleFocusMode());
        QCOMPARE(receiveRequest(box).value("data").toObject(), QJsonObject({{"mode", 0}}));
        send(box, controller, ack("lr1_focus_mode"));
        QTRY_COMPARE(controller.focusMode(), 0);
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        for (const QString &command : {QString("lr1_focus"), QString("lr1_save_focus_value")}) {
            const auto submit = [&]() { return command == "lr1_focus" ? controller.autoFocus() : controller.saveFocusValue(); };
            QVERIFY(submit());
            QCOMPARE(receiveRequest(box).value("cmd").toString(), command);
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 4500);
            QVERIFY(!finished.takeFirst().at(1).toBool());
            send(box, controller, ack(command));
            QTest::qWait(40);
            QVERIFY(finished.isEmpty());
            QVERIFY(!box.hasPendingDatagrams());
            QVERIFY(submit());
            QCOMPARE(receiveRequest(box).value("cmd").toString(), command);
            send(box, controller, ack(command));
            QTRY_COMPARE(finished.count(), 1);
            QVERIFY(finished.takeFirst().at(1).toBool());
        }
    }

    void focusModeAndAutofocusInvalidateRawPosition()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        for (bool changeMode : {true, false}) {
            QVERIFY(controller.setCameraParameter("focusValue", 1200));
            receiveStreamRequest(box);
            send(box, controller, ack("lr1_focus_value_set"));
            QTRY_VERIFY(!controller.pending());
            QVERIFY(controller.cameraParameters().contains("focusValue"));
            QVERIFY(changeMode ? controller.setCameraParameter("focusMode", 0) : controller.autoFocus());
            receiveStreamRequest(box);
            send(box, controller, ack(changeMode ? "lr1_focus_mode" : "lr1_focus"));
            QTRY_VERIFY(!controller.pending());
            QVERIFY(!controller.cameraParameters().contains("focusValue"));
        }
    }

    void uncertainFocusModeInvalidatesRawPosition()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter("focusValue", 1200));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_focus_value_set"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.cameraParameters().contains("focusValue"));

        QVERIFY(controller.setCameraParameter("focusMode", 0));
        receiveStreamRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(!controller.cameraParameters().contains("focusMode"));
        QVERIFY(!controller.cameraParameters().contains("focusValue"));

        // Even a later raw-position confirmation must be retired when another
        // mode request has an ambiguous ACK in the same endpoint session.
        QVERIFY(controller.setCameraParameter("focusValue", 1300));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_focus_value_set"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.cameraParameters().contains("focusValue"));
        QVERIFY(controller.setCameraParameter("focusMode", 1));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_focus_mode"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.cameraParameters().contains("focusMode"));
        QVERIFY(!controller.cameraParameters().contains("focusValue"));
        QCOMPARE(controller.focusMode(), -1);
        QVERIFY(!controller.autoFocus());
        QVERIFY(controller.setCameraParameter("focusMode", 1));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_focus_mode"));
        QTRY_COMPARE(controller.focusMode(), 1);
        QVERIFY(controller.lastError().isEmpty());
        QVERIFY(controller.toggleFocusMode());
        QCOMPARE(receiveRequest(box).value("data").toObject(), QJsonObject({{"mode", 0}}));
    }

    void malformedParameterReadValuesAreNotConfirmed()
    {
        QFETCH(QJsonValue, value);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        QSignalSpy finished(&controller, &RoukePayloadController::commandFinished);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.requestCameraParameter("iso"));
        receiveStreamRequest(box);
        auto response = ack("lr1_iso");
        response["data"] = QJsonObject{{"value", value}};
        const auto frame = rawFrame(response);
        for (int offset = 0; offset < frame.size(); offset += 128) sendFragment(box, controller, frame.mid(offset, 128));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.cameraParameters().contains("iso"));
        QVERIFY(!finished.last().at(1).toBool());
    }

    void responseExpiryRetainsLastConfirmedCameraParameters()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setCameraParameter("triggerPhoto", 0));
        receiveStreamRequest(box);
        send(box, controller, ack("lr1_trigger_photo"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.cameraParameters().contains("triggerPhoto"));
        QTRY_VERIFY_WITH_TIMEOUT(!controller.responding(), 11000);
        QCOMPARE(controller.cameraParameters().value("triggerPhoto").toInt(), 0);
    }

    void commandFragments_data()
    {
        QTest::addColumn<int>("frameLength");
        QTest::newRow("one-full-relay") << 128;
        QTest::newRow("one-byte-continuation") << 129;
        QTest::newRow("gimbal-speed-128-plus-27") << 155;
        QTest::newRow("exact-two-relays") << 256;
        QTest::newRow("three-relays") << 321;
    }

    void commandFragments()
    {
        QFETCH(int, frameLength);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 0);
        const QString command = frameLength == 155 ? QStringLiteral("gimbal_speed_ctrl")
                                                   : QStringLiteral("stream_fixture");
        QJsonObject data = frameLength == 155
            ? QJsonObject{{"yaw_speed", 350}, {"pitch_speed", 175}, {"roll_speed", 0}}
            : QJsonObject{{"padding", QString()}};
        QJsonObject request{{"source", "msdk"}, {"target", "psdk"}, {"type", "req"},
                            {"cmd", command}, {"code", 0}, {"msg", ""}, {"data", data}};
        if (frameLength != 155) {
            const int padding = frameLength - rawFrame(request).size();
            QVERIFY(padding >= 0);
            data["padding"] = QString(padding, QLatin1Char('x'));
            request["data"] = data;
        }
        const QByteArray expected = rawFrame(request);
        QCOMPARE(expected.size(), frameLength);
        QVERIFY(controller.sendCommand(command, data));
        const bool isSpeed = command == QStringLiteral("gimbal_speed_ctrl");
        QCOMPARE(controller.pending(), !isSpeed);
        if (!isSpeed) QVERIFY(!controller.saveFocusValue()); // Camera requests stay serialized.
        QByteArray received;
        const int packetCount = (frameLength + 127) / 128;
        for (int index = 0; index < packetCount; ++index) {
            mavlink_message_t message{};
            mavlink_vk_payload_data_relay_t relay{};
            QVERIFY(receiveRelay(box, &message, &relay));
            QCOMPARE(message.sysid, uint8_t(255));
            QCOMPARE(message.compid, uint8_t(MAV_COMP_ID_MISSIONPLANNER));
            QCOMPARE(message.seq, uint8_t(index));
            QCOMPARE(relay.payload_addr, uint16_t(0));
            QCOMPARE(relay.reserve, uint8_t(0));
            QCOMPARE(int(relay.data_len), qMin(128, frameLength - index * 128));
            for (int i = relay.data_len; i < 128; ++i) QCOMPARE(relay.data[i], uint8_t(0));
            received.append(reinterpret_cast<const char *>(relay.data), relay.data_len);
        }
        QCOMPARE(received, expected);
        QTest::qWait(30);
        QVERIFY(!box.hasPendingDatagrams()); // No empty final fragment or automatic retry.
        QCOMPARE(controller.pending(), !isSpeed);
        send(box, controller, ack(command), 0);
        QTRY_VERIFY(!controller.pending());
        QTRY_VERIFY(controller.responding());
    }

    void speedProtocolSteps_data()
    {
        QTest::addColumn<int>("input");
        QTest::addColumn<int>("wire");
        QTest::newRow("stop") << 0 << 0;
        QTest::newRow("first-step") << 35 << 35;
        QTest::newRow("first-step-upper-bound") << 69 << 35;
        QTest::newRow("second-step") << 70 << 70;
        QTest::newRow("second-step-upper-bound") << 104 << 70;
        QTest::newRow("third-step") << 105 << 105;
        QTest::newRow("below-maximum") << 524 << 490;
        QTest::newRow("maximum") << 525 << 525;
    }

    void speedProtocolSteps()
    {
        QFETCH(int, input);
        QFETCH(int, wire);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.sendGimbalSpeed(input, -input, input));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject(),
                 QJsonObject({{"yaw_speed", wire}, {"pitch_speed", -wire}, {"roll_speed", wire}}));
        // The generic command entry point uses the same signed quantization.
        QVERIFY(controller.sendCommand("gimbal_speed_ctrl",
                {{"yaw_speed", -input}, {"pitch_speed", input}, {"roll_speed", -input}}));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject(),
                 QJsonObject({{"yaw_speed", -wire}, {"pitch_speed", wire}, {"roll_speed", -wire}}));
        QVERIFY(!controller.pending());
    }

    void invalidSpeedNeverWritesOrClearsStopObligation_data()
    {
        QTest::addColumn<int>("invalid");
        QTest::newRow("old-yaw-default") << 10;
        QTest::newRow("old-pitch-default") << 5;
        QTest::newRow("positive-below-minimum") << 34;
        QTest::newRow("negative-below-minimum") << -34;
        QTest::newRow("positive-above-maximum") << 526;
        QTest::newRow("negative-above-maximum") << -526;
        QTest::newRow("integer-maximum") << std::numeric_limits<int>::max();
        QTest::newRow("integer-minimum") << std::numeric_limits<int>::min();
    }

    void invalidSpeedNeverWritesOrClearsStopObligation()
    {
        QFETCH(int, invalid);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.takePhoto());
        receiveStreamRequest(box);
        QVERIFY(controller.sendGimbalSpeed(350, -175));
        receiveStreamRequest(box);
        QVERIFY(!controller.sendGimbalSpeed(invalid, 0));
        QVERIFY(!controller.sendGimbalSpeed(0, invalid));
        QVERIFY(!controller.sendGimbalSpeed(0, 0, invalid));
        QVERIFY(!controller.sendCommand("gimbal_speed_ctrl",
                {{"yaw_speed", invalid}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        QVERIFY(!controller.sendCommand("gimbal_speed_ctrl",
                {{"yaw_speed", 0}, {"pitch_speed", invalid}, {"roll_speed", 0}}));
        QVERIFY(!controller.sendCommand("gimbal_speed_ctrl",
                {{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", invalid}}));
        QVERIFY(!controller.lastError().isEmpty());
        QCOMPARE(controller.pendingCommand(), QString("lr1_take_photo"));
        QTest::qWait(30);
        QVERIFY(!box.hasPendingDatagrams());
        // Rejecting invalid input must not lose the obligation to stop a prior
        // successful nonzero command before centering.
        QVERIFY(controller.centerGimbal());
        QCOMPARE(receiveStreamRequest(box).value("data").toObject(),
                 QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("gimbal_center"));
        QCOMPARE(controller.pendingCommand(), QString("lr1_take_photo"));
    }

    void speedAckLevelsDoNotReplaceWireTargetsOrCameraPending()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy rejected(&controller, &RoukePayloadController::gimbalControlError);
        QSignalSpy state(&controller, &RoukePayloadController::stateChanged);
        QVERIFY(controller.takePhoto());
        receiveStreamRequest(box);
        for (const int level : {1, 5, 10, 15}) {
            QVERIFY(controller.sendGimbalSpeed(level * 35, -level * 35, level * 35));
            QCOMPARE(receiveStreamRequest(box).value("data").toObject(),
                     QJsonObject({{"yaw_speed", level * 35}, {"pitch_speed", -level * 35}, {"roll_speed", level * 35}}));
            auto response = ack("gimbal_speed_ctrl");
            response["data"] = QJsonObject{{"yaw_speed", level}, {"pitch_speed", -level}, {"roll_speed", level}};
            state.clear();
            sendStream(box, controller, response);
            QTRY_VERIFY(!state.isEmpty());
            QVERIFY(controller.responding());
            QCOMPARE(rejected.size(), 0);
            QCOMPARE(controller.pendingCommand(), QString("lr1_take_photo"));
            QVERIFY(controller.lastError().isEmpty());
            QVERIFY(!box.hasPendingDatagrams()); // ACK values never become a new speed command.
        }
        QVERIFY(controller.sendGimbalSpeed(0, 0));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject(),
                 QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        send(box, controller, ack("lr1_take_photo"));
        QTRY_COMPARE(controller.photoCount(), 1);
    }

    void rollFieldRequiresAnIntegerAndPreservesStopObligation_data()
    {
        QTest::addColumn<QJsonValue>("roll");
        QTest::newRow("fractional-positive") << QJsonValue(35.5);
        QTest::newRow("fractional-negative") << QJsonValue(-35.5);
        QTest::newRow("string") << QJsonValue(QStringLiteral("350"));
        QTest::newRow("boolean") << QJsonValue(true);
        QTest::newRow("null") << QJsonValue(QJsonValue::Null);
        QTest::newRow("object") << QJsonValue(QJsonObject{});
        QTest::newRow("overflow") << QJsonValue(2147483648.0);
    }

    void rollFieldRequiresAnIntegerAndPreservesStopObligation()
    {
        QFETCH(QJsonValue, roll);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.sendGimbalSpeed(0, 0, 350));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject(),
                 QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 350}}));
        QVERIFY(!controller.sendCommand("gimbal_speed_ctrl",
                {{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", roll}}));
        QTest::qWait(30);
        QVERIFY(!box.hasPendingDatagrams());
        // A malformed request cannot erase roll-only motion ownership.
        QVERIFY(controller.centerGimbal());
        auto request = receiveStreamRequest(box);
        QCOMPARE(request.value("cmd").toString(), QString("gimbal_speed_ctrl"));
        QCOMPARE(request.value("data").toObject(),
                 QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("gimbal_center"));
    }

    void rollOnlyStopPreservesCameraPending()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.takePhoto());
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_take_photo"));
        QVERIFY(controller.sendGimbalSpeed(0, 0, -350));
        QCOMPARE(receiveStreamRequest(box).value("data").toObject(),
                 QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", -350}}));
        // Zero velocity holds the current roll position; it never centers.
        QVERIFY(controller.sendGimbalSpeed(0, 0, 0));
        const auto stopped = receiveStreamRequest(box);
        QCOMPARE(stopped.value("cmd").toString(), QString("gimbal_speed_ctrl"));
        QCOMPARE(stopped.value("data").toObject(),
                 QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        QVERIFY(!controller.gimbalCenterPending());
        QCOMPARE(controller.pendingCommand(), QString("lr1_take_photo"));
        sendStream(box, controller, ack("lr1_take_photo"));
        QTRY_COMPARE(controller.photoCount(), 1);
    }

    void rollOnlyEndpointChangeAndDisableStopOldPeer()
    {
        QUdpSocket first, second;
        QVERIFY(first.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(second.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", first.localPort(), 0, 7);
        QVERIFY(controller.sendGimbalSpeed(0, 0, 350));
        receiveStreamRequest(first);
        controller.setConfiguration(true, "127.0.0.1", second.localPort(), 0, 7);
        const auto stopped = receiveStreamRequest(first);
        QCOMPARE(stopped.value("cmd").toString(), QString("gimbal_speed_ctrl"));
        QCOMPARE(stopped.value("data").toObject(),
                 QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        QVERIFY(!second.hasPendingDatagrams());
        QVERIFY(controller.sendGimbalSpeed(0, 0, -350));
        receiveStreamRequest(second);
        controller.setConfiguration(false, "127.0.0.1", second.localPort(), 0, 7);
        QCOMPARE(receiveStreamRequest(second).value("data").toObject(),
                 QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        QVERIFY(!controller.sendGimbalSpeed(0, 0, 350));
        QTest::qWait(30);
        QVERIFY(!first.hasPendingDatagrams());
        QVERIFY(!second.hasPendingDatagrams());
    }

    void speedAndStopBypassCameraPendingWithoutInterleaving()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.takePhoto());
        QVERIFY(controller.sendGimbalSpeed(350, -175));
        QVERIFY(controller.sendGimbalSpeed(0, 0));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("lr1_take_photo"));
        auto speed = receiveStreamRequest(box);
        QCOMPARE(speed.value("cmd").toString(), QString("gimbal_speed_ctrl"));
        QCOMPARE(speed.value("data").toObject(), QJsonObject({{"yaw_speed", 350}, {"pitch_speed", -175}, {"roll_speed", 0}}));
        speed = receiveStreamRequest(box);
        QCOMPARE(speed.value("data").toObject(), QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        QCOMPARE(controller.pendingCommand(), QString("lr1_take_photo"));
        send(box, controller, ack("gimbal_speed_ctrl"));
        QTRY_VERIFY(controller.responding());
        QVERIFY(controller.pending());
        QCOMPARE(controller.photoCount(), 0);
        send(box, controller, ack("lr1_take_photo"));
        QTRY_COMPARE(controller.photoCount(), 1);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void speedAndCenterPreservePartialCameraAck()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.takePhoto());
        receiveRequest(box);
        auto response = ack("lr1_take_photo");
        response["msg"] = QString(80, QLatin1Char('x'));
        const QByteArray frame = rawFrame(response);
        sendFragment(box, controller, frame.left(128));
        QTest::qWait(30);
        QVERIFY(controller.sendGimbalSpeed(350, 175));
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("gimbal_speed_ctrl"));
        QVERIFY(controller.centerGimbal());
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("yaw_speed").toInt(-1), 0);
        QCOMPARE(receiveRequest(box).value("cmd").toString(), QString("gimbal_center"));
        QVERIFY(controller.gimbalCenterPending());
        sendFragment(box, controller, frame.mid(128));
        QTRY_COMPARE(controller.photoCount(), 1);
        QVERIFY(controller.gimbalCenterPending());
        send(box, controller, ack("gimbal_center"));
        QTRY_VERIFY(!controller.gimbalCenterPending());
    }

    void cameraPreservesPartialCenterAckAndCenterIsIndependent()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy completed(&controller, &RoukePayloadController::gimbalCenterFinished);
        QVERIFY(controller.centerGimbal());
        QCOMPARE(receiveRequest(box).value("cmd").toString(), QString("gimbal_center"));
        QVERIFY(!controller.pending());
        QVERIFY(!controller.centerGimbal());
        QVERIFY(!box.hasPendingDatagrams());
        auto response = ack("gimbal_center");
        response["msg"] = QString(80, QLatin1Char('x'));
        const QByteArray frame = rawFrame(response);
        sendFragment(box, controller, frame.left(128));
        QTest::qWait(30);
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        sendFragment(box, controller, frame.mid(128));
        QTRY_COMPARE(completed.count(), 1);
        QVERIFY(completed.at(0).at(0).toBool());
        QVERIFY(controller.pending());
        QVERIFY(!controller.recordingKnown());
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recordingKnown());
        QVERIFY(controller.recording());
    }

    void repeatedSpeedRejectionSignalsOnceAndPreservesCameraError()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy rejected(&controller, &RoukePayloadController::gimbalControlError);
        QVERIFY(controller.takePhoto());
        receiveRequest(box);
        auto photoResponse = ack("lr1_take_photo", 1);
        photoResponse["msg"] = "camera storage full";
        send(box, controller, photoResponse);
        QTRY_VERIFY(!controller.pending());
        const QString cameraError = controller.lastError();
        QVERIFY(controller.sendGimbalSpeed(350, 175));
        receiveStreamRequest(box);
        connect(&controller, &RoukePayloadController::gimbalControlError, &controller, [&controller]() {
            QVERIFY(controller.sendGimbalSpeed(0, 0));
        });
        send(box, controller, ack("gimbal_speed_ctrl", 1));
        QTRY_COMPARE(rejected.count(), 1);
        QCOMPARE(receiveStreamRequest(box).value("data").toObject().value("yaw_speed").toInt(-1), 0);
        send(box, controller, ack("gimbal_speed_ctrl", 1));
        send(box, controller, ack("gimbal_speed_ctrl"));
        QTest::qWait(30);
        QCOMPARE(rejected.count(), 1);
        QCOMPARE(controller.lastError(), cameraError);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void centerAckAfterTimeoutConfirmsReceiptAndPreservesCameraState()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy completed(&controller, &RoukePayloadController::gimbalCenterFinished);
        QCOMPARE(controller.gimbalCenterStatus(), QString("idle"));
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recordingKnown());
        QVERIFY(controller.centerGimbal());
        QCOMPARE(controller.gimbalCenterStatus(), QString("pending"));
        receiveRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gimbalCenterPending(), 4500);
        QCOMPARE(completed.count(), 1);
        QVERIFY(!completed.at(0).at(0).toBool());
        QCOMPARE(controller.gimbalCenterStatus(), QString("timeout"));
        QVERIFY(controller.lastError().isEmpty());
        QVERIFY(controller.recordingKnown());
        QVERIFY(controller.recording());
        QVERIFY(!box.hasPendingDatagrams());
        QVERIFY(controller.centerGimbal());
        receiveRequest(box);
        send(box, controller, ack("gimbal_center"));
        QTRY_COMPARE(completed.count(), 2);
        QVERIFY(completed.at(1).at(0).toBool());
        QCOMPARE(controller.gimbalCenterStatus(), QString("success"));
        QVERIFY(controller.lastError().isEmpty());
        QVERIFY(controller.recordingKnown());
        QVERIFY(controller.recording());
        // The confirmation belongs to this endpoint's communication state.
        QTRY_VERIFY_WITH_TIMEOUT(!controller.responding(), 11500);
        QCOMPARE(controller.gimbalCenterStatus(), QString("idle"));
    }

    void lateCenterAckUpdatesReceiptWithoutCompletingActionTwice()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy completed(&controller, &RoukePayloadController::gimbalCenterFinished);
        QVERIFY(controller.centerGimbal());
        receiveRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gimbalCenterPending(), 4500);
        QCOMPARE(controller.gimbalCenterStatus(), QString("timeout"));
        QCOMPARE(completed.size(), 1);
        QVERIFY(!completed.first().first().toBool());
        send(box, controller, ack("gimbal_center"));
        QTRY_COMPARE(controller.gimbalCenterStatus(), QString("success"));
        QCOMPARE(completed.size(), 1);
        QVERIFY(controller.lastError().isEmpty());
        QVERIFY(!box.hasPendingDatagrams()); // No new command was needed.
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 7);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        send(box, controller, ack("gimbal_center"));
        QTRY_VERIFY(controller.responding());
        QCOMPARE(controller.gimbalCenterStatus(), QString("idle"));
        QCOMPARE(completed.size(), 1);
    }

    void centerStatusReportsAckRejectionAndResetsOnEndpointChange()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy completed(&controller, &RoukePayloadController::gimbalCenterFinished);
        QVERIFY(controller.centerGimbal());
        receiveRequest(box);
        auto rejection = ack("gimbal_center", 1);
        rejection["msg"] = "device rejected center";
        send(box, controller, rejection);
        QTRY_COMPARE(completed.size(), 1);
        QVERIFY(!completed.first().first().toBool());
        QCOMPARE(controller.gimbalCenterStatus(), QString("failed"));
        QVERIFY(controller.lastError().isEmpty());
        QVERIFY(controller.centerGimbal());
        receiveRequest(box);
        send(box, controller, ack("gimbal_center"));
        QTRY_COMPARE(completed.size(), 2);
        QVERIFY(completed.last().first().toBool());
        QCOMPARE(controller.gimbalCenterStatus(), QString("success"));
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 7);
        QCOMPARE(controller.gimbalCenterStatus(), QString("idle"));
        QVERIFY(!controller.centerGimbal());
        QCOMPARE(controller.gimbalCenterStatus(), QString("failed"));
        QCOMPARE(completed.size(), 2); // A failed write is never an ACK.
    }

    void duplicateCenterAckCannotCompleteReentrantNewRequest()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy completed(&controller, &RoukePayloadController::gimbalCenterFinished);
        QVERIFY(controller.centerGimbal());
        receiveRequest(box);
        connect(&controller, &RoukePayloadController::gimbalCenterFinished, &controller, [&controller](bool success) {
            if (success) QVERIFY(controller.centerGimbal());
        });
        const QByteArray bytes = messageBytes(ack("gimbal_center"));
        box.writeDatagram(bytes + bytes, QHostAddress::LocalHost, controller.boundPort());
        QTRY_COMPARE(completed.count(), 1);
        QVERIFY(controller.gimbalCenterPending());
        QCOMPARE(controller.gimbalCenterStatus(), QString("pending"));
        receiveRequest(box);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void unsolicitedCenterAckPublishesLivenessWithoutCompletingReentrantRequest()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QSignalSpy state(&controller, &RoukePayloadController::stateChanged);
        QSignalSpy finished(&controller, &RoukePayloadController::gimbalCenterFinished);
        bool requested = false;
        bool submitted = false;
        connect(&controller, &RoukePayloadController::stateChanged, &controller, [&]() {
            if (controller.responding() && !requested) {
                requested = true; // centerGimbal itself emits stateChanged.
                submitted = controller.centerGimbal();
            }
        });
        // A valid unsolicited ACK proves endpoint liveness. Publishing that
        // state may synchronously start a new request, which this ACK cannot own.
        send(box, controller, ack("gimbal_center"));
        QTRY_VERIFY(controller.responding());
        QVERIFY(!state.isEmpty());
        QVERIFY(requested);
        QVERIFY(submitted);
        QVERIFY(controller.gimbalCenterPending());
        QCOMPARE(controller.gimbalCenterStatus(), QString("pending"));
        QCOMPARE(finished.size(), 0);
        QCOMPARE(receiveStreamRequest(box).value("cmd").toString(), QString("gimbal_center"));
        send(box, controller, ack("gimbal_center"));
        QTRY_VERIFY(!controller.gimbalCenterPending());
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), true);
    }

    void staleCenterAckPublishesLivenessWithoutCompletingCurrentRequest()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        const QByteArray frame = rawFrame(ack("gimbal_center"));
        sendFragment(box, controller, frame.left(20));
        QTest::qWait(30); // Stamp the inner frame with the pre-request serial.
        QVERIFY(!controller.responding());
        QVERIFY(controller.centerGimbal());
        receiveStreamRequest(box);
        QSignalSpy state(&controller, &RoukePayloadController::stateChanged);
        QSignalSpy finished(&controller, &RoukePayloadController::gimbalCenterFinished);
        sendFragment(box, controller, frame.mid(20));
        QTRY_VERIFY(controller.responding());
        QCOMPARE(state.size(), 1);
        QVERIFY(controller.gimbalCenterPending());
        QCOMPARE(finished.size(), 0);
        send(box, controller, ack("gimbal_center"));
        QTRY_VERIFY(!controller.gimbalCenterPending());
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), true);
    }

    void endpointChangeStopsOldPeerAndCancelsCenter()
    {
        QUdpSocket first, second;
        QVERIFY(first.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(second.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", first.localPort(), 0, 7);
        QVERIFY(controller.sendGimbalSpeed(350, -175));
        receiveStreamRequest(first);
        controller.setConfiguration(true, "127.0.0.1", second.localPort(), 0, 7);
        QCOMPARE(receiveStreamRequest(first).value("data").toObject(), QJsonObject({{"yaw_speed", 0}, {"pitch_speed", 0}, {"roll_speed", 0}}));
        QVERIFY(!second.hasPendingDatagrams());
        QVERIFY(controller.centerGimbal());
        receiveRequest(second);
        QSignalSpy completed(&controller, &RoukePayloadController::gimbalCenterFinished);
        controller.setConfiguration(false, "127.0.0.1", second.localPort(), 0, 7);
        QCOMPARE(completed.count(), 1);
        QVERIFY(!completed.at(0).at(0).toBool());
        QVERIFY(!controller.gimbalCenterPending());
        QCOMPARE(controller.gimbalCenterStatus(), QString("idle"));
        QVERIFY(!controller.sendGimbalSpeed(35, 35));
    }

    void fragmentedUtf8AckWaitsForOneByteTail()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.takePhoto());
        receiveRequest(box);
        auto response = ack("lr1_take_photo", 1);
        const QString chinese = QString::fromUtf8("\xe6\xb5\x8b\xe8\xaf\x95\xe5\x9b\x9e\xe6\x89\xa7");
        response["msg"] = chinese;
        response["msg"] = chinese + QString(257 - rawFrame(response).size(), QLatin1Char('x'));
        const QByteArray frame = rawFrame(response);
        QCOMPARE(frame.size(), 257);
        const int utf8Split = frame.indexOf(chinese.toUtf8()) + 1;
        QVERIFY(utf8Split > 1 && utf8Split < 128);
        // End the first fragment inside a Chinese UTF-8 character.
        sendFragment(box, controller, frame.left(utf8Split));
        int offset = utf8Split;
        int sequence = 1;
        while (offset < frame.size() - 1) {
            const int count = qMin(128, frame.size() - 1 - offset);
            sendFragment(box, controller, frame.mid(offset, count), 7, 42, 77, sequence++);
            offset += count;
        }
        QTest::qWait(40);
        QVERIFY(controller.pending());
        QVERIFY(!controller.responding());
        sendFragment(box, controller, frame.right(1), 7, 42, 77, sequence);
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.lastError(), response.value("msg").toString());
        QCOMPARE(controller.photoCount(), 0);
        QVERIFY(controller.responding());
    }

    void oversizedJsonFailsBeforeAnyDatagramIsWritten()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 0);
        QVERIFY(!controller.sendCommand("stream_fixture", {{"padding", QString(65535, QLatin1Char('x'))}}));
        QVERIFY(!controller.pending());
        QVERIFY(!controller.lastError().isEmpty());
        QTest::qWait(30);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void responseStreamsAreIsolated_data()
    {
        QTest::addColumn<int>("address");
        QTest::addColumn<int>("system");
        QTest::addColumn<int>("component");
        QTest::newRow("different-address") << 8 << 42 << 77;
        QTest::newRow("different-system") << 7 << 43 << 77;
        QTest::newRow("different-component") << 7 << 42 << 78;
    }

    void responseStreamsAreIsolated()
    {
        QFETCH(int, address);
        QFETCH(int, system);
        QFETCH(int, component);
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.takePhoto());
        receiveRequest(box);
        auto response = ack("lr1_take_photo");
        response["msg"] = QString(80, QLatin1Char('x'));
        const QByteArray frame = rawFrame(response);
        QVERIFY(frame.size() > 128 && frame.size() <= 256);
        sendFragment(box, controller, frame.left(128));
        sendFragment(box, controller, frame.mid(128), address, system, component, 1);
        QTest::qWait(40);
        QVERIFY(controller.pending());
        QCOMPARE(controller.photoCount(), 0);
        sendFragment(box, controller, frame.mid(128), 7, 42, 77, 1);
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.photoCount(), 1);
    }

    void lostAndMalformedFragmentsResynchronizeAtNextFrame()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.takePhoto());
        receiveRequest(box);
        auto response = ack("lr1_take_photo");
        response["msg"] = QString(220, QLatin1Char('x'));
        const QByteArray frame = rawFrame(response);
        QVERIFY(frame.size() > 256 && frame.size() <= 384);
        sendFragment(box, controller, frame.left(128));
        sendFragment(box, controller, frame.mid(256), 7, 42, 77, 2); // Lost middle.
        auto malformed = rawFrame(ack("lr1_take_photo"));
        malformed[malformed.size() - 1] = char(0);
        sendFragment(box, controller, malformed, 7, 42, 77, 3);
        QTest::qWait(40);
        QVERIFY(controller.pending());
        QVERIFY(!controller.responding());
        sendFragment(box, controller, frame.left(128), 7, 42, 77, 4);
        sendFragment(box, controller, frame.mid(128, 128), 7, 42, 77, 5);
        sendFragment(box, controller, frame.mid(256), 7, 42, 77, 6);
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.photoCount(), 1);
    }

    void partialResponseExpiresAndConfigurationChangeClearsIt()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        const QByteArray frame = rawFrame(ack("lr1_take_photo"));
        sendFragment(box, controller, frame.left(50));
        QTest::qWait(3650); // No command is pending, so its ACK timeout cannot mask expiry.
        sendFragment(box, controller, frame.mid(50), 7, 42, 77, 1);
        QTest::qWait(40);
        QVERIFY(!controller.responding());
        send(box, controller, ack("lr1_take_photo"));
        QTRY_VERIFY(controller.responding());
        QCOMPARE(controller.photoCount(), 0); // An unsolicited ACK is not a photo result.

        sendFragment(box, controller, frame.left(50));
        QTest::qWait(30);
        controller.setConfiguration(false, "127.0.0.1", box.localPort(), 0, 7);
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        sendFragment(box, controller, frame.mid(50), 7, 42, 77, 1);
        QTest::qWait(40);
        QVERIFY(!controller.responding());
        send(box, controller, ack("lr1_take_photo"));
        QTRY_VERIFY(controller.responding());
        QCOMPARE(controller.photoCount(), 0);
    }

    void duplicateAckInOneDatagramCannotConfirmNewlyQueuedStop()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        QVERIFY(controller.setRecording(false));
        const QByteArray packet = messageBytes(ack("lr1_record"));
        const QByteArray datagram = packet + packet;
        QCOMPARE(box.writeDatagram(datagram, QHostAddress::LocalHost, controller.boundPort()), qint64(datagram.size()));
        QTRY_VERIFY(controller.recording());
        QTest::qWait(30);
        QVERIFY(controller.pending());
        QVERIFY(!controller.recordingStopQueued());
        QCOMPARE(receiveRequest(box).value("data").toObject().value("action").toInt(), 1);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.recording());
        QVERIFY(controller.recordingKnown());
    }

    void partialDuplicateAckCannotCarryOverIntoQueuedStop()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        QVERIFY(controller.setRecording(false));
        const QByteArray frame = rawFrame(ack("lr1_record"));
        const int prefixSize = 128 - frame.size();
        QVERIFY(prefixSize > 4 && prefixSize < frame.size());
        // One relay contains a complete START ACK and the beginning of its
        // duplicate. Processing START immediately sends the queued STOP.
        sendFragment(box, controller, frame + frame.left(prefixSize));
        QTRY_VERIFY(controller.recording());
        QCOMPARE(receiveRequest(box).value("data").toObject().value("action").toInt(), 1);
        sendFragment(box, controller, frame.mid(prefixSize), 7, 42, 77, 1);
        QTest::qWait(40);
        QVERIFY(controller.pending());
        QVERIFY(controller.recording());
        sendFragment(box, controller, frame, 7, 42, 77, 2);
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.recording());
        QVERIFY(controller.recordingKnown());
    }

    void noAddressCannotSendAndDiscoveryDoesNotAuthorize()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, -1);
        QVERIFY(!controller.available());
        QVERIFY(!controller.takePhoto());
        QVERIFY(!box.hasPendingDatagrams());
        send(box, controller, ack("lr1_take_photo"), 7);
        QTRY_COMPARE(controller.discoveredPayloadAddress(), 7);
        QVERIFY(!controller.available());
        QVERIFY(!controller.responding());
        QCOMPARE(controller.photoCount(), 0);
    }

    void photoRequiresMatchingAddressRouteAndCommand()
    {
        QUdpSocket box, stranger;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(stranger.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.available());
        QVERIFY(controller.takePhoto());
        QCOMPARE(receiveRequest(box).value("cmd").toString(), QString("lr1_take_photo"));
        QVERIFY(controller.pending());
        QCOMPARE(controller.photoCount(), 0);
        QVERIFY(!controller.saveFocusValue()); // Serialized until ACK or timeout.
        send(stranger, controller, ack("lr1_take_photo"));
        send(box, controller, ack("lr1_take_photo"), 8);
        auto wrongRoute = ack("lr1_take_photo");
        wrongRoute["source"] = "osdk";
        send(box, controller, wrongRoute);
        wrongRoute["source"] = "psdk";
        wrongRoute["target"] = "osdk";
        send(box, controller, wrongRoute);
        send(box, controller, ack("lr1_focus"));
        QTest::qWait(60);
        QVERIFY(controller.pending());
        QCOMPARE(controller.photoCount(), 0);
        send(box, controller, ack("lr1_take_photo"));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.photoCount(), 1);
        QVERIFY(controller.responding());
        send(box, controller, ack("lr1_take_photo"));
        QTest::qWait(30);
        QCOMPARE(controller.photoCount(), 1); // Duplicate unsolicited ACK is inert.
    }

    void recordingOnlyBecomesKnownOnSuccessAndStopWorksFromUnknown()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        QCOMPARE(receiveRequest(box).value("data").toObject().value("action").toInt(), 0);
        QVERIFY(!controller.recordingKnown());
        send(box, controller, ack("lr1_record", 1));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.recordingKnown());
        QVERIFY(!controller.lastError().isEmpty());
        QVERIFY(controller.setRecording(false));
        QCOMPARE(receiveRequest(box).value("data").toObject().value("action").toInt(), 1);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recordingKnown());
        QVERIFY(!controller.recording());
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recording());
        QVERIFY(controller.recordingKnown());
    }

    void timeoutClearsStateWithoutRetryAndLateAckIsIgnored()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recordingKnown());
        QVERIFY(controller.setRecording(false));
        receiveRequest(box);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(!controller.recordingKnown());
        QVERIFY(!controller.lastError().isEmpty());
        QVERIFY(!box.hasPendingDatagrams());
        send(box, controller, ack("lr1_record"));
        QTest::qWait(30);
        QVERIFY(!controller.recordingKnown());
    }

    void explicitStopWaitsForStartAckAndIsClearedByEndpointChange()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        QVERIFY(controller.setRecording(false));
        QVERIFY(controller.recordingStopQueued());
        QVERIFY(!box.hasPendingDatagrams());
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(controller.recording());
        QVERIFY(controller.pending());
        QVERIFY(!controller.recordingStopQueued());
        QCOMPARE(receiveRequest(box).value("data").toObject().value("action").toInt(), 1);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.recordingKnown());
        QVERIFY(!controller.recording());
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        QVERIFY(controller.setRecording(false));
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 8);
        QVERIFY(!controller.pending());
        QVERIFY(!controller.recordingStopQueued());
        send(box, controller, ack("lr1_record"));
        QTest::qWait(30);
        QVERIFY(!box.hasPendingDatagrams());
    }

    void switchingViewRetriesOnlyTheUnconfirmedTarget()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        const auto expectTarget = [&](int target) {
            const auto request = receiveRequest(box);
            QCOMPARE(request.value("cmd").toString(), QString("lr1_switch_view"));
            QCOMPARE(request.value("data").toObject().value("view_type").toInt(), target);
        };

        QVERIFY(controller.switchView());
        expectTarget(4);
        QVERIFY(!controller.viewKnown());
        send(box, controller, ack("lr1_switch_view"));
        QTRY_VERIFY(controller.viewKnown());
        QCOMPARE(controller.viewType(), 4);

        QVERIFY(controller.switchView());
        expectTarget(5);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pending(), 4500);
        QVERIFY(!controller.viewKnown());
        QCOMPARE(controller.viewType(), 4);
        QVERIFY(!box.hasPendingDatagrams());

        QVERIFY(controller.switchView());
        expectTarget(5);
        auto wrongView = ack("lr1_switch_view");
        wrongView["data"] = QJsonObject{{"view_type", 4}};
        send(box, controller, wrongView);
        QTest::qWait(40);
        QVERIFY(controller.pending());
        QVERIFY(!controller.viewKnown());
        send(box, controller, ack("lr1_switch_view"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(controller.viewKnown());
        QCOMPARE(controller.viewType(), 5);
        QVERIFY(controller.switchView());
        expectTarget(4);
        send(box, controller, ack("lr1_switch_view", 1));
        QTRY_VERIFY(!controller.pending());
        QCOMPARE(controller.viewType(), 5);
        QVERIFY(controller.switchView());
        expectTarget(4);
        send(box, controller, ack("lr1_switch_view"));
        QTRY_COMPARE(controller.viewType(), 4);
    }

    void endpointChangeAndDisableRetirePendingAcknowledgements()
    {
        QUdpSocket first, second;
        QVERIFY(first.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        QVERIFY(second.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", first.localPort(), 0, 7);
        QVERIFY(controller.setView(5));
        receiveRequest(first);
        controller.setConfiguration(true, "127.0.0.1", second.localPort(), 0, 7);
        QVERIFY(!controller.pending());
        QVERIFY(!controller.viewKnown());
        send(first, controller, ack("lr1_switch_view"));
        QTest::qWait(30);
        QVERIFY(!controller.viewKnown());
        QVERIFY(controller.setView(4));
        const auto command = receiveRequest(second);
        QCOMPARE(command.value("data").toObject().value("view_type").toInt(), 4);
        send(second, controller, ack("lr1_switch_view"));
        QTRY_VERIFY(controller.viewKnown());
        QCOMPARE(controller.viewType(), 4);
        QVERIFY(!controller.setView(0));
        controller.setConfiguration(false, "127.0.0.1", second.localPort(), 0, 7);
        QVERIFY(!controller.available());
        QVERIFY(!controller.viewKnown());
        QVERIFY(!controller.centerGimbal());
    }

    void lateStartAckCannotConfirmQueuedStopAfterTimeout()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.setRecording(true));
        receiveRequest(box);
        QVERIFY(controller.setRecording(false));
        QVERIFY(controller.recordingStopQueued());
        QTRY_VERIFY_WITH_TIMEOUT(!controller.recordingStopQueued(), 4500);
        QVERIFY(controller.pending());
        QCOMPARE(receiveRequest(box).value("data").toObject().value("action").toInt(), 1);
        // This ACK could be the delayed START. It must never confirm STOP.
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.recordingKnown());
        QVERIFY(!controller.lastError().isEmpty());
        QVERIFY(controller.setRecording(false));
        receiveRequest(box);
        send(box, controller, ack("lr1_record"));
        QTRY_VERIFY(!controller.pending());
        QVERIFY(!controller.recordingKnown()); // Conservative for this endpoint session.
    }

    void corruptTruncatedAndOversizedPacketsCannotCompleteCommand()
    {
        QUdpSocket box;
        QVERIFY(box.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", box.localPort(), 0, 7);
        QVERIFY(controller.saveFocusValue());
        receiveRequest(box);
        auto bytes = messageBytes(ack("lr1_save_focus_value"));
        bytes[bytes.size() - 1] = bytes.at(bytes.size() - 1) ^ 1;
        box.writeDatagram(bytes, QHostAddress::LocalHost, controller.boundPort());
        send(box, controller, ack("lr1_save_focus_value"), 7, 129);
        bytes = messageBytes(ack("lr1_save_focus_value"));
        box.writeDatagram(bytes.left(12), QHostAddress::LocalHost, controller.boundPort());
        box.writeDatagram(bytes.mid(12), QHostAddress::LocalHost, controller.boundPort());
        QTest::qWait(50);
        QVERIFY(controller.pending());
        QVERIFY(!controller.responding());
        send(box, controller, ack("lr1_save_focus_value"));
        QTRY_VERIFY(!controller.pending());
    }

    void bindFailureAndInvalidEndpointAreVisible()
    {
        QUdpSocket occupied;
        QVERIFY(occupied.bind(QHostAddress::AnyIPv4, quint16(0), QUdpSocket::DontShareAddress));
        RoukePayloadController controller;
        controller.setConfiguration(true, "127.0.0.1", 8888, occupied.localPort(), 7);
        QVERIFY(!controller.available());
        QVERIFY(!controller.lastError().isEmpty());
        controller.setConfiguration(true, "invalid", 8888, 0, 7);
        QVERIFY(!controller.available());
        QVERIFY(!controller.lastError().isEmpty());
    }
};

QTEST_GUILESS_MAIN(RoukePayloadControllerTest)
#include "RoukePayloadControllerTest.moc"
