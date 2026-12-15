#include "RoukeGimbalController.h"
#include "RoukePayloadController.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLoggingCategory>
#include <QtNetwork/QNetworkDatagram>
#include <QtTest/QTest>
#include <cstring>
#include <memory>

namespace {
class GimbalTraceCapture {
public:
    GimbalTraceCapture()
    {
        current = this;
        previous = qInstallMessageHandler(handleMessage);
        QLoggingCategory::setFilterRules("gcs.custom.gimbal.rouke.channels.debug=true");
    }
    ~GimbalTraceCapture()
    {
        QLoggingCategory::setFilterRules({});
        qInstallMessageHandler(previous);
        current = nullptr;
    }
    QStringList messages;

private:
    static void handleMessage(QtMsgType type, const QMessageLogContext &context, const QString &message)
    {
        if (current && qstrcmp(context.category, "gcs.custom.gimbal.rouke.channels") == 0) {
            current->messages.append(message);
        } else if (current && current->previous) {
            current->previous(type, context, message);
        }
    }
    inline static GimbalTraceCapture *current = nullptr;
    QtMessageHandler previous = nullptr;
};

// Independently reconstruct the documented byte stream, so tests exercise the
// actual two-packet speed request without using the production frame decoder.
class PayloadPeer
{
public:
    QUdpSocket socket;
    QString error;

    QList<QJsonObject> readAvailable()
    {
        QList<QJsonObject> result;
        while (socket.hasPendingDatagrams()) {
            const QByteArray bytes = socket.receiveDatagram().data();
            mavlink_message_t rx{}, message{};
            mavlink_status_t parser{}, status{};
            int count = 0;
            for (const char byte : bytes) {
                if (mavlink_frame_char_buffer(&rx, &parser, static_cast<uint8_t>(byte),
                                             &message, &status) == MAVLINK_FRAMING_OK) ++count;
            }
            if (count != 1 || message.magic != MAVLINK_STX
                || message.msgid != MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY) {
                error = "Invalid MAVLink datagram";
                continue;
            }
            mavlink_vk_payload_data_relay_t relay{};
            mavlink_msg_vk_payload_data_relay_decode(&message, &relay);
            if (relay.payload_addr != 0 || relay.reserve != 0 || !relay.data_len || relay.data_len > 128) {
                error = "Invalid relay envelope";
                continue;
            }
            _stream.append(reinterpret_cast<const char *>(relay.data), relay.data_len);
            while (_stream.size() >= 4) {
                if (!_stream.startsWith(QByteArray::fromHex("f0e0"))) {
                    error = "Interleaved or invalid inner frames";
                    _stream.clear();
                    break;
                }
                const int length = static_cast<uint8_t>(_stream.at(2))
                    | (static_cast<uint8_t>(_stream.at(3)) << 8);
                if (_stream.size() < length + 7) break;
                if (_stream.mid(4 + length, 3) != QByteArray::fromHex("00f1e1")) {
                    error = "Invalid inner frame trailer";
                    _stream.clear();
                    break;
                }
                QJsonParseError jsonError;
                const auto document = QJsonDocument::fromJson(_stream.mid(4, length), &jsonError);
                if (jsonError.error != QJsonParseError::NoError || !document.isObject()) {
                    error = "Invalid JSON request";
                } else {
                    result.append(document.object());
                }
                _stream.remove(0, length + 7);
            }
        }
        return result;
    }

    QJsonObject nextRequest()
    {
        QElapsedTimer deadline;
        deadline.start();
        while (_queued.isEmpty() && deadline.elapsed() < 500) {
            _queued.append(readAvailable());
            if (_queued.isEmpty()) socket.waitForReadyRead(20);
        }
        return _queued.isEmpty() ? QJsonObject{} : _queued.takeFirst();
    }

    QList<QJsonObject> takeAll()
    {
        auto result = _queued;
        _queued.clear();
        result.append(readAvailable());
        return result;
    }

    void acknowledge(const RoukePayloadController &controller, const QString &command, int code = 0)
    {
        const QJsonObject object{{"source", "psdk"}, {"target", "msdk"}, {"type", "ack"},
                                 {"cmd", command}, {"msg", ""}, {"code", code}, {"data", QJsonObject{}}};
        const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
        QByteArray frame = QByteArray::fromHex("f0e0");
        frame.append(char(json.size() & 0xff));
        frame.append(char((json.size() >> 8) & 0xff));
        frame.append(json);
        frame.append(QByteArray::fromHex("00f1e1"));
        for (int offset = 0; offset < frame.size(); offset += 128) {
            const auto fragment = frame.mid(offset, 128);
            mavlink_vk_payload_data_relay_t relay{};
            relay.data_len = static_cast<uint8_t>(fragment.size());
            std::memcpy(relay.data, fragment.constData(), static_cast<size_t>(fragment.size()));
            mavlink_message_t message{};
            mavlink_msg_vk_payload_data_relay_encode_status(42, 77, &_tx, &message, &relay);
            uint8_t bytes[MAVLINK_MAX_PACKET_LEN]{};
            const auto size = mavlink_msg_to_send_buffer(bytes, &message);
            QCOMPARE(socket.writeDatagram(reinterpret_cast<const char *>(bytes), size,
                                          QHostAddress::LocalHost, controller.boundPort()), qint64(size));
        }
    }

private:
    QByteArray _stream;
    QList<QJsonObject> _queued;
    mavlink_status_t _tx{};
};

void verifySpeed(const QJsonObject &request, int yaw, int pitch, int roll = 0)
{
    QCOMPARE(request.value("source").toString(), QString("msdk"));
    QCOMPARE(request.value("target").toString(), QString("psdk"));
    QCOMPARE(request.value("type").toString(), QString("req"));
    QCOMPARE(request.value("cmd").toString(), QString("gimbal_speed_ctrl"));
    QCOMPARE(request.value("data").toObject(),
             (QJsonObject{{"yaw_speed", yaw}, {"pitch_speed", pitch}, {"roll_speed", roll}}));
}
}

class RoukeGimbalControllerTest : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        _peer.reset(new PayloadPeer);
        QVERIFY(_peer->socket.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)));
        _controller.reset(new RoukePayloadController);
        _controller->setConfiguration(true, "127.0.0.1", _peer->socket.localPort(), 0, 0);
        QVERIFY(_controller->available());
        _gimbal.reset(new RoukeGimbalController(_controller.get()));
    }

    void cleanup()
    {
        QVERIFY2(_peer->error.isEmpty(), qPrintable(_peer->error));
        _gimbal.reset();
        _controller.reset();
        _peer.reset();
    }

    void startupRequiresNeutralAndButtonRelease()
    {
        _gimbal->updateChannels(2000, 1000, 1500, 2000);
        QTest::qWait(100);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 2000);
        QVERIFY(_peer->takeAll().isEmpty()); // High at startup is not a button edge.
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, -175);
        QVERIFY(!_controller->gimbalCenterPending());
    }

    void tracePreservesGateTransitionsAndSamplesAnalogInput()
    {
        GimbalTraceCapture logs;
        for (int i = 0; i < 20; ++i) _gimbal->updateChannels(1900 + i, 1100 - i, 1500, 1900);
        QCOMPARE(logs.messages.filter("await-neutral").size(), 1);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        QCOMPARE(logs.messages.filter("neutral-armed").size(), 1);
        for (int i = 0; i < 20; ++i) _gimbal->updateChannels(1700 + i, 1300 - i, 1500, 0);
        QCOMPARE(logs.messages.filter("gate motion").size(), 1);
        QVERIFY(logs.messages.join('\n').contains("centerButtonValid false"));
        verifySpeed(_peer->nextRequest(), 105, -35);
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        QCOMPARE(logs.messages.filter("ROUKE_RC_STOP").size(), 1);
        verifySpeed(_peer->nextRequest(), 0, 0);
        _gimbal->updateChannels(1500, 1500, 1500, 1900);
        QCOMPARE(logs.messages.filter("center-edge").size(), 1);
        QVERIFY(logs.messages.join('\n').contains("ROUKE_RC_CENTER submitted true"));
        QCOMPARE(_peer->nextRequest().value("cmd").toString(), QString("gimbal_center"));
        _peer->acknowledge(*_controller, "gimbal_center");
        QTRY_VERIFY(!_controller->gimbalCenterPending());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1900, 1100, 1500, 1000);
        QTest::qWait(450);
        QVERIFY(logs.messages.join('\n').contains("ROUKE_RC_CANCEL inputAgeMs"));
        QVERIFY(logs.messages.join('\n').contains("targetYaw 350 targetPitch -175")
                || logs.messages.join('\n').contains("targetYaw 315 targetPitch -140"));
    }

    void channelMapping_data()
    {
        QTest::addColumn<int>("yawChannel");
        QTest::addColumn<int>("pitchChannel");
        QTest::addColumn<int>("rollChannel");
        QTest::addColumn<bool>("reversed");
        QTest::addColumn<int>("yaw");
        QTest::addColumn<int>("pitch");
        QTest::addColumn<int>("roll");
        QTest::newRow("maximum") << 1950 << 1950 << 1950 << false << 350 << 175 << -350;
        QTest::newRow("minimum") << 1050 << 1050 << 1050 << false << -350 << -175 << 350;
        QTest::newRow("reasonable-clamp") << 2100 << 900 << 2100 << false << 350 << -175 << -350;
        QTest::newRow("roll-low-channel-clamp") << 1500 << 1500 << 900 << false << 0 << 0 << 350;
        QTest::newRow("deadband-inclusive-low") << 1400 << 1600 << 1400 << false << 0 << 0 << 0;
        QTest::newRow("deadband-inclusive-high") << 1600 << 1400 << 1600 << false << 0 << 0 << 0;
        QTest::newRow("neutral") << 1500 << 1500 << 1500 << false << 0 << 0 << 0;
        QTest::newRow("just-outside") << 1601 << 1399 << 1601 << false << 35 << -35 << -35;
        QTest::newRow("roll-first-low-channel") << 1500 << 1500 << 1399 << false << 0 << 0 << 35;
        QTest::newRow("half-speed") << 1775 << 1225 << 1775 << false << 175 << -105 << -175;
        QTest::newRow("yaw-only") << 2000 << 1500 << 1500 << false << 350 << 0 << 0;
        QTest::newRow("pitch-only") << 1500 << 1000 << 1500 << false << 0 << -175 << 0;
        QTest::newRow("roll-high-channel-negative") << 1500 << 1500 << 1950 << false << 0 << 0 << -350;
        QTest::newRow("roll-low-channel-positive") << 1500 << 1500 << 1050 << false << 0 << 0 << 350;
        QTest::newRow("yaw-pitch-reversed-roll-still-reversed") << 2000 << 1000 << 1950 << true << -350 << 175 << -350;
    }

    void channelMapping()
    {
        QFETCH(int, yawChannel);
        QFETCH(int, pitchChannel);
        QFETCH(int, rollChannel);
        QFETCH(bool, reversed);
        QFETCH(int, yaw);
        QFETCH(int, pitch);
        QFETCH(int, roll);
        _gimbal->setConfiguration(350, 175, 350, reversed, reversed);
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(qint16(yawChannel), qint16(pitchChannel), qint16(rollChannel), 1000);
        if (yaw || pitch || roll) verifySpeed(_peer->nextRequest(), yaw, pitch, roll);
        else {
            QTest::qWait(70);
            QVERIFY(_peer->takeAll().isEmpty());
        }
    }

    void allSpeedGrades_data()
    {
        QTest::addColumn<int>("channel");
        QTest::addColumn<int>("speed");
        for (int grade = 1; grade <= 15; ++grade) {
            const int travel = qRound(grade * 350.0 / 15);
            QTest::newRow(qPrintable(QString("positive-%1").arg(grade)))
                << 1600 + travel << grade * 35;
            QTest::newRow(qPrintable(QString("negative-%1").arg(grade)))
                << 1400 - travel << -grade * 35;
        }
        QTest::newRow("first-positive-step") << 1601 << 35;
        QTest::newRow("first-negative-step") << 1399 << -35;
        QTest::newRow("positive-saturation") << 2100 << 525;
        QTest::newRow("negative-saturation") << 900 << -525;
    }

    void allSpeedGrades()
    {
        QFETCH(int, channel);
        QFETCH(int, speed);
        _gimbal->setConfiguration(525, 525, 525, false, true);
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(qint16(channel), qint16(channel), qint16(channel), 1000);
        verifySpeed(_peer->nextRequest(), speed, -speed, -speed);
    }

    void limitNormalization_data()
    {
        QTest::addColumn<int>("yawLimit");
        QTest::addColumn<int>("pitchLimit");
        QTest::addColumn<int>("rollLimit");
        QTest::addColumn<int>("yaw");
        QTest::addColumn<int>("pitch");
        QTest::addColumn<int>("roll");
        QTest::newRow("saved-defaults") << 10 << 5 << 10 << 350 << 175 << 350;
        QTest::newRow("below-minimum") << 0 << 34 << 34 << 350 << 175 << 350;
        QTest::newRow("minimum") << 35 << 35 << 35 << 35 << 35 << 35;
        QTest::newRow("floor-first-step") << 69 << 70 << 69 << 35 << 70 << 35;
        QTest::newRow("floor-next-step") << 104 << 105 << 104 << 70 << 105 << 70;
        QTest::newRow("near-maximum") << 524 << 525 << 524 << 490 << 525 << 490;
        QTest::newRow("above-maximum") << 526 << 10000 << 10000 << 525 << 525 << 525;
    }

    void limitNormalization()
    {
        QFETCH(int, yawLimit);
        QFETCH(int, pitchLimit);
        QFETCH(int, rollLimit);
        QFETCH(int, yaw);
        QFETCH(int, pitch);
        QFETCH(int, roll);
        _gimbal->setConfiguration(yawLimit, pitchLimit, rollLimit, false, false);
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1950, 1050, 1950, 1000);
        verifySpeed(_peer->nextRequest(), yaw, -pitch, -roll);
    }

    void refreshesLatestSpeedWithoutAck()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 2000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, 175);
        _gimbal->updateChannels(1000, 1500, 1500, 1000);
        QTest::qWait(220);
        const auto requests = _peer->takeAll();
        QVERIFY(requests.size() >= 3);
        QVERIFY(requests.size() <= 6); // Approximately 20 Hz, no per-input backlog.
        for (const auto &request : requests) verifySpeed(request, -350, 0);
        QVERIFY(!_controller->pending());
    }

    void neutralUpdatesDoNotPostponeStopRetries()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 2000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, 175);
        for (int i = 0; i < 8; ++i) {
            _gimbal->updateChannels(1500, 1500, 1500, 1000);
            QTest::qWait(20);
        }
        const auto requests = _peer->takeAll();
        QCOMPARE(requests.size(), 3);
        for (const auto &request : requests) verifySpeed(request, 0, 0);
        QTest::qWait(80);
        QVERIFY(_peer->takeAll().isEmpty());
    }

    void staleInputStopsAndRequiresNeutralAgain()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 2000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, 175);
        QTest::qWait(510);
        int stops = 0;
        bool stopped = false;
        for (const auto &request : _peer->takeAll()) {
            const bool zero = request.value("data").toObject().value("yaw_speed").toInt() == 0;
            QVERIFY(!stopped || zero);
            if (zero) {
                stopped = true;
                ++stops;
                verifySpeed(request, 0, 0);
            }
        }
        QCOMPARE(stops, 3);
        _gimbal->updateChannels(2000, 2000, 1500, 1000);
        QTest::qWait(80);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1000, 1000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), -350, -175);
    }

    void invalidInputStops_data()
    {
        QTest::addColumn<int>("channel");
        QTest::addColumn<int>("invalid");
        QTest::newRow("CH11") << 0 << 899;
        QTest::newRow("CH12") << 1 << 899;
        QTest::newRow("CH13-low") << 2 << 899;
        QTest::newRow("CH13-high") << 2 << 2101;
        QTest::newRow("CH13-missing") << 2 << 0;
        QTest::newRow("CH13-negative") << 2 << -1;
    }

    void invalidInputStops()
    {
        QFETCH(int, channel);
        QFETCH(int, invalid);
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 350, -175, -350);
        qint16 values[] = {2000, 1000, 1950, 1000};
        values[channel] = qint16(invalid);
        _gimbal->updateChannels(values[0], values[1], values[2], values[3]);
        verifySpeed(_peer->nextRequest(), 0, 0);
        QTest::qWait(130);
        const auto stops = _peer->takeAll();
        QCOMPARE(stops.size(), 2);
        for (const auto &stop : stops) verifySpeed(stop, 0, 0);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty());
    }

    void invalidCenterChannelDoesNotBlockAxes_data()
    {
        QTest::addColumn<int>("button");
        QTest::newRow("unmapped-zero") << 0;
        QTest::newRow("below-range") << 899;
        QTest::newRow("above-range") << 2101;
        QTest::newRow("negative") << -1;
    }

    void invalidCenterChannelDoesNotBlockAxes()
    {
        QFETCH(int, button);
        _gimbal->updateChannels(2000, 1000, 1500, qint16(button));
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty()); // Axes still need fresh neutral.
        _gimbal->updateChannels(1500, 1500, 1500, qint16(button));
        _gimbal->updateChannels(2000, 1000, 1500, qint16(button));
        verifySpeed(_peer->nextRequest(), 350, -175);
        _gimbal->updateChannels(1000, 2000, 1500, qint16(button));
        QTest::qWait(60); // Refresh is timer-driven; keep the Qt event loop running.
        verifySpeed(_peer->nextRequest(), -350, 175);
        QVERIFY(!_controller->gimbalCenterPending());

        // The independent axis freshness watchdog remains effective.
        QTest::qWait(510);
        int stops = 0;
        for (const auto &request : _peer->takeAll()) {
            if (request.value("data").toObject().value("yaw_speed").toInt() == 0) {
                verifySpeed(request, 0, 0);
                ++stops;
            } else {
                verifySpeed(request, -350, 175);
            }
        }
        QCOMPARE(stops, 3);
    }

    void recoveredCenterButtonNeedsFreshRelease()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, -175);
        _gimbal->updateChannels(2000, 1000, 1500, 0);
        QTest::qWait(60);
        verifySpeed(_peer->nextRequest(), 350, -175);
        _gimbal->updateChannels(2000, 1000, 1500, 2000);
        QTest::qWait(60);
        verifySpeed(_peer->nextRequest(), 350, -175);
        QVERIFY(!_controller->gimbalCenterPending());
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1500, 2000);
        verifySpeed(_peer->nextRequest(), 0, 0);
        QCOMPARE(_peer->nextRequest().value("cmd").toString(), QString("gimbal_center"));
        QVERIFY(_controller->gimbalCenterPending());
    }

    void centerEdgeStopsThenRequiresFreshNeutralAfterAck()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, -175);
        _gimbal->updateChannels(2000, 1000, 1500, 2000);
        verifySpeed(_peer->nextRequest(), 0, 0);
        QCOMPARE(_peer->nextRequest().value("cmd").toString(), QString("gimbal_center"));
        QVERIFY(_controller->gimbalCenterPending());
        _gimbal->updateChannels(1500, 1500, 1500, 2000);
        QTest::qWait(120);
        QVERIFY(_peer->takeAll().isEmpty()); // Holding CH14 must not repeat centering.
        _peer->acknowledge(*_controller, "gimbal_center");
        QTRY_VERIFY(!_controller->gimbalCenterPending());
        _gimbal->updateChannels(2000, 1000, 1500, 2000);
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty()); // Neutral received before ACK is insufficient.
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, -175);
        _gimbal->updateChannels(2000, 1000, 1500, 2000);
        verifySpeed(_peer->nextRequest(), 0, 0);
        QCOMPARE(_peer->nextRequest().value("cmd").toString(), QString("gimbal_center"));
    }

    void pendingPhotoDoesNotBlockStop()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, -175);
        QVERIFY(_controller->takePhoto());
        QCOMPARE(_peer->nextRequest().value("cmd").toString(), QString("lr1_take_photo"));
        QVERIFY(_controller->pending());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0);
        QCOMPARE(_controller->pendingCommand(), QString("lr1_take_photo"));
        _peer->acknowledge(*_controller, "lr1_take_photo");
        QTRY_VERIFY(!_controller->pending());
        QCOMPARE(_controller->photoCount(), 1);
    }

    void configurationChangeStopsAndRearmsWithNewDirection()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), 350, -175);
        _gimbal->setConfiguration(525, 280, 350, true, true);
        verifySpeed(_peer->nextRequest(), 0, 0);
        QTest::qWait(130);
        for (const auto &request : _peer->takeAll()) verifySpeed(request, 0, 0);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(2000, 1000, 1500, 1000);
        verifySpeed(_peer->nextRequest(), -525, 280);
    }

    void startupRequiresRollNeutral()
    {
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        _gimbal->updateChannels(1950, 1050, 1950, 1000);
        QTest::qWait(80);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, -350);
    }

    void rollNeutralStopsOnlyRollAndNeverCenters()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1950, 1050, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 350, -175, -350);
        // Spring-centering the CH13 wheel means zero roll velocity, not a
        // gimbal_center position command; other axes continue independently.
        _gimbal->updateChannels(1950, 1050, 1500, 1000);
        QTest::qWait(70);
        const auto moving = _peer->takeAll();
        QVERIFY(!moving.isEmpty());
        for (const auto &request : moving) verifySpeed(request, 350, -175, 0);
        QVERIFY(!_controller->gimbalCenterPending());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        QTest::qWait(150);
        const auto stopped = _peer->takeAll();
        QCOMPARE(stopped.size(), 3);
        for (const auto &request : stopped) verifySpeed(request, 0, 0, 0);
        QVERIFY(!_controller->gimbalCenterPending());
    }

    void rollOnlyNeutralRetriesAndLiveUpdates()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 0); // CH14 is optional.
        _gimbal->updateChannels(1500, 1500, 1950, 0);
        verifySpeed(_peer->nextRequest(), 0, 0, -350);
        _gimbal->updateChannels(1500, 1500, 1050, 0);
        QTest::qWait(120);
        const auto moving = _peer->takeAll();
        QVERIFY(!moving.isEmpty());
        for (const auto &request : moving) verifySpeed(request, 0, 0, 350);
        for (int i = 0; i < 8; ++i) {
            _gimbal->updateChannels(1500, 1500, 1500, 0);
            QTest::qWait(20);
        }
        const auto stopped = _peer->takeAll();
        QCOMPARE(stopped.size(), 3);
        for (const auto &request : stopped) verifySpeed(request, 0, 0, 0);
        QTest::qWait(70);
        QVERIFY(_peer->takeAll().isEmpty());
        QVERIFY(!_controller->gimbalCenterPending());
    }

    void rollOnlyTimeoutStopsAndRequiresNeutral()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, -350);
        QTest::qWait(510);
        int stops = 0;
        for (const auto &request : _peer->takeAll()) {
            const int roll = request.value("data").toObject().value("roll_speed").toInt();
            QVERIFY(!stops || roll == 0);
            if (!roll) ++stops;
            verifySpeed(request, 0, 0, roll ? -350 : 0);
        }
        QCOMPARE(stops, 3);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1050, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, 350);
    }

    void rollOnlyRejectionStopsAndDisarms()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, -350);
        _peer->acknowledge(*_controller, "gimbal_speed_ctrl", 1);
        QTest::qWait(180);
        int stops = 0;
        for (const auto &request : _peer->takeAll()) {
            const int roll = request.value("data").toObject().value("roll_speed").toInt();
            QVERIFY(!stops || roll == 0);
            if (!roll) ++stops;
            verifySpeed(request, 0, 0, roll ? -350 : 0);
        }
        QCOMPARE(stops, 3);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1050, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, 350);
    }

    void rollOnlyCenterStopsThenRequiresAllAxesNeutral()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, -350);
        _gimbal->updateChannels(1500, 1500, 1950, 2000);
        verifySpeed(_peer->nextRequest(), 0, 0, 0);
        QCOMPARE(_peer->nextRequest().value("cmd").toString(), QString("gimbal_center"));
        _gimbal->updateChannels(1500, 1500, 1500, 2000);
        QTest::qWait(120);
        QVERIFY(_peer->takeAll().isEmpty());
        _peer->acknowledge(*_controller, "gimbal_center");
        QTRY_VERIFY(!_controller->gimbalCenterPending());
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1050, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, 350);
    }

    void rollLimitChangeStopsAndRequiresNeutral()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, -350);
        _gimbal->setConfiguration(350, 175, 525, false, false);
        QTest::qWait(140);
        const auto stopped = _peer->takeAll();
        QCOMPARE(stopped.size(), 3);
        for (const auto &request : stopped) verifySpeed(request, 0, 0, 0);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, -525);
    }

    void rollOnlyDestructionSendsStop()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, -350);
        // The channel controller owns stopping motion before its transport
        // is destroyed; transport destruction alone is not the stop contract.
        _gimbal.reset();
        verifySpeed(_peer->nextRequest(), 0, 0, 0);
        QVERIFY(!_controller->gimbalCenterPending());
        QTest::qWait(70);
        QVERIFY(_peer->takeAll().isEmpty());
    }

    void unavailableEndpointStopsRollAndRequiresNeutralAfterRecovery()
    {
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, -350);
        _controller->setConfiguration(false, "127.0.0.1", _peer->socket.localPort(), 0, 0);
        verifySpeed(_peer->nextRequest(), 0, 0, 0);
        QTest::qWait(120);
        QVERIFY(_peer->takeAll().isEmpty());
        _controller->setConfiguration(true, "127.0.0.1", _peer->socket.localPort(), 0, 0);
        _gimbal->updateChannels(1500, 1500, 1950, 1000);
        QTest::qWait(60);
        QVERIFY(_peer->takeAll().isEmpty());
        _gimbal->updateChannels(1500, 1500, 1500, 1000);
        _gimbal->updateChannels(1500, 1500, 1050, 1000);
        verifySpeed(_peer->nextRequest(), 0, 0, 350);
    }

private:
    std::unique_ptr<PayloadPeer> _peer;
    std::unique_ptr<RoukePayloadController> _controller;
    std::unique_ptr<RoukeGimbalController> _gimbal;
};

QTEST_GUILESS_MAIN(RoukeGimbalControllerTest)
#include "RoukeGimbalControllerTest.moc"
