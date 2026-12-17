/****************************************************************************
 * Rouke UDP transport and acknowledgement state. No automatic command retry.
 ****************************************************************************/
#include "RoukePayloadController.h"
#include "RoukeGimbalSpeed.h"
#include "RoukeProtocol.h"
#include "QGCLoggingCategory.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonValue>
#include <QtNetwork/QNetworkDatagram>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>

QGC_LOGGING_CATEGORY(RoukePayloadLog, "gcs.custom.gimbal.rouke.payload")
// QGC's registration wrapper has no default-level constructor. This explicit
// category remains off unless enabled by --logging or Qt filter rules.
Q_LOGGING_CATEGORY(RoukePayloadTraceLog, "gcs.custom.gimbal.rouke.trace", QtInfoMsg)
Q_LOGGING_CATEGORY(RoukePayloadRawLog, "gcs.custom.gimbal.rouke.raw", QtInfoMsg)

namespace {
static_assert(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY == 53022, "Rouke relay message ID mismatch");
static_assert(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_CRC == 37, "Rouke relay CRC mismatch");
static_assert(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_LEN == 132
              && MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_MIN_LEN == 132,
              "Rouke relay message layout mismatch");
static_assert(sizeof(mavlink_vk_payload_data_relay_t::data) == 128,
              "Rouke relay data capacity mismatch");
constexpr int kCommandTimeoutMs = 3500;
constexpr int kFocusAutoSingle = 0;
constexpr int kFocusManual = 4;
constexpr int kResponseTimeoutMs = 10000;
constexpr int kSdCardFreshnessMs = 25000;
constexpr int kTofFreshnessMs = 10000;
constexpr int kStartupTimeSyncProbeIntervalMs = 5000;
constexpr quint16 kOnboardTimeSyncPort = 14603;
constexpr uint8_t kOnboardTimeSyncSystemId = 1;
constexpr uint8_t kOnboardTimeSyncComponentId = 192;
// Local recovery limits, not additional fields in the manufacturer's protocol.
constexpr int kPartialFrameTimeoutMs = 3500;
constexpr int kMaxResponseStreams = 8;
constexpr int kMaxOtherMavlinkHeaders = 16;
constexpr int kReceiveDiagnosticIntervalMs = 1000;
// Standard QGC sender identity; this independent payload endpoint does not
// route or impersonate an active aircraft's MAVLink system/component.
constexpr uint8_t kGroundStationSystemId = 255;
constexpr uint8_t kGroundStationComponentId = MAV_COMP_ID_MISSIONPLANNER;

struct CameraParameter {
    const char *key;
    const char *command;
    const char *field;
    int minimum;
    int maximum;
    const char *operation; // 0 = read, 1 = write, when documented.
    const char *readCommand;
};

// M400 sections 3.1.4-9, 18, 20-21 and 23-25. These are SET domains:
// ISO uses an encoded index, while its GET reports the actual ISO value.
// No index-to-ISO mapping is documented. Other values retain their documented
// indices/raw integers; INT_MAX is a representation limit, not a capability.
constexpr CameraParameter kCameraParameters[] = {
    {"iso",              "lr1_iso",                "value",          0, 34, "action", "lr1_iso"},
    {"whiteBalance",     "lr1_white_balance",      "value",          0, 14, "action", "lr1_white_balance"},
    {"focusMode",        "lr1_focus_mode",         "mode",           0, 4, nullptr, nullptr},
    {"shutterSpeed",     "lr1_shutter_speed",      "shutter_speed",  0, 0x36, nullptr, nullptr},
    {"focusValue",       "lr1_focus_value_set",    "value",          0, std::numeric_limits<int>::max(), nullptr, "lr1_focus_value_get"},
    {"aperture",         "lr1_aperture",           "aperture_index", 0, 0x16, nullptr, nullptr},
    {"imageQuality",     "lr1_image_quality",      "quality",        1, 4, nullptr, nullptr},
    {"imageSize",        "lr1_image_size",         "size",           0, 3, "operate", "lr1_image_size"},
    {"photoMode",        "lr1_photo_mode",         "mode",           0, 1, nullptr, nullptr},
    {"triggerPhoto",     "lr1_trigger_photo",      "enable",         0, 1, nullptr, nullptr},
    {"distanceThreshold","lr1_distance_threshold", "distance_cm", 30, 15000, nullptr, nullptr},
};

const CameraParameter *parameterForKey(const QString &key)
{
    for (const auto &parameter : kCameraParameters) {
        if (key == QLatin1String(parameter.key)) return &parameter;
    }
    return nullptr;
}

const CameraParameter *parameterForCommand(const QString &command)
{
    for (const auto &parameter : kCameraParameters) {
        if (command == QLatin1String(parameter.command)
            || (parameter.readCommand && command == QLatin1String(parameter.readCommand))) return &parameter;
    }
    return nullptr;
}

bool validParameterValue(const CameraParameter &parameter, const QJsonValue &value)
{
    if (!value.isDouble()) return false;
    const double number = value.toDouble();
    return std::isfinite(number) && std::floor(number) == number
        && number >= parameter.minimum && number <= parameter.maximum;
}

bool validParameterReportValue(const CameraParameter &parameter, const QJsonValue &value)
{
    if (qstrcmp(parameter.key, "iso") != 0) return validParameterValue(parameter, value);
    // M400 3.1.6 limits the SET encoding to 0x00..0x22, but defines the
    // returned value as the current ISO (for example, 1600), not that index.
    if (!value.isDouble()) return false;
    const double number = value.toDouble();
    return std::isfinite(number) && std::floor(number) == number
        && number >= 0 && number <= std::numeric_limits<int>::max();
}

bool isParameterRead(const CameraParameter &parameter, const QString &command,
                     const QJsonObject &request)
{
    return parameter.readCommand
        && (command != QLatin1String(parameter.command)
            || (parameter.operation
                && request.value(QString::fromLatin1(parameter.operation)).toInt(-1) == 0));
}

QString traceCommand(const QString &command)
{
    if (parameterForCommand(command) || command == QStringLiteral("time_sync")
        || command == QStringLiteral("get_version")
        || command == QStringLiteral("program_exit") || command == QStringLiteral("program_restart")
        || command == QStringLiteral("gimbal_speed_ctrl")
        || command == QStringLiteral("gimbal_center") || command == QStringLiteral("get_sdcard_capacity")
        || command == QStringLiteral("lr1_record") || command == QStringLiteral("lr1_switch_view")
        || command == QStringLiteral("lr1_take_photo") || command == QStringLiteral("lr1_focus")
        || command == QStringLiteral("lr1_save_focus_value")) return command;
    return QStringLiteral("<other>");
}

QStringList traceFields(const QString &command, const QJsonObject &data)
{
    QStringList fields;
    if (const auto *parameter = parameterForCommand(command)) {
        fields.append(QString::fromLatin1(parameter->field));
        if (parameter->operation) fields.append(QString::fromLatin1(parameter->operation));
    } else if (command == QStringLiteral("time_sync")) {
        fields = QStringList{QStringLiteral("year"), QStringLiteral("month"), QStringLiteral("day"),
                            QStringLiteral("hour"), QStringLiteral("minute"), QStringLiteral("second")};
    } else if (command == QStringLiteral("gimbal_speed_ctrl")) {
        fields = QStringList{QStringLiteral("yaw_speed"), QStringLiteral("pitch_speed"), QStringLiteral("roll_speed")};
    } else if (command == QStringLiteral("get_sdcard_capacity")) {
        fields = QStringList{QStringLiteral("total_capacity"), QStringLiteral("free_capacity")};
    } else if (command == QStringLiteral("lr1_record")) {
        fields.append(QStringLiteral("action"));
    } else if (command == QStringLiteral("lr1_switch_view")) {
        fields.append(QStringLiteral("view_type"));
    }
    QStringList values;
    for (const QString &field : fields) {
        const QJsonValue value = data.value(field);
        // Never include raw JSON, free-text messages or unknown/string fields.
        values.append(field + QLatin1Char('=') + (value.isUndefined() ? QStringLiteral("missing")
            : value.isDouble() ? QString::number(value.toDouble(), 'g', 16) : QStringLiteral("non-numeric")));
    }
    return values;
}
}

RoukePayloadController::RoukePayloadController(QObject *parent)
    : QObject(parent)
{
    _startupTimeSyncProbeTimer.setInterval(kStartupTimeSyncProbeIntervalMs);
    _startupTimeSyncProbeTimer.setTimerType(Qt::PreciseTimer);
    connect(&_startupTimeSyncProbeTimer, &QTimer::timeout, this, &RoukePayloadController::_probeStartupTimeSyncPeers);
    _timeSyncPeerTimer.setSingleShot(true);
    _timeSyncPeerTimer.setTimerType(Qt::PreciseTimer);
    connect(&_timeSyncPeerTimer, &QTimer::timeout, this, &RoukePayloadController::_updateTimeSyncPeerState);
    for (std::size_t index = 0; index < _timeSync.size(); ++index) {
        auto &state = _timeSync[index];
        state.timer = new QTimer(this);
        state.timer->setSingleShot(true);
        state.timer->setInterval(kCommandTimeoutMs);
        connect(state.timer, &QTimer::timeout, this, [this, index]() {
            auto &state = _timeSync[index];
            if (state.status != QStringLiteral("pending")) return;
            state.uncertain = true;
            state.status = QStringLiteral("timeout");
            state.message = tr("No time synchronization response. Check the connection and retry.");
            qCWarning(RoukePayloadLog) << "ROUKE_TIME_SYNC target" << (index == 0 ? "osdk" : "psdk")
                << "result timeout serial" << state.serial << "remotePort" << state.remotePort;
            _scheduleStartupTimeSync();
            emit stateChanged();
        });
    }
    _parameterReadTimer.setSingleShot(true);
    _parameterReadTimer.setInterval(0);
    connect(&_parameterReadTimer, &QTimer::timeout, this, &RoukePayloadController::_dispatchParameterRead);
    _commandTimer.setSingleShot(true);
    _commandTimer.setInterval(kCommandTimeoutMs);
    _responseTimer.setSingleShot(true);
    _responseTimer.setInterval(kResponseTimeoutMs);
    _responseTimer.setTimerType(Qt::PreciseTimer);
    _gimbalCenterTimer.setSingleShot(true);
    _gimbalCenterTimer.setInterval(kCommandTimeoutMs);
    _sdCardQueryTimer.setSingleShot(true);
    _sdCardQueryTimer.setInterval(kCommandTimeoutMs);
    _sdCardFreshnessTimer.setSingleShot(true);
    _sdCardFreshnessTimer.setInterval(kSdCardFreshnessMs);
    _tofFreshnessTimer.setSingleShot(true);
    _tofFreshnessTimer.setInterval(kTofFreshnessMs);
    _tofFreshnessTimer.setTimerType(Qt::PreciseTimer);
    connect(&_tofFreshnessTimer, &QTimer::timeout, this, [this]() { _setTofDistance(false); });
    _receiveDiagnosticTimer.setInterval(kReceiveDiagnosticIntervalMs);
    _receiveDiagnosticTimer.setTimerType(Qt::PreciseTimer);
    connect(&_receiveDiagnosticTimer, &QTimer::timeout, this, [this]() {
        if (RoukePayloadTraceLog().isDebugEnabled()) _logReceiveDiagnostics("periodic");
        if (RoukePayloadRawLog().isDebugEnabled()) {
            qCDebug(RoukePayloadRawLog).noquote() << _rawTrace.summary(QStringLiteral("payload"), _configurationSerial);
        }
    });
    connect(&_sdCardQueryTimer, &QTimer::timeout, this, [this]() {
        _logTimeoutDiagnostics(QStringLiteral("get_sdcard_capacity"));
        _sdCardQueryPending = false;
        _sdCardError = QStringLiteral("No response to the Rouke SD card query.");
        _sdCardFreshnessTimer.stop();
        _setSdCardState(false, false);
    });
    connect(&_sdCardFreshnessTimer, &QTimer::timeout, this, [this]() {
        _setSdCardState(false, false);
    });
    connect(&_socket, &QUdpSocket::readyRead, this, &RoukePayloadController::_readDatagrams);
    connect(&_commandTimer, &QTimer::timeout, this, &RoukePayloadController::_timeout);
    connect(&_gimbalCenterTimer, &QTimer::timeout, this, &RoukePayloadController::_gimbalCenterTimeout);
    connect(&_responseTimer, &QTimer::timeout, this, [this]() {
        if (!available()) return;
        // Let readyRead consume queued traffic before deciding liveness.
        if (_socket.hasPendingDatagrams()) {
            _responseTimer.start(1);
            return;
        }
        _responding = false;
        _gimbalCenterStatus = QStringLiteral("idle");
        if (photoCaptureModePending()) _timeout();
        _setTofDistance(false);
        _onboardTimeSyncPort = kOnboardTimeSyncPort;
        _recordingKnown = false;
        _viewKnown = false;
        _viewType = 4;
        // Retain last confirmed parameters across a liveness timeout. The
        // responding flag describes freshness; only a new endpoint clears them.
        _sdCardFreshnessTimer.stop();
        _setSdCardState(false, false);
        _scheduleStartupTimeSync();
        emit stateChanged();
    });
}

void RoukePayloadController::setConfiguration(bool enabled, const QString &host,
                                             quint16 port, quint16 localPort,
                                             int payloadAddress)
{
    const QHostAddress address(host.trimmed());
    if (_enabled == enabled && _host == address && _port == port
        && _localPort == localPort && _payloadAddress == payloadAddress
        && (!enabled || _socket.state() == QAbstractSocket::BoundState)) {
        return;
    }
    // Submit a stop to the old destination before replacing or disabling it.
    // UDP submission cannot guarantee delivery; the payload still needs its
    // own stale-setpoint timeout if the network disappears.
    if (_speedMayBeActive && available()) {
        (void) sendGimbalSpeed(0, 0, 0);
    }
    const bool sameTimeSyncEndpoint = _host == address && _port == port && _payloadAddress == payloadAddress;
    _enabled = false;
    _reset(sameTimeSyncEndpoint);
    _socket.close();
    _enabled = enabled;
    _host = address;
    _port = port;
    _localPort = localPort;
    _payloadAddress = payloadAddress;
    if (!enabled) {
        _lastError.clear();
    } else if (address.protocol() != QAbstractSocket::IPv4Protocol || !port) {
        _lastError = tr("Set a valid Rouke IPv4 address and UDP port.");
    } else if (!_socket.bind(QHostAddress::AnyIPv4, localPort, QUdpSocket::DontShareAddress)) {
        _lastError = tr("Cannot bind the Rouke UDP socket: %1").arg(_socket.errorString());
    } else if (payloadAddress < 0 || payloadAddress > 65535) {
        _lastError = tr("Set the payload address supplied by the AI-box vendor before sending controls.");
    } else {
        _lastError.clear();
    }
    // Advertise this binary's diagnostic capability even with tracing off.
    // This is a build contract, not evidence that a packet reached the peer.
    qCInfo(RoukePayloadLog).noquote()
        << QStringLiteral("ROUKE_DIAGNOSTICS schema=5 msgid=%1 len=%2 crc=%3 scope=build-contract raw53022=1 reservePolicy=ignored")
               .arg(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY)
               .arg(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_LEN)
               .arg(MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY_CRC);
    qCInfo(RoukePayloadLog) << "Rouke UDP configuration"
        << "enabled" << _enabled << "host" << _host.toString()
        << "remotePort" << _port << "requestedLocalPort" << _localPort
        << "boundLocalPort" << _socket.localPort() << "payloadAddress" << _payloadAddress
        << "available" << available();
    qCInfo(RoukePayloadLog).noquote()
        << QStringLiteral("ROUKE_RX_CONFIG session=%1 peer=%2:%3 localPort=%4 payload=%5 enabled=%6 available=%7")
               .arg(_configurationSerial).arg(_host.toString()).arg(_port).arg(_socket.localPort())
               .arg(_payloadAddress).arg(_enabled).arg(available());
    if (_enabled) _receiveDiagnosticTimer.start();
    if (RoukePayloadTraceLog().isDebugEnabled()) _logReceiveDiagnostics("configured");
    if (available()) _responseTimer.start(kResponseTimeoutMs);
    _scheduleStartupTimeSync();
    emit stateChanged();
}

bool RoukePayloadController::available() const
{
    return _enabled && _socket.state() == QAbstractSocket::BoundState
        && _payloadAddress >= 0 && _payloadAddress <= 65535
        && _host.protocol() == QAbstractSocket::IPv4Protocol && _port != 0;
}

void RoukePayloadController::_reset(bool preserveTimeSyncResults)
{
    ++_configurationSerial;
    for (QString *status : {&_programExitStatus, &_programRestartStatus}) {
        if (!preserveTimeSyncResults) {
            *status = QStringLiteral("idle");
        } else if (*status == QStringLiteral("pending")) {
            *status = QStringLiteral("failed");
        }
    }
    _startupTimeSyncQueued = false;
    _startupTimeSyncProbeTimer.stop();
    _timeSyncPeerTimer.stop();
    if (!preserveTimeSyncResults) {
        _timeSyncPeers = {};
        _onboardTimeSyncObservation.invalidate();
        _payloadTimeSyncSuppressed = false;
        _payloadMaintenanceQuiet.invalidate();
    }
    _onboardTimeSyncPort = 0;
    _onboardRouteProbeSent = false;
    _onboardTransportReady = false;
    for (auto &state : _timeSync) {
        state.timer->stop();
        ++state.serial;
        state.remotePort = 0;
        if (!preserveTimeSyncResults) {
            state.status = QStringLiteral("idle");
            state.time.clear();
            state.message.clear();
            state.uncertain = false;
        } else if (state.status == QStringLiteral("pending")) {
            state.status = QStringLiteral("failed");
            state.uncertain = true;
            state.message = tr("Time synchronization was interrupted by a connection change. Use Sync time to try again.");
        }
    }
    _parameterReadTimer.stop();
    _parameterReadQueue.clear();
    _parameterReadReasons.clear();
    _parameterInitializationStages = 0;
    _parameterVerification.clear();
    _verificationTargets.clear();
    ++_requestSerial;
    ++_centerSerial;
    ++_sdCardRequestSerial;
    _responseStreams.clear();
    _receiveDiagnostics = {};
    _rawTrace.reset();
    _receiveDiagnosticTimer.stop();
    _receiveDiagnosticAge.start();
    _receiveDiagnosticLastReportAge.invalidate();
    _lastUdpAge.invalidate();
    _lastUdpSource = {};
    _lastUdpSourcePort = 0;
    _lastPeerAge.invalidate();
    _lastRelayAge.invalidate();
    _lastMatchedFrameAge.invalidate();
    _receiveDiagnosticReport = 0;
    const QString cancelled = _pendingCommand;
    const bool centerCancelled = _gimbalCenterPending;
    _commandTimer.stop();
    _responseTimer.stop();
    _gimbalCenterTimer.stop();
    _sdCardQueryTimer.stop();
    _sdCardFreshnessTimer.stop();
    _sdCardQueryPending = false;
    _setTofDistance(false);
    _sdCardStatusKnown = false;
    _sdCardInserted = false;
    _sdCardError.clear();
    _gimbalCenterPending = false;
    _gimbalCenterStatus = QStringLiteral("idle");
    _speedMayBeActive = false;
    _speedErrorNotified = false;
    _gimbalError.clear();
    _pendingCommand.clear();
    _pendingData = {};
    _photoCaptureModeStep = PhotoCaptureModeStep::Idle;
    _cameraParameters.clear();
    _recordingStopQueued = false;
    _pendingStartCreatedIntent = false;
    _recordingStartOutcomeUncertain = false;
    _uncertainCommands.clear();
    _possiblyDelayedReadCommands.clear();
    _responding = false;
    _recording = false;
    _recordingKnown = false;
    _viewKnown = false;
    _viewType = 4;
    _viewRetryTarget = 0;
    _focusModeRetryTarget = -1;
    _discoveredPayloadAddress = -1;
    _txStatus = {};
    _rxStatus = {};
    _rxMessage = {};
    _txSpeedTraceElapsed.invalidate();
    _rxSpeedTraceElapsed.invalidate();
    if (!cancelled.isEmpty()) {
        emit commandFinished(cancelled, false);
    }
    if (centerCancelled) emit gimbalCenterFinished(false);
}

void RoukePayloadController::_setError(const QString &error)
{
    _lastError = error;
    emit stateChanged();
}

void RoukePayloadController::_logTimeoutDiagnostics(const QString &command)
{
    _logReceiveDiagnostics("timeout", command);
}

void RoukePayloadController::_logReceiveDiagnostics(const char *reason, const QString &command)
{
    const bool timeout = qstrcmp(reason, "timeout") == 0;
    if (!timeout && !RoukePayloadTraceLog().isDebugEnabled()) return;
    const auto &rx = _receiveDiagnostics;
    const QString tag = QStringLiteral(" session=%1 report=%2")
                            .arg(_configurationSerial).arg(++_receiveDiagnosticReport);
    const auto age = [](const QElapsedTimer &timer) -> qint64 {
        return timer.isValid() ? timer.elapsed() : -1;
    };
    // Keep essential stages in short separate records. Android's logging
    // backend may truncate a single message at about 1 KiB including context.
    QStringList lines;
    lines << QStringLiteral("ROUKE_RX_SNAPSHOT") + tag
        + QStringLiteral(" reason=%1 cmd=%2 peer=%3:%4 localPort=%5 payload=%6 enabled=%7 available=%8 responding=%9 ageMs=%10 lastUdpMs=%11 lastPeerMs=%12 lastRelayMs=%13 lastMatchedMs=%14 gapMs=%15 lastSource=%16:%17")
              .arg(QString::fromLatin1(reason), command.isEmpty() ? QStringLiteral("none") : traceCommand(command))
              .arg(_host.toString()).arg(_port).arg(_socket.localPort()).arg(_payloadAddress)
              .arg(_enabled).arg(available()).arg(_responding).arg(age(_receiveDiagnosticAge))
              .arg(age(_lastUdpAge)).arg(age(_lastPeerAge)).arg(age(_lastRelayAge)).arg(age(_lastMatchedFrameAge))
              .arg(age(_receiveDiagnosticLastReportAge))
              .arg(_lastUdpSource.isNull() ? QStringLiteral("none") : _lastUdpSource.toString()).arg(_lastUdpSourcePort);
    _receiveDiagnosticLastReportAge.restart();
    lines << QStringLiteral("ROUKE_RX_TRANSPORT") + tag
        + QStringLiteral(" udp=%1 bytes=%2 peer=%3 rejectAddress=%4 rejectPort=%5 badCrc=%6 incomplete=%7 other=%8 relay=%9 invalidRelay=%10 otherOverflow=%11")
              .arg(rx.datagrams).arg(rx.bytes).arg(rx.matchedDatagrams).arg(rx.rejectedAddress)
              .arg(rx.rejectedPort).arg(rx.badMavlink).arg(rx.noCompleteMavlink).arg(rx.otherMavlink)
              .arg(rx.relayMavlink).arg(rx.invalidRelay).arg(rx.otherMavlinkHeaderOverflow);
    lines << QStringLiteral("ROUKE_RX_INNER") + tag
        + QStringLiteral(" resync=%1 expired=%2 streamLimit=%3 pending=%4 valid=%5 matched=%6 rejectRoute=%7 rejectPayload=%8 unmatchedAck=%9 ignoredRead=%10")
              .arg(rx.innerResyncs).arg(rx.expiredStreams).arg(rx.streamLimit).arg(_responseStreams.size())
              .arg(rx.innerFrames).arg(rx.matchedFrames).arg(rx.rejectedRoute).arg(rx.rejectedPayload)
              .arg(rx.unmatchedCommandAcks).arg(rx.ignoredReadReports);
    if (timeout) {
        auto headerKeys = rx.otherMavlinkHeaders.keys();
        std::sort(headerKeys.begin(), headerKeys.end());
        for (const quint64 key : headerKeys) {
            lines << QStringLiteral("ROUKE_RX_OTHER") + tag
                + QStringLiteral(" id=%1 magic=%2 sys=%3 comp=%4 count=%5")
                      .arg(key & 0xffffff).arg((key >> 40) & 0xff)
                      .arg((key >> 24) & 0xff).arg((key >> 32) & 0xff)
                      .arg(rx.otherMavlinkHeaders.value(key));
        }
    }
    for (const QString &line : lines) {
        if (timeout) qCWarning(RoukePayloadLog).noquote() << line;
        else qCDebug(RoukePayloadTraceLog).noquote() << line;
    }
}

void RoukePayloadController::_rememberUncertainRequest(const QString &command, const QJsonObject &data)
{
    // A matching ACK for either action confirms command receipt only. Both
    // actions have empty data, so there is no stale target value to apply.
    if (data.isEmpty() && (command == QStringLiteral("lr1_focus")
                           || command == QStringLiteral("lr1_save_focus_value"))) return;
    const auto *parameter = parameterForCommand(command);
    if (parameter && isParameterRead(*parameter, command, data)) {
        _possiblyDelayedReadCommands.insert(command);
    } else {
        if (command == QStringLiteral("lr1_switch_view")) {
            const int target = data.value(QStringLiteral("view_type")).toInt();
            // An empty ACK is usable only when every outstanding request selects the same view.
            if (!_uncertainCommands.contains(command)) _viewRetryTarget = target;
            else if (_viewRetryTarget != target) _viewRetryTarget = 0;
            _viewKnown = false;
        } else if (command == QStringLiteral("lr1_focus_mode")) {
            _focusModeRetryTarget = data.value(QStringLiteral("mode")).toInt(-1);
        }
        _uncertainCommands.insert(command);
    }
}

bool RoukePayloadController::sendCommand(const QString &command, const QJsonObject &data)
{
    return _sendCameraCommand(command, data);
}

bool RoukePayloadController::_sendCameraCommand(const QString &command, const QJsonObject &data,
                                               bool photoCaptureModeCommand)
{
    if (command == QStringLiteral("time_sync")) {
        _setError(tr("Use the time synchronization control to select the target device."));
        return false;
    }
    if (command == QStringLiteral("get_sdcard_capacity")) return requestSdCardStatus();
    if (command == QStringLiteral("gimbal_center")) return centerGimbal();
    if (command == QStringLiteral("gimbal_speed_ctrl")) {
        const auto yaw = data.value(QStringLiteral("yaw_speed"));
        const auto pitch = data.value(QStringLiteral("pitch_speed"));
        const auto roll = data.value(QStringLiteral("roll_speed"));
        if (!yaw.isDouble() || !pitch.isDouble() || !roll.isDouble()
            || yaw.toDouble() != yaw.toInt() || pitch.toDouble() != pitch.toInt()
            || roll.toDouble() != roll.toInt()) {
            _setError(tr("Rouke speed controls require integer yaw/pitch/roll values."));
            return false;
        }
        return sendGimbalSpeed(yaw.toInt(), pitch.toInt(), roll.toInt());
    }
    if (!_pendingCommand.isEmpty() || (photoCaptureModePending() && !photoCaptureModeCommand)) {
        _setError(tr("Wait for the pending Rouke command acknowledgement."));
        return false;
    }
    QString *programStatus = _programCommandStatus(command);
    const bool recordingCommand = command == QStringLiteral("lr1_record");
    const bool startRecording = data.value(QStringLiteral("action")).toInt(-1) == 0;
    if (recordingCommand) {
        const auto action = data.value(QStringLiteral("action"));
        if (!action.isDouble() || (action.toDouble() != 0 && action.toDouble() != 1)) {
            _setError(tr("Rouke recording requires a start or stop action."));
            return false;
        }
        if (startRecording && recordingStopRequired()) {
            _setError(tr("Stop the previous Rouke recording session before starting another."));
            return false;
        }
    }
    QString error;
    if (!_writeCommand(command, data, &error)) {
        if (programStatus) *programStatus = QStringLiteral("failed");
        if (recordingCommand && _uncertainCommands.contains(command)) {
            auto &intent = _recordingIntents[_recordingEndpointKey()];
            intent.stopRequired = true;
            if (startRecording) _recordingStartOutcomeUncertain = true;
            else intent.stopRequested = true;
        }
        _setError(error);
        return false;
    }
    if (recordingCommand) {
        auto &intent = _recordingIntents[_recordingEndpointKey()];
        _pendingStartCreatedIntent = startRecording && !intent.stopRequired;
        intent.stopRequired = true;
        if (!startRecording) intent.stopRequested = true;
    }
    // Keep the other lane's partial ACK. Per-frame serials retire any response
    // that started before this request, including split duplicate START ACKs.
    ++_requestSerial;
    _pendingCommand = command;
    _pendingData = data;
    if (command == QStringLiteral("lr1_trigger_photo")) _lastTriggerRequestSerial = _requestSerial;
    if (programStatus) {
        *programStatus = QStringLiteral("pending");
        // The maintenance action retires unsent camera work. Neither its ACK
        // nor a later first video frame should restart initialization reads.
        _parameterReadTimer.stop();
        _parameterReadQueue.clear();
        _parameterReadReasons.clear();
        _parameterInitializationStages |= 1 | 2 | 4;
        for (auto it = _parameterVerification.begin(); it != _parameterVerification.end(); ++it) {
            if (it.value().toString() == QStringLiteral("verifying")) it.value() = QStringLiteral("unverified");
        }
        _timeSyncPeers[1].submitted = true;
        _payloadTimeSyncSuppressed = true;
        _payloadMaintenanceQuiet.start();
        _updateStartupTimeSyncProbe();
    }
    if (const auto *parameter = parameterForCommand(command)) {
        const QString key = QString::fromLatin1(parameter->key);
        if (isParameterRead(*parameter, command, data)) {
            _parameterReadQueue.removeAll(key);
            _parameterReadReasons.remove(key);
        } else if (_parameterInitializationStages && parameter->readCommand) {
            _parameterVerification.insert(key, QStringLiteral("applying"));
            _verificationTargets.insert(key, data.value(QString::fromLatin1(parameter->field)).toInt());
        }
    }
    _lastError.clear();
    _commandTimer.start();
    qCDebug(RoukePayloadTraceLog) << "ROUKE_TX_PENDING cmd" << traceCommand(command)
        << "lane camera serial" << _requestSerial;
    emit stateChanged();
    return true;
}

bool RoukePayloadController::exitPayloadProgram()
{
    return sendCommand(QStringLiteral("program_exit"), {});
}

bool RoukePayloadController::restartPayloadProgram()
{
    return sendCommand(QStringLiteral("program_restart"), {});
}

QString *RoukePayloadController::_programCommandStatus(const QString &command)
{
    if (command == QStringLiteral("program_exit")) return &_programExitStatus;
    if (command == QStringLiteral("program_restart")) return &_programRestartStatus;
    return nullptr;
}

bool RoukePayloadController::_writeCommand(const QString &command, const QJsonObject &data,
                                            QString *error, const QString &target, quint16 destinationPort)
{
    if (!available()) {
        qCDebug(RoukePayloadTraceLog) << "ROUKE_TX_FAIL cmd" << traceCommand(command) << "reason endpoint-unavailable";
        *error = tr("Rouke controls need an enabled UDP endpoint and a configured payload address.");
        return false;
    }
    const QByteArray frame = RoukeProtocol::encodeRequest(command, data, error, target);
    if (frame.isEmpty()) {
        return false;
    }
    const auto fragments = RoukeProtocol::splitFrame(frame, error);
    if (fragments.isEmpty()) {
        return false;
    }
    const quint16 remotePort = destinationPort ? destinationPort : _port;
    bool trace = RoukePayloadTraceLog().isDebugEnabled();
    if (trace && command == QStringLiteral("gimbal_speed_ctrl")) {
        const bool zero = data.value(QStringLiteral("yaw_speed")).toInt() == 0
            && data.value(QStringLiteral("pitch_speed")).toInt() == 0
            && data.value(QStringLiteral("roll_speed")).toInt() == 0;
        trace = !_txSpeedTraceElapsed.isValid() || _txSpeedTraceElapsed.hasExpired(1000)
            || zero != _lastTracedSpeedZero;
        if (trace) {
            _txSpeedTraceElapsed.start();
            _lastTracedSpeedZero = zero;
        }
    }
    if (trace) {
        const auto *parameter = parameterForCommand(command);
        qCDebug(RoukePayloadTraceLog) << "ROUKE_TX cmd" << traceCommand(command)
            << "operation" << (parameter ? (isParameterRead(*parameter, command, data) ? "read" : "write") : "action")
            << "payloadAddress" << _payloadAddress
            << "fields" << traceFields(command, data) << "innerBytes" << frame.size()
            << "fragments" << fragments.size() << "target" << target
            << "peer" << _host.toString() << "remotePort" << remotePort;
    }
    // No event-loop yield between writes: another command cannot interleave
    // fragments. Each UDP datagram carries one complete MAVLink 2 packet, while
    // only its relay.data bytes participate in the inner continuous stream.
    for (int index = 0; index < fragments.size(); ++index) {
        const QByteArray &fragment = fragments.at(index);
        mavlink_vk_payload_data_relay_t relay{};
        relay.payload_addr = static_cast<uint16_t>(_payloadAddress);
        relay.reserve = 0;
        relay.data_len = static_cast<uint8_t>(fragment.size());
        std::memcpy(relay.data, fragment.constData(), static_cast<size_t>(fragment.size()));
        mavlink_message_t message{};
        mavlink_msg_vk_payload_data_relay_encode_status(
            kGroundStationSystemId, kGroundStationComponentId, &_txStatus, &message, &relay);
        uint8_t bytes[MAVLINK_MAX_PACKET_LEN]{};
        const uint16_t count = mavlink_msg_to_send_buffer(bytes, &message);
        const qint64 written = _socket.writeDatagram(reinterpret_cast<const char *>(bytes), count, _host, remotePort);
        if (trace) {
            qCDebug(RoukePayloadTraceLog) << "ROUKE_TX_FRAGMENT cmd" << traceCommand(command)
                << "part" << index + 1 << "of" << fragments.size() << "seq" << message.seq
                << "data_len" << relay.data_len << "mavlinkPayloadBytes" << message.len
                << "datagramBytes" << count << "written" << written;
        }
        if (written != count) {
            qCDebug(RoukePayloadTraceLog) << "ROUKE_TX_FAIL cmd" << traceCommand(command)
                << "part" << index + 1 << "of" << fragments.size()
                << "socketError" << _socket.error() << "written" << written << "expected" << count;
            // Never retry an ambiguous partially delivered command automatically.
            if (index > 0) {
                if (command == QStringLiteral("time_sync")) {
                    _timeSync[target == QStringLiteral("osdk") ? 0 : 1].uncertain = true;
                } else if (command != QStringLiteral("get_version")) {
                    _rememberUncertainRequest(command, data);
                }
                if (command == QStringLiteral("lr1_record")) _recordingKnown = false;
                const auto *parameter = parameterForCommand(command);
                if (!parameter || !isParameterRead(*parameter, command, data)) _invalidateParameter(command);
            }
            *error = tr("Failed to send Rouke fragment %1/%2: %3. The command was not fully sent.")
                          .arg(index + 1).arg(fragments.size()).arg(_socket.errorString());
            return false;
        }
    }
    return true;
}

QVariantMap RoukePayloadController::timeSyncStates() const
{
    QVariantMap result;
    for (std::size_t index = 0; index < _timeSync.size(); ++index) {
        const auto &state = _timeSync[index];
        result.insert(index == 0 ? QStringLiteral("osdk") : QStringLiteral("psdk"),
            QVariantMap{{QStringLiteral("status"), state.status},
                        {QStringLiteral("time"), state.time},
                        {QStringLiteral("message"), state.message},
                        {QStringLiteral("routeReady"), index != 0 || _onboardTimeSyncPort != 0},
                        {QStringLiteral("routePort"), index == 0 ? _onboardTimeSyncPort : _port}});
    }
    return result;
}

void RoukePayloadController::enableStartupTimeSync()
{
    _startupTimeSyncEnabled = true;
    _scheduleStartupTimeSync();
}

bool RoukePayloadController::_startupTimeSyncReady(std::size_t index) const
{
    if (!_timeSyncPeerOnline(0) || _timeSyncPeers[index].submitted
        || _timeSync[index].status == QStringLiteral("pending")) return false;
    return index == 0 ? _automaticOnboardTimeSyncPort() != 0 : _timeSyncPeerOnline(1);
}

bool RoukePayloadController::_timeSyncPeerOnline(std::size_t index) const
{
    const auto &peer = _timeSyncPeers[index];
    return peer.online && peer.lastSeen.isValid() && peer.lastSeen.elapsed() < kResponseTimeoutMs;
}

quint16 RoukePayloadController::_automaticOnboardTimeSyncPort() const
{
    if (!_timeSyncPeerOnline(0)) return 0;
    if (_timeSyncPeerOnline(1)) return _port;
    return _onboardTimeSyncObservation.isValid()
        && _onboardTimeSyncObservation.elapsed() >= kResponseTimeoutMs ? kOnboardTimeSyncPort : 0;
}

void RoukePayloadController::_noteTimeSyncPeer(std::size_t index)
{
    auto &peer = _timeSyncPeers[index];
    if (index == 1 && _payloadTimeSyncSuppressed) {
        // Maintenance can precede the first heartbeat. Require a full quiet
        // interval before a subsequent heartbeat starts another automatic task.
        if (_payloadMaintenanceQuiet.isValid() && _payloadMaintenanceQuiet.elapsed() >= kResponseTimeoutMs) {
            _payloadTimeSyncSuppressed = false;
        } else {
            _payloadMaintenanceQuiet.start();
        }
    }
    if (!_timeSyncPeerOnline(index)) {
        ++peer.cycle;
        peer.online = true;
        peer.submitted = index == 1 && _payloadTimeSyncSuppressed;
        if (index == 0) _onboardTimeSyncObservation.start();
        qCInfo(RoukePayloadLog) << "ROUKE_TIME_SYNC peer-online"
            << (index == 0 ? "osdk" : "psdk") << "cycle" << peer.cycle;
    }
    peer.lastSeen.start();
}

void RoukePayloadController::_updateTimeSyncPeerState()
{
    if (!_startupTimeSyncEnabled || !available()) return;
    // Allow normal readyRead delivery before declaring a peer disconnected.
    if (_socket.hasPendingDatagrams()) {
        _timeSyncPeerTimer.start(1);
        return;
    }
    for (std::size_t index = 0; index < _timeSyncPeers.size(); ++index) {
        auto &peer = _timeSyncPeers[index];
        if (peer.online && !_timeSyncPeerOnline(index)) {
            peer.online = false;
            qCInfo(RoukePayloadLog) << "ROUKE_TIME_SYNC peer-offline"
                << (index == 0 ? "osdk" : "psdk") << "cycle" << peer.cycle;
        }
    }
    _scheduleStartupTimeSync();
    _timeSyncPeerTimer.start(1000);
}

void RoukePayloadController::_updateStartupTimeSyncProbe()
{
    if (!_startupTimeSyncEnabled || !available()) {
        _startupTimeSyncProbeTimer.stop();
        _timeSyncPeerTimer.stop();
    } else if (!_startupTimeSyncProbeTimer.isActive()) {
        // Read-only discovery continues after synchronization to identify the
        // next communication cycle, including aircraft powered on later.
        _startupTimeSyncProbeTimer.start();
        _timeSyncPeerTimer.start(1000);
    }
}

void RoukePayloadController::_probeStartupTimeSyncPeers()
{
    _updateStartupTimeSyncProbe();
    if (!_startupTimeSyncProbeTimer.isActive()) return;
    // Register this socket's return address with the standalone computer
    // service. It starts periodic OSDK heartbeats after receiving get_version.
    QString error;
    (void) _writeCommand(QStringLiteral("get_version"), {}, &error, QStringLiteral("osdk"), kOnboardTimeSyncPort);
    // Also teaches the original router this socket's return endpoint.
    (void) _writeCommand(QStringLiteral("get_version"), {}, &error);
}

void RoukePayloadController::_scheduleStartupTimeSync()
{
    _updateStartupTimeSyncProbe();
    if (!_startupTimeSyncEnabled || _startupTimeSyncQueued || !available()) return;
    bool needed = !_onboardRouteProbeSent;
    for (std::size_t index = 0; index < _timeSync.size(); ++index) {
        needed = needed || _startupTimeSyncReady(index);
    }
    if (!needed) return;
    _startupTimeSyncQueued = true;
    const quint64 configurationSerial = _configurationSerial;
    // Finish the current receive batch before sending. Its frames cannot
    // acknowledge a request that was not yet submitted when they arrived.
    QTimer::singleShot(0, this, [this, configurationSerial]() {
        if (configurationSerial != _configurationSerial) return;
        // Receive queued heartbeats/old ACKs through readyRead before sending.
        // Reading here could consume data ahead of its pending socket event.
        if (_socket.hasPendingDatagrams()) {
            _startupTimeSyncQueued = false;
            QTimer::singleShot(1, this, [this, configurationSerial]() {
                if (_configurationSerial == configurationSerial) _scheduleStartupTimeSync();
            });
            return;
        }
        _startupTimeSyncQueued = false;
        if (!available()) return;
        if (!_onboardRouteProbeSent) {
            _onboardRouteProbeSent = true;
            _probeStartupTimeSyncPeers();
        }
        for (std::size_t index = 0; index < _timeSync.size(); ++index) {
            if (!_startupTimeSyncReady(index)) continue;
            const quint16 remotePort = index == 0 ? _automaticOnboardTimeSyncPort() : _port;
            _timeSyncPeers[index].submitted = true;
            const QString target = index == 0 ? QStringLiteral("osdk") : QStringLiteral("psdk");
            qCInfo(RoukePayloadLog) << "ROUKE_TIME_SYNC target" << target << "trigger"
                << (index == 0 ? (remotePort == _port ? "online-payload-present" : "online-direct") : "online-payload")
                << "cycle" << _timeSyncPeers[index].cycle << "remotePort" << remotePort;
            (void) _synchronizeTime(target, QDateTime::currentDateTime(), remotePort);
            if (configurationSerial != _configurationSerial) return;
        }
    });
}

bool RoukePayloadController::synchronizeTime(const QString &target, const QDateTime &localTime)
{
    // Initial detection and later liveness events own route selection. A
    // button click only uses the cached route; it never probes the payload.
    if (target == QStringLiteral("osdk") && _onboardTimeSyncPort == 0) return false;
    return _synchronizeTime(target, localTime, target == QStringLiteral("osdk") ? _onboardTimeSyncPort : _port);
}

bool RoukePayloadController::_synchronizeTime(const QString &target, const QDateTime &localTime, quint16 remotePort)
{
    if (target != QStringLiteral("osdk") && target != QStringLiteral("psdk")) return false;
    auto &state = _timeSync[target == QStringLiteral("osdk") ? 0 : 1];
    if (state.status == QStringLiteral("pending")) return false;
    if (!localTime.isValid() || localTime.date().year() < 1 || localTime.date().year() > 9999) {
        state.status = QStringLiteral("failed");
        state.message = tr("The ground station date and time are invalid.");
        emit stateChanged();
        return false;
    }
    const QDate date = localTime.date();
    const QTime time = localTime.time();
    const QJsonObject data{{QStringLiteral("year"), date.year()}, {QStringLiteral("month"), date.month()},
                          {QStringLiteral("day"), date.day()}, {QStringLiteral("hour"), time.hour()},
                          {QStringLiteral("minute"), time.minute()}, {QStringLiteral("second"), time.second()}};
    QString error;
    state.time = localTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss t"));
    state.remotePort = remotePort;
    if (!_writeCommand(QStringLiteral("time_sync"), data, &error, target, state.remotePort)) {
        state.status = QStringLiteral("failed");
        state.message = error;
        emit stateChanged();
        return false;
    }
    // A complete new submission starts its own confirmation attempt. An
    // earlier timeout or interrupted send must not mask this attempt's ACK.
    state.uncertain = false;
    ++state.serial;
    state.status = QStringLiteral("pending");
    state.message = tr("Waiting for the device to confirm time synchronization.");
    state.timer->start();
    qCInfo(RoukePayloadLog) << "ROUKE_TIME_SYNC target" << target
        << "result pending serial" << state.serial << "localTime" << state.time
        << "peer" << _host.toString() << "remotePort" << state.remotePort << "payloadResponding" << _responding;
    emit stateChanged();
    return true;
}

void RoukePayloadController::_handleTimeSyncAck(const QJsonObject &object, const TimeSyncSerials &serials,
                                               quint16 sourcePort)
{
    const QString source = object.value(QStringLiteral("source")).toString();
    const std::size_t index = source == QStringLiteral("osdk") ? 0 : 1;
    auto &state = _timeSync[index];
    if (object.value(QStringLiteral("type")).toString() != QStringLiteral("ack")
        || state.status != QStringLiteral("pending") || serials[index] != state.serial
        || sourcePort != state.remotePort) return;
    state.timer->stop();
    const int code = object.value(QStringLiteral("code")).toInt(-1);
    if (state.uncertain) {
        state.status = QStringLiteral("uncertain");
        state.message = tr("A response arrived after an earlier unconfirmed request. Check the device time.");
    } else if (code == 0) {
        state.status = QStringLiteral("success");
        state.message = tr("Time synchronization confirmed by the device.");
    } else {
        state.status = QStringLiteral("failed");
        state.message = tr("The device rejected time synchronization.");
    }
    qCInfo(RoukePayloadLog) << "ROUKE_TIME_SYNC target" << source
        << "result" << state.status << "code" << code << "serial" << state.serial << "remotePort" << sourcePort;
    _scheduleStartupTimeSync();
    emit stateChanged();
}

bool RoukePayloadController::takePhoto()
{
    return sendCommand(QStringLiteral("lr1_take_photo"));
}

QString RoukePayloadController::_recordingEndpointKey() const
{
    return QStringLiteral("%1:%2/%3").arg(_host.toString()).arg(_port).arg(_payloadAddress);
}

bool RoukePayloadController::recordingStopRequired() const
{
    return _recordingIntents.value(_recordingEndpointKey()).stopRequired;
}

bool RoukePayloadController::setRecording(bool recording)
{
    if (!recording && pending()) {
        auto &intent = _recordingIntents[_recordingEndpointKey()];
        intent.stopRequired = true;
        intent.stopRequested = true;
        // A user stop must survive an outstanding start/photo/focus ACK.
        // Do not enqueue a second stop behind an already pending stop.
        _recordingStopQueued = _pendingCommand != QStringLiteral("lr1_record")
            || _pendingData.value(QStringLiteral("action")).toInt() != 1;
        _lastError.clear();
        emit stateChanged();
        return true;
    }
    return sendCommand(QStringLiteral("lr1_record"), {{QStringLiteral("action"), recording ? 0 : 1}});
}

void RoukePayloadController::_sendQueuedStop()
{
    if (!_recordingStopQueued) return;
    _recordingStopQueued = false;
    (void) setRecording(false);
}

bool RoukePayloadController::switchView()
{
    // Confirm LR1 on the first press. A timeout keeps the next press on the same target.
    if (_viewRetryTarget) return setView(_viewRetryTarget);
    return setView(_viewKnown && _viewType == 4 ? 5 : 4);
}

bool RoukePayloadController::setView(int viewType)
{
    if (viewType != 4 && viewType != 5) {
        _setError(tr("Rouke view must be LR1 (4) or OV2735 (5)."));
        return false;
    }
    return sendCommand(QStringLiteral("lr1_switch_view"), {{QStringLiteral("view_type"), viewType}});
}

int RoukePayloadController::focusMode() const
{
    // MF is the power-on default. Only a successful SET populates cameraParameters.
    if (_uncertainCommands.contains(QStringLiteral("lr1_focus_mode"))) return -1;
    return _cameraParameters.value(QStringLiteral("focusMode"), kFocusManual).toInt();
}

bool RoukePayloadController::toggleFocusMode()
{
    const bool retry = _focusModeRetryTarget == kFocusAutoSingle || _focusModeRetryTarget == kFocusManual;
    const int target = retry ? _focusModeRetryTarget
                             : (focusMode() == kFocusAutoSingle ? kFocusManual : kFocusAutoSingle);
    return setCameraParameter(QStringLiteral("focusMode"), target);
}

bool RoukePayloadController::autoFocus()
{
    // M400 3.1.10 only supports AF_S, AF_A and AF_C.
    const int mode = focusMode();
    if (mode < 0 || mode > 2) return false;
    return sendCommand(QStringLiteral("lr1_focus"));
}

bool RoukePayloadController::saveFocusValue()
{
    // M400 3.1.19 saves the lens position on the payload with an empty data object.
    return sendCommand(QStringLiteral("lr1_save_focus_value"));
}

bool RoukePayloadController::requestSdCardStatus()
{
    if (_sdCardQueryPending) return false;
    QString error;
    if (!_writeCommand(QStringLiteral("get_sdcard_capacity"), {}, &error)) {
        _sdCardError = error;
        _sdCardFreshnessTimer.stop();
        _setSdCardState(false, false);
        return false;
    }
    ++_sdCardRequestSerial;
    qCDebug(RoukePayloadTraceLog) << "ROUKE_TX_PENDING cmd get_sdcard_capacity lane storage serial" << _sdCardRequestSerial;
    _sdCardQueryPending = true;
    _sdCardError.clear();
    _sdCardQueryTimer.start();
    return true;
}

void RoukePayloadController::_setSdCardState(bool known, bool inserted)
{
    inserted = known && inserted;
    if (_sdCardStatusKnown == known && _sdCardInserted == inserted) return;
    _sdCardStatusKnown = known;
    _sdCardInserted = inserted;
    emit stateChanged();
}

void RoukePayloadController::_setTofDistance(bool known, int meters)
{
    if (!known) {
        _tofFreshnessTimer.stop();
        meters = 0;
    }
    if (_tofDistanceKnown == known && _tofDistanceMeters == meters) return;
    _tofDistanceKnown = known;
    _tofDistanceMeters = meters;
    emit tofDistanceChanged();
}

void RoukePayloadController::_handleSdCardAck(const QJsonObject &object, quint64 sdCardSerial)
{
    if (!_sdCardQueryPending || sdCardSerial != _sdCardRequestSerial) return;
    _sdCardQueryPending = false;
    _sdCardQueryTimer.stop();
    const auto data = object.value(QStringLiteral("data")).toObject();
    const auto total = data.value(QStringLiteral("total_capacity"));
    const auto free = data.value(QStringLiteral("free_capacity"));
    const auto validCapacity = [](const QJsonValue &value) {
        const double number = value.toDouble(-1);
        // JSON numbers must be exact nonnegative integers. Capacity is MB,
        // and the vendor's long is not assumed to be a 32-bit signed int.
        return value.isDouble() && std::isfinite(number) && number >= 0
            && number <= 9007199254740991.0 && std::floor(number) == number;
    };
    const bool valid = object.value(QStringLiteral("code")).toInt(-1) == 0
        && validCapacity(total) && validCapacity(free) && total.toDouble() > 0
        && free.toDouble() <= total.toDouble();
    if (!valid) {
        // The protocol defines no absent-card code. A refusal, zero capacity
        // or malformed reply is unknown, never proof that the slot is empty.
        _sdCardError = QStringLiteral("Rouke SD card capacity could not be confirmed.");
        _sdCardFreshnessTimer.stop();
        _setSdCardState(false, false);
        return;
    }
    _sdCardError.clear();
    _sdCardFreshnessTimer.start();
    _setSdCardState(true, true);
}

QString RoukePayloadController::pendingParameter() const
{
    const auto *parameter = parameterForCommand(_pendingCommand);
    return parameter ? QString::fromLatin1(parameter->key) : QString();
}

bool RoukePayloadController::setCameraParameter(const QString &key, const QVariant &value)
{
    const auto *parameter = parameterForKey(key);
    const QJsonValue jsonValue = QJsonValue::fromVariant(value);
    if (!parameter || !validParameterValue(*parameter, jsonValue)) {
        _setError(tr("Invalid Rouke camera parameter or integer value: %1.").arg(key));
        return false;
    }
    QJsonObject data{{QString::fromLatin1(parameter->field), jsonValue.toInt()}};
    if (parameter->operation) data.insert(QString::fromLatin1(parameter->operation), 1);
    return sendCommand(QString::fromLatin1(parameter->command), data);
}

bool RoukePayloadController::setPhotoCaptureMode(bool tofEnabled)
{
    if (!available() || !responding()) {
        _setError(tr("Wait for the Rouke payload to respond before switching photo capture mode."));
        return false;
    }
    if (pending() || _recordingStopQueued) {
        _setError(tr("Wait for the pending Rouke command acknowledgement."));
        return false;
    }
    const quint64 session = _configurationSerial;
    _photoCaptureModeStep = PhotoCaptureModeStep::Mode;
    _photoCaptureModeTof = tofEnabled;
    if (_sendCameraCommand(QStringLiteral("lr1_photo_mode"),
                           {{QStringLiteral("mode"), tofEnabled ? 1 : 0}}, true)) return true;
    if (session == _configurationSerial) {
        _photoCaptureModeStep = PhotoCaptureModeStep::Idle;
        _scheduleParameterRead();
        emit stateChanged();
    }
    return false;
}

bool RoukePayloadController::_advancePhotoCaptureMode(const QString &command, bool success)
{
    if (!photoCaptureModePending()) return success;
    const QString expected = _photoCaptureModeStep == PhotoCaptureModeStep::Mode
        ? QStringLiteral("lr1_photo_mode") : QStringLiteral("lr1_trigger_photo");
    if (command != expected) return success;
    const QString key = _photoCaptureModeStep == PhotoCaptureModeStep::Mode
        ? QStringLiteral("photoMode") : QStringLiteral("triggerPhoto");
    const int target = _photoCaptureModeTof ? 1 : 0;
    if (success && _cameraParameters.value(key).toInt() != target) {
        _lastError = tr("Rouke reported %1 as %2 after requesting %3.")
                        .arg(key).arg(_cameraParameters.value(key).toInt()).arg(target);
        success = false;
    }
    if (!success || !available() || !responding()
        || _photoCaptureModeStep == PhotoCaptureModeStep::Trigger) {
        _photoCaptureModeStep = PhotoCaptureModeStep::Idle;
        return success;
    }
    // Reserve the camera lane through both ACKs. State-change observers and
    // queued initialization reads must not insert another write between them.
    const quint64 session = _configurationSerial;
    _photoCaptureModeStep = PhotoCaptureModeStep::Trigger;
    if (!_sendCameraCommand(QStringLiteral("lr1_trigger_photo"),
                            {{QStringLiteral("enable"), _photoCaptureModeTof ? 1 : 0}}, true)
        && session == _configurationSerial) {
        _photoCaptureModeStep = PhotoCaptureModeStep::Idle;
    }
    return success;
}

void RoukePayloadController::_handlePhotoCaptureResult(quint64 requestSerial)
{
    // A split result that began before the latest 3.1.5 write belongs to the previous cycle.
    if (requestSerial < _lastTriggerRequestSerial) return;

    const QString command = QStringLiteral("lr1_trigger_photo");
    const QString key = QStringLiteral("triggerPhoto");
    const bool triggerPending = _pendingCommand == command;
    const bool changed = _cameraParameters.value(key, -1).toInt() != 0;
    // M400 3.1.30 confirms the final switch state, even if the enable ACK is still in flight.
    _cameraParameters.insert(key, 0);
    if (_uncertainCommands.remove(command) && _lastTriggerRequestSerial == _requestSerial) {
        _lastError.clear();
    }
    if (triggerPending) {
        _commandTimer.stop();
        _pendingCommand.clear();
        _pendingData = {};
        _photoCaptureModeStep = PhotoCaptureModeStep::Idle;
        _sendQueuedStop();
        _scheduleParameterRead();
    }
    qCDebug(RoukePayloadTraceLog) << "ROUKE_RX cmd push_takephoto_result triggerPhoto 0";
    emit stateChanged();
    if (changed || triggerPending) emit photoCaptureCompleted();
}

bool RoukePayloadController::requestCameraParameter(const QString &key)
{
    const auto *parameter = parameterForKey(key);
    if (!parameter || !parameter->readCommand) {
        _setError(tr("Reading this Rouke camera parameter is not supported: %1.").arg(key));
        return false;
    }
    QJsonObject data;
    if (parameter->operation) {
        data.insert(QString::fromLatin1(parameter->operation), 0);
        data.insert(QString::fromLatin1(parameter->field), 0);
    }
    return sendCommand(QString::fromLatin1(parameter->readCommand), data);
}

void RoukePayloadController::initializeCameraParameters()
{
    _initializeParameterStage(1);
    if (_responding) _initializeParameterStage(4);
}

void RoukePayloadController::notifyVideoFrameReceived()
{
    if (_parameterInitializationStages) _initializeParameterStage(2);
}

void RoukePayloadController::_initializeParameterStage(int stage)
{
    if (!available() || (_parameterInitializationStages & stage)) return;
    // Consume the event before queuing work. Responses/reconnects must not
    // repeatedly start a failed initialization round.
    _parameterInitializationStages |= stage;
    for (const auto &parameter : kCameraParameters) {
        if (parameter.readCommand) _queueParameterRead(QString::fromLatin1(parameter.key), InitializationRead);
    }
}

void RoukePayloadController::refreshCameraParameters()
{
    if (!available()) return;
    for (const auto &parameter : kCameraParameters) {
        if (parameter.readCommand) _queueParameterRead(QString::fromLatin1(parameter.key), ManualRead);
    }
}

void RoukePayloadController::cancelCameraParameterRefresh()
{
    // Page closure may cancel a user batch, never initialization or write
    // verification. An in-flight request retains its ACK and deadline.
    const QStringList keys = _parameterReadQueue;
    for (const QString &key : keys) {
        const int reasons = _parameterReadReasons.value(key) & ~ManualRead;
        if (reasons) _parameterReadReasons.insert(key, reasons);
        else {
            _parameterReadReasons.remove(key);
            _parameterReadQueue.removeAll(key);
        }
    }
}

void RoukePayloadController::_queueParameterRead(const QString &key, int reason)
{
    const auto *parameter = parameterForKey(key);
    if (!available() || !parameter || !parameter->readCommand) return;
    if (reason == InitializationRead && _cameraParameters.contains(key)) return;
    if (pending() && parameterForCommand(_pendingCommand) == parameter
        && isParameterRead(*parameter, _pendingCommand, _pendingData)) return;
    if (!_parameterReadReasons.contains(key)) _parameterReadQueue.append(key);
    _parameterReadReasons.insert(key, _parameterReadReasons.value(key) | reason);
    _scheduleParameterRead();
}

void RoukePayloadController::_scheduleParameterRead()
{
    if (available() && !pending() && !_recordingStopQueued && !_parameterReadQueue.isEmpty()) {
        _parameterReadTimer.start();
    }
}

void RoukePayloadController::_dispatchParameterRead()
{
    if (!available() || pending() || _recordingStopQueued) return;
    while (!_parameterReadQueue.isEmpty()) {
        const QString key = _parameterReadQueue.takeFirst();
        const int reasons = _parameterReadReasons.take(key);
        if (reasons == InitializationRead && _cameraParameters.contains(key)) continue;
        // Pop before sending: signals may reenter and change the endpoint or
        // add another batch. Failed sends consume this attempt without retry.
        const quint64 session = _configurationSerial;
        if (!requestCameraParameter(key) && session == _configurationSerial) {
            if (_parameterVerification.value(key).toString() == QStringLiteral("verifying")) {
                _parameterVerification.insert(key, QStringLiteral("unverified"));
                emit stateChanged();
            }
            _scheduleParameterRead();
        }
        return;
    }
}

void RoukePayloadController::_finishParameterVerification(const QString &command, bool success, bool validReadReport)
{
    const auto *parameter = parameterForCommand(command);
    if (!parameter || success) return;
    const QString key = QString::fromLatin1(parameter->key);
    const QString state = _parameterVerification.value(key).toString();
    if (!state.isEmpty() && !(validReadReport && state == QStringLiteral("mismatch"))) {
        _parameterVerification.insert(key, QStringLiteral("unverified"));
    }
}

void RoukePayloadController::_invalidateParameter(const QString &command)
{
    const auto *parameter = parameterForCommand(command);
    if (parameter) {
        const QString key = QString::fromLatin1(parameter->key);
        _cameraParameters.remove(key);
        if (_parameterVerification.contains(key)) _parameterVerification.insert(key, QStringLiteral("unverified"));
    }
    if (command == QStringLiteral("lr1_focus") || command == QStringLiteral("lr1_focus_mode")) {
        // A mode change may have reached the camera before the ACK was lost;
        // autofocus can then move the lens even though the mode is unknown.
        _cameraParameters.remove(QStringLiteral("focusValue"));
        _verificationTargets.remove(QStringLiteral("focusValue"));
        if (_parameterVerification.contains(QStringLiteral("focusValue"))) {
            _parameterVerification.insert(QStringLiteral("focusValue"), QStringLiteral("unverified"));
        }
    }
}

bool RoukePayloadController::_applyParameterAck(const QString &command, const QJsonObject &request,
                                               const QJsonObject &response)
{
    const auto *parameter = parameterForCommand(command);
    if (!parameter) return true;
    const QString field = QString::fromLatin1(parameter->field);
    const QString key = QString::fromLatin1(parameter->key);
    const bool reading = isParameterRead(*parameter, command, request);
    // A successful setter with the documented empty data acknowledges its
    // submitted value. A getter must contain the actual value. Never turn a
    // missing/malformed getter response into zero or the submitted placeholder.
    const QJsonValue value = response.contains(field) ? response.value(field)
        : reading ? QJsonValue() : request.value(field);
    if (!(reading ? validParameterReportValue(*parameter, value) : validParameterValue(*parameter, value))) {
        if (!reading) _cameraParameters.remove(key);
        _lastError = tr("Rouke returned a missing or invalid value for %1; device state is unknown.").arg(key);
        return false;
    }
    if (!reading && parameter->readCommand && _parameterInitializationStages) {
        // A setter ACK is not the verification report. Preserve the previous
        // confirmed value until the forced GET reports the actual camera value.
        _verificationTargets.insert(key, request.value(field).toInt());
        _parameterVerification.insert(key, QStringLiteral("verifying"));
        _queueParameterRead(key, VerificationRead);
        return true;
    }
    _cameraParameters.insert(key, value.toInt());
    if (reading && _parameterVerification.contains(key)) {
        if (key == QStringLiteral("iso") && _verificationTargets.contains(key)) {
            // The submitted index and reported ISO have different domains.
            // A valid report does not verify their undocumented mapping or
            // clear any earlier write uncertainty.
            _parameterVerification.insert(key, QStringLiteral("reported"));
            return true;
        }
        if (_verificationTargets.contains(key) && _verificationTargets.value(key) != value.toInt()) {
            _parameterVerification.insert(key, QStringLiteral("mismatch"));
            _lastError = tr("Rouke reported %1 as %2 after requesting %3.")
                            .arg(key).arg(value.toInt()).arg(_verificationTargets.value(key));
            return false;
        }
        _parameterVerification.insert(key, QStringLiteral("verified"));
    }
    if (key == QStringLiteral("focusMode")) {
        // A mode transition can move the lens independently of a raw value
        // previously read or set. Read it again before presenting it as current.
        _cameraParameters.remove(QStringLiteral("focusValue"));
        if (_parameterInitializationStages) {
            _verificationTargets.remove(QStringLiteral("focusValue"));
            _parameterVerification.insert(QStringLiteral("focusValue"), QStringLiteral("verifying"));
            _queueParameterRead(QStringLiteral("focusValue"), VerificationRead);
        }
    }
    return true;
}

bool RoukePayloadController::sendGimbalSpeed(int yaw, int pitch, int roll)
{
    if (!RoukeGimbalSpeed::isValid(yaw) || !RoukeGimbalSpeed::isValid(pitch)
        || !RoukeGimbalSpeed::isValid(roll)) {
        _gimbalError = tr("Rouke speed must be 0 or have a magnitude between 35 and 525.");
        emit stateChanged();
        return false;
    }
    // The payload applies signed integer division by 35. Send exact steps so
    // the wire values describe the requested direction and effective level.
    yaw = RoukeGimbalSpeed::quantize(yaw);
    pitch = RoukeGimbalSpeed::quantize(pitch);
    roll = RoukeGimbalSpeed::quantize(roll);
    QString error;
    const bool wasActive = _speedMayBeActive;
    // Retain the stop obligation even if a nonzero frame is partially written.
    if (yaw || pitch || roll) _speedMayBeActive = true;
    if (!_writeCommand(QStringLiteral("gimbal_speed_ctrl"),
                       {{QStringLiteral("yaw_speed"), yaw},
                        {QStringLiteral("pitch_speed"), pitch},
                        {QStringLiteral("roll_speed"), roll}}, &error)) {
        _gimbalError = error;
        emit stateChanged();
        return false;
    }
    _speedMayBeActive = yaw || pitch || roll;
    if (_speedMayBeActive && !wasActive) _speedErrorNotified = false;
    // No pending command, retry, request serial change, or camera error reset.
    return true;
}

bool RoukePayloadController::centerGimbal()
{
    if (_gimbalCenterPending) return false;
    if (_speedMayBeActive && !sendGimbalSpeed(0, 0, 0)) {
        _gimbalCenterStatus = QStringLiteral("failed");
        emit stateChanged();
        return false;
    }
    QString error;
    if (!_writeCommand(QStringLiteral("gimbal_center"), {}, &error)) {
        _gimbalCenterStatus = QStringLiteral("failed");
        qCWarning(RoukePayloadLog) << "Rouke centering send failed:" << error;
        emit stateChanged();
        return false;
    }
    ++_centerSerial;
    qCDebug(RoukePayloadTraceLog) << "ROUKE_TX_PENDING cmd gimbal_center lane center serial" << _centerSerial;
    _gimbalCenterPending = true;
    _gimbalCenterStatus = QStringLiteral("pending");
    _gimbalError.clear();
    _gimbalCenterTimer.start();
    emit stateChanged();
    return true;
}

void RoukePayloadController::_observeRawDatagram(const QNetworkDatagram &datagram)
{
    // Diagnostic-only parser: the business path below still rejects a foreign
    // peer before parsing and retains its length/address/route gates.
    const QByteArray bytes = datagram.data();
    mavlink_message_t rx{};
    mavlink_status_t parser{};
    const bool portMatches = datagram.senderPort() == _port || datagram.senderPort() == kOnboardTimeSyncPort;
    const bool peerMatches = datagram.senderAddress() == _host && portMatches;
    for (int index = 0; index < bytes.size(); ++index) {
        mavlink_message_t message{};
        mavlink_status_t status{};
        if (mavlink_frame_char_buffer(&rx, &parser, static_cast<uint8_t>(bytes.at(index)), &message, &status)
            != MAVLINK_FRAMING_OK) continue;
        const auto sample = _rawTrace.observe(message, _receiveDiagnosticAge.elapsed(), peerMatches);
        if (!sample.log) continue;
        mavlink_vk_payload_data_relay_t relay{};
        mavlink_msg_vk_payload_data_relay_decode(&message, &relay);
        const QString decision = datagram.senderAddress() != _host ? QStringLiteral("peer-address")
            : !portMatches ? QStringLiteral("peer-port")
            : relay.data_len < 1 || relay.data_len > 128 ? QStringLiteral("data-length")
            : QStringLiteral("outer-pass");
        const QString context = QStringLiteral(" peer=%1:%2 localPort=%3 peerMatch=%4 expectedPayload=%5 decision=%6")
            .arg(datagram.senderAddress().toString()).arg(datagram.senderPort()).arg(_socket.localPort())
            .arg(peerMatches).arg(_payloadAddress).arg(decision);
        const int wireLength = int(message.len) + MAVLINK_NUM_NON_PAYLOAD_BYTES
            + ((message.incompat_flags & MAVLINK_IFLAG_SIGNED) ? MAVLINK_SIGNATURE_BLOCK_LEN : 0);
        // Extract the bytes actually read, including untrimmed trailing zeros
        // and the received checksum. Re-encoding may change MAVLink length.
        const QByteArray wire = index + 1 >= wireLength ? bytes.mid(index + 1 - wireLength, wireLength) : QByteArray{};
        for (const QString &line : _rawTrace.sampleLines(sample, message, QStringLiteral("payload"),
                                                       _configurationSerial, context, wire)) {
            qCDebug(RoukePayloadRawLog).noquote() << line;
        }
    }
}

void RoukePayloadController::_readDatagrams()
{
    while (_socket.hasPendingDatagrams()) {
        const QNetworkDatagram datagram = _socket.receiveDatagram();
        if (!_enabled) continue;
        if (RoukePayloadRawLog().isDebugEnabled()) _observeRawDatagram(datagram);
        ++_receiveDiagnostics.datagrams;
        _receiveDiagnostics.bytes += static_cast<quint64>(datagram.data().size());
        _lastUdpAge.restart();
        _lastUdpSource = datagram.senderAddress();
        _lastUdpSourcePort = datagram.senderPort();
        if (datagram.senderAddress() != _host) {
            ++_receiveDiagnostics.rejectedAddress;
            continue;
        }
        if (datagram.senderPort() != _port && datagram.senderPort() != kOnboardTimeSyncPort) {
            ++_receiveDiagnostics.rejectedPort;
            continue;
        }
        ++_receiveDiagnostics.matchedDatagrams;
        _lastPeerAge.restart();
        // UDP preserves boundaries. Reject partial MAVLink packets instead of
        // joining bytes from unrelated datagrams into a fabricated message.
        _rxStatus = {};
        _rxMessage = {};
        const quint64 configurationSerial = _configurationSerial;
        const quint64 requestSerial = _requestSerial;
        const quint64 centerSerial = _centerSerial;
        const quint64 sdCardSerial = _sdCardRequestSerial;
        const TimeSyncSerials timeSyncSerials{{_timeSync[0].serial, _timeSync[1].serial}};
        bool completeMavlink = false;
        for (const char byte : datagram.data()) {
            mavlink_message_t message{};
            mavlink_status_t status{};
            const auto framing = mavlink_frame_char_buffer(
                &_rxMessage, &_rxStatus, static_cast<uint8_t>(byte), &message, &status);
            if (framing == MAVLINK_FRAMING_BAD_CRC || framing == MAVLINK_FRAMING_BAD_SIGNATURE) {
                ++_receiveDiagnostics.badMavlink;
            } else if (framing == MAVLINK_FRAMING_OK) {
                completeMavlink = true;
                if (!_onboardTransportReady && datagram.senderPort() == _port
                    && datagram.senderPort() != kOnboardTimeSyncPort
                    && message.msgid != MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY) {
                    // Only CRC-valid traffic returned to this socket by the
                    // configured box is recorded as transport evidence. It
                    // does not gate the computer's startup time-sync attempt.
                    _onboardTransportReady = true;
                    qCInfo(RoukePayloadLog) << "ROUKE_TIME_SYNC onboard-transport-ready"
                        << "peer" << _host.toString() << _port << "mavlinkId" << message.msgid;
                }
                _handleMessage(message, requestSerial, centerSerial, sdCardSerial, timeSyncSerials, datagram.senderPort());
                if (_configurationSerial != configurationSerial) break;
            }
        }
        if (_configurationSerial == configurationSerial && !completeMavlink) {
            ++_receiveDiagnostics.noCompleteMavlink;
        }
    }
}

void RoukePayloadController::_handleMessage(const mavlink_message_t &message, quint64 requestSerial,
                                           quint64 centerSerial, quint64 sdCardSerial,
                                           const TimeSyncSerials &timeSyncSerials, quint16 sourcePort)
{
    // This endpoint serves OSDK discovery and clock acknowledgements. Its sender IDs
    // do not change the ground station's own MAVLink identity or router rules.
    if (sourcePort == kOnboardTimeSyncPort
        && (message.magic != MAVLINK_STX || message.msgid != MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY
            || message.sysid != kOnboardTimeSyncSystemId || message.compid != kOnboardTimeSyncComponentId)) {
        ++_receiveDiagnostics.rejectedRoute;
        return;
    }
    if (message.magic != MAVLINK_STX || message.msgid != MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY) {
        ++_receiveDiagnostics.otherMavlink;
        const quint64 key = quint64(message.msgid) | (quint64(message.sysid) << 24)
            | (quint64(message.compid) << 32) | (quint64(message.magic) << 40);
        auto &headers = _receiveDiagnostics.otherMavlinkHeaders;
        if (headers.contains(key) || headers.size() < kMaxOtherMavlinkHeaders) ++headers[key];
        else ++_receiveDiagnostics.otherMavlinkHeaderOverflow;
        return;
    }
    ++_receiveDiagnostics.relayMavlink;
    _lastRelayAge.restart();
    mavlink_vk_payload_data_relay_t relay{};
    mavlink_msg_vk_payload_data_relay_decode(&message, &relay);
    if (_receiveDiagnostics.relayMavlink == 1) {
        qCDebug(RoukePayloadTraceLog).noquote()
            << QStringLiteral("ROUKE_RX_RELAY_FIRST session=%1 peer=%2:%3 localPort=%4 msgid=%5 sys=%6 comp=%7 seq=%8 len=%9 payload=%10 reserve=%11 dataLen=%12")
                   .arg(_configurationSerial).arg(_host.toString()).arg(sourcePort).arg(_socket.localPort())
                   .arg(message.msgid).arg(message.sysid).arg(message.compid).arg(message.seq).arg(message.len)
                   .arg(relay.payload_addr).arg(relay.reserve).arg(relay.data_len);
    }
    const quint64 key = (quint64(sourcePort) << 32) | (quint64(relay.payload_addr) << 16)
        | (quint64(message.sysid) << 8) | message.compid;
    // The vendor confirms reserve is unused. It is recorded for diagnostics,
    // but does not carry framing or acceptance semantics on receive.
    if (relay.data_len == 0
        || relay.data_len > RoukeProtocol::MaxRelayDataLength) {
        ++_receiveDiagnostics.invalidRelay;
        _responseStreams.remove(key);
        return;
    }
    for (auto it = _responseStreams.begin(); it != _responseStreams.end();) {
        if (it->lastFragment.hasExpired(kPartialFrameTimeoutMs)) {
            ++_receiveDiagnostics.expiredStreams;
            it = _responseStreams.erase(it);
        }
        else ++it;
    }
    if (!_responseStreams.contains(key) && _responseStreams.size() >= kMaxResponseStreams) {
        ++_receiveDiagnostics.streamLimit;
        return;
    }
    auto &stream = _responseStreams[key];
    stream.lastFragment.start();
    struct Response {
        QJsonObject object;
        quint64 requestSerial;
        quint64 centerSerial;
        quint64 sdCardSerial;
        TimeSyncSerials timeSyncSerials;
        QStringList traceFragments;
    };
    QList<Response> responses;
    // Stamp each inner frame at its start, rather than at its final fragment.
    // This allows camera, center and storage ACKs to coexist without clearing the
    // shared receive stream or accepting a stale split acknowledgement.
    for (int index = 0; index < relay.data_len; ++index) {
        const int buffered = stream.decoder.bufferedSize();
        if (!buffered) {
            stream.requestSerial = requestSerial;
            stream.centerSerial = centerSerial;
            stream.sdCardSerial = sdCardSerial;
            stream.timeSyncSerials = timeSyncSerials;
            stream.traceFragments.clear();
        }
        if (RoukePayloadTraceLog().isDebugEnabled() && (index == 0 || !buffered)) {
            if (stream.traceFragments.size() < 32) {
                stream.traceFragments.append(QStringLiteral("seq=%1,data_len=%2")
                    .arg(message.seq).arg(relay.data_len));
            } else if (stream.traceFragments.size() == 32) {
                stream.traceFragments.append(QStringLiteral("further-fragments-omitted"));
            }
        }
        const auto objects = stream.decoder.append(QByteArray(1, static_cast<char>(relay.data[index])));
        if (objects.isEmpty() && stream.decoder.bufferedSize() < buffered + 1) {
            // Includes bad framing/JSON/envelopes and discarded noise; this
            // counts parser resynchronizations, not complete invalid frames.
            ++_receiveDiagnostics.innerResyncs;
            // Invalid bytes were discarded and a new header may have begun.
            stream.requestSerial = requestSerial;
            stream.centerSerial = centerSerial;
            stream.sdCardSerial = sdCardSerial;
            stream.timeSyncSerials = timeSyncSerials;
        }
        for (const auto &object : objects) {
            responses.append({object, stream.requestSerial, stream.centerSerial, stream.sdCardSerial,
                              stream.timeSyncSerials, stream.traceFragments});
        }
    }
    if (!stream.decoder.hasPendingData()) _responseStreams.remove(key);
    const quint64 configurationSerial = _configurationSerial;
    for (const auto &response : responses) {
        _handleFrame(response.object, relay.payload_addr, response.requestSerial, response.centerSerial,
                     response.sdCardSerial, response.traceFragments, response.timeSyncSerials, sourcePort);
        if (_configurationSerial != configurationSerial) break;
    }
}

void RoukePayloadController::_handleFrame(const QJsonObject &object, uint16_t payloadAddress,
                                        quint64 requestSerial, quint64 centerSerial, quint64 sdCardSerial,
                                        const QStringList &traceFragments, const TimeSyncSerials &timeSyncSerials,
                                        quint16 sourcePort)
{
    ++_receiveDiagnostics.innerFrames;
    const QString source = object.value(QStringLiteral("source")).toString();
    const QString command = object.value(QStringLiteral("cmd")).toString();
    const QString type = object.value(QStringLiteral("type")).toString();
    const bool isAck = type == QStringLiteral("ack");
    const bool accepted = object.value(QStringLiteral("code")).toInt(-1) == 0;
    const bool isPush = type == QStringLiteral("req") && accepted;
    const bool timeSync = command == QStringLiteral("time_sync");
    const bool boxTimeAck = source == QStringLiteral("osdk") && timeSync && isAck;
    const bool versionAck = command == QStringLiteral("get_version") && isAck;
    const bool boxVersionAck = source == QStringLiteral("osdk") && versionAck;
    const bool heartbeat = command == QStringLiteral("heartbeat") && isPush;
    const bool boxHeartbeat = source == QStringLiteral("osdk") && heartbeat;
    const bool tofPush = command == QStringLiteral("push_ranging_result");
    const bool photoResult = command == QStringLiteral("push_takephoto_result");
    if ((sourcePort == kOnboardTimeSyncPort && !boxTimeAck && !boxVersionAck && !boxHeartbeat)
        || (source != QStringLiteral("psdk") && !boxTimeAck && !boxHeartbeat && !boxVersionAck)
        || object.value(QStringLiteral("target")).toString() != QStringLiteral("msdk")) {
        ++_receiveDiagnostics.rejectedRoute;
        return;
    }
    if ((tofPush || photoResult) && !isPush) return;
    const QJsonValue distance = object.value(QStringLiteral("data")).toObject().value(QStringLiteral("distance"));
    if (tofPush) {
        // M400 3.1.31 forwarded to msdk reports integer metres, including zero.
        const double meters = distance.toDouble(-1);
        if (!distance.isDouble() || !std::isfinite(meters) || std::floor(meters) != meters
            || meters < 0 || meters > std::numeric_limits<int>::max()) return;
    }
    if (source == QStringLiteral("psdk")) _discoveredPayloadAddress = payloadAddress;
    // Discovery is informational only; never guess or auto-assign an address.
    if (_payloadAddress < 0 || payloadAddress != _payloadAddress) {
        ++_receiveDiagnostics.rejectedPayload;
        emit stateChanged();
        return;
    }
    ++_receiveDiagnostics.matchedFrames;
    _lastMatchedFrameAge.restart();
    const bool wasResponding = _responding;
    // AI-box time ACKs must not make a disconnected payload appear online or
    // trigger its camera initialization reads.
    if (source == QStringLiteral("psdk")) {
        _responding = true;
        _onboardTimeSyncPort = _port;
        _responseTimer.start(kResponseTimeoutMs);
        if (_parameterInitializationStages) _initializeParameterStage(4);
    }
    // The independent service heartbeat owns the computer's online cycle;
    // router traffic and version replies have their own command semantics.
    if (boxHeartbeat && sourcePort == kOnboardTimeSyncPort) {
        _noteTimeSyncPeer(0);
    }
    if (source == QStringLiteral("psdk") && heartbeat) _noteTimeSyncPeer(1);
    _scheduleStartupTimeSync();
    if (photoResult) {
        _handlePhotoCaptureResult(requestSerial);
        return;
    }
    if (tofPush) {
        _tofFreshnessTimer.start();
        _setTofDistance(true, distance.toInt());
        // Telemetry has its own notification and never completes a command.
        if (!wasResponding) emit stateChanged();
        return;
    }
    if (boxHeartbeat) {
        qCDebug(RoukePayloadTraceLog) << "ROUKE_RX cmd heartbeat source osdk" << "payloadAddress" << payloadAddress;
        return;
    }
    if (versionAck) {
        // Even a rejected version query proves device communication, but it
        // cannot acknowledge a time-sync or any pending camera operation.
        emit stateChanged();
        return;
    }
    if (timeSync) {
        qCDebug(RoukePayloadTraceLog) << "ROUKE_RX cmd time_sync source" << source
            << "ack" << isAck
            << "code" << object.value(QStringLiteral("code")).toInt(-1)
            << "payloadAddress" << payloadAddress << "fragments" << traceFragments;
        _handleTimeSyncAck(object, timeSyncSerials, sourcePort);
        emit stateChanged();
        return;
    }
    bool trace = RoukePayloadTraceLog().isDebugEnabled();
    if (trace && command == QStringLiteral("gimbal_speed_ctrl")) {
        trace = !_rxSpeedTraceElapsed.isValid() || _rxSpeedTraceElapsed.hasExpired(1000)
            || accepted != _lastTracedSpeedAccepted;
        if (trace) {
            _rxSpeedTraceElapsed.start();
            _lastTracedSpeedAccepted = accepted;
        }
    }
    if (trace) {
        const bool storage = command == QStringLiteral("get_sdcard_capacity");
        const bool center = command == QStringLiteral("gimbal_center");
        const bool speed = command == QStringLiteral("gimbal_speed_ctrl");
        const quint64 frameSerial = storage ? sdCardSerial : center ? centerSerial : speed ? 0 : requestSerial;
        const quint64 currentSerial = storage ? _sdCardRequestSerial : center ? _centerSerial : speed ? 0 : _requestSerial;
        const bool lanePending = storage ? _sdCardQueryPending : center ? _gimbalCenterPending
            : !speed && pending() && command == _pendingCommand;
        qCDebug(RoukePayloadTraceLog) << "ROUKE_RX cmd" << traceCommand(command)
            << "ack" << isAck << "accepted" << accepted << "code" << object.value(QStringLiteral("code")).toInt(-1)
            << "payloadAddress" << payloadAddress
            << "lane" << (storage ? "storage" : center ? "center" : speed ? "speed" : "camera")
            << "frameSerial" << frameSerial << "currentSerial" << currentSerial
            << "pendingMatch" << (lanePending && frameSerial == currentSerial)
            << "fields" << traceFields(command, object.value(QStringLiteral("data")).toObject())
            << "fragments" << traceFragments;
    }
    if (isAck && command == QStringLiteral("get_sdcard_capacity")) {
        _handleSdCardAck(object, sdCardSerial);
        emit stateChanged(); // Also publish endpoint liveness for unknown capacity.
        return;
    }
    if (isAck && command == QStringLiteral("gimbal_speed_ctrl")) {
        if (!accepted) {
            const QString detail = object.value(QStringLiteral("msg")).toString();
            _gimbalError = detail.isEmpty() ? tr("Rouke rejected command %1.").arg(command) : detail;
            if (!_speedErrorNotified) {
                _speedErrorNotified = true; // Set before the receiver can send a stop.
                emit gimbalControlError();
            }
        }
        emit stateChanged();
        return;
    }
    if (isAck && command == QStringLiteral("gimbal_center")) {
        const bool wasPending = _gimbalCenterPending;
        const bool lateAckExpected = _gimbalCenterStatus == QStringLiteral("timeout");
        if ((!wasPending && !lateAckExpected) || centerSerial != _centerSerial) {
            // The validated frame refreshed liveness even though it cannot
            // complete this request. Return immediately after publishing: a
            // state observer may synchronously start a new center request.
            emit stateChanged();
            return;
        }
        _gimbalCenterPending = false;
        _gimbalCenterTimer.stop();
        const bool earlierOutcomeUncertain = _uncertainCommands.contains(command);
        // Every center request has the same empty data and target. A valid ACK
        // confirms receipt of that command even after an earlier timeout. It
        // does not identify which request was acknowledged or prove arrival.
        // The serial check above still rejects pre-request partial frames.
        _gimbalCenterStatus = accepted ? QStringLiteral("success") : QStringLiteral("failed");
        _gimbalError.clear();
        if (accepted) _uncertainCommands.remove(command);
        else qCWarning(RoukePayloadLog) << "Rouke centering rejected:"
            << object.value(QStringLiteral("code")) << object.value(QStringLiteral("msg"));
        qCDebug(RoukePayloadTraceLog) << "ROUKE_RX_RESULT cmd" << traceCommand(command)
            << "success" << accepted << "earlierOutcomeUncertain" << earlierOutcomeUncertain;
        emit stateChanged();
        // A late ACK updates the receipt shown to the user. The timeout has
        // already completed the controller action, so do not finish it twice.
        if (wasPending) emit gimbalCenterFinished(accepted);
        return;
    }
    if (!isAck
        || command != _pendingCommand || !pending() || requestSerial != _requestSerial) {
        if (isAck) ++_receiveDiagnostics.unmatchedCommandAcks;
        emit stateChanged();
        return;
    }
    const auto *parameter = parameterForCommand(command);
    const bool parameterRead = parameter && isParameterRead(*parameter, command, _pendingData);
    const QJsonObject responseData = object.value(QStringLiteral("data")).toObject();
    const bool viewCommand = command == QStringLiteral("lr1_switch_view");
    const bool focusModeCommand = command == QStringLiteral("lr1_focus_mode");
    const auto mismatchesTarget = [&](const QString &field) {
        return responseData.contains(field) && responseData.value(field) != _pendingData.value(field);
    };
    if (accepted && ((viewCommand && mismatchesTarget(QStringLiteral("view_type")))
                     || (focusModeCommand && mismatchesTarget(QStringLiteral("mode"))))) {
        ++_receiveDiagnostics.unmatchedCommandAcks;
        emit stateChanged();
        return;
    }
    const bool mismatchedReadOperation = parameterRead && qstrcmp(parameter->key, "iso") == 0
        && responseData.contains(QStringLiteral("action"))
        && responseData.value(QStringLiteral("action")) != QJsonValue(0);
    const bool validReadReport = parameterRead
        && !mismatchedReadOperation
        && validParameterReportValue(*parameter, responseData.value(QString::fromLatin1(parameter->field)));
    const bool delayedReadPossible = _possiblyDelayedReadCommands.contains(command);
    if (parameterRead
        && (mismatchedReadOperation
            || (accepted && (_uncertainCommands.contains(command) || delayedReadPossible) && !validReadReport))) {
        ++_receiveDiagnostics.ignoredReadReports;
        qCDebug(RoukePayloadTraceLog) << "ROUKE_RX_IGNORED cmd" << traceCommand(command)
            << "reason" << (mismatchedReadOperation ? "read-operation-does-not-match"
                                                   : "ambiguous-read-without-valid-value");
        // GET and SET share command names for ISO, white balance and image
        // size. An empty delayed SET ACK must not consume a later GET or turn
        // its placeholder into zero. Keep waiting for a real reported value;
        // the existing deadline still bounds this request.
        emit stateChanged();
        return;
    }
    if (accepted && parameter && !parameterRead && delayedReadPossible
        && !_uncertainCommands.contains(command) && !responseData.isEmpty()) {
        const QString field = QString::fromLatin1(parameter->field);
        const QJsonValue reportedValue = responseData.value(field);
        // ISO/WB/image-size GET and SET ACKs both carry a value. After an
        // earlier GET timed out, a different value could be its late reply;
        // it must not complete this SET or replace the submitted target.
        // An equal value is only a matching target report, not transaction
        // proof. Empty setter ACK compatibility remains unchanged.
        if (!validParameterValue(*parameter, reportedValue)
            || reportedValue != _pendingData.value(field)) {
            ++_receiveDiagnostics.ignoredReadReports;
            qCDebug(RoukePayloadTraceLog) << "ROUKE_RX_IGNORED cmd" << traceCommand(command)
                << "reason delayed-read-does-not-match-write-target";
            emit stateChanged();
            return;
        }
    }
    _commandTimer.stop();
    const QJsonObject data = _pendingData;
    _pendingCommand.clear();
    _pendingData = {};
    const bool recordingCommand = command == QStringLiteral("lr1_record");
    const bool recordingStart = data.value(QStringLiteral("action")).toInt(-1) == 0;
    // All outstanding uncertain requests being STOP makes a later STOP ACK
    // unambiguous in outcome. An uncertain START can still masquerade as that
    // ACK, so that case retains the existing endpoint-session protection.
    const bool sameDirectionStopRetry = recordingCommand && !recordingStart
        && !_recordingStartOutcomeUncertain;
    const bool sameViewRetry = viewCommand && _viewRetryTarget != 0
        && data.value(QStringLiteral("view_type")).toInt() == _viewRetryTarget;
    // Explicit mode echoes were checked against the request above. An empty
    // ACK after a timeout can only settle a retry of the same mode.
    const bool matchingFocusMode = focusModeCommand
        && (responseData.contains(QStringLiteral("mode"))
            || (_focusModeRetryTarget >= 0 && data.value(QStringLiteral("mode")).toInt(-1) == _focusModeRetryTarget));
    // A valid read result reports a value even after an earlier request timed
    // out. Without transaction IDs it cannot prove which request produced the
    // report or the outcome of any write. Retain the command's uncertainty for
    // future SET/action ACKs instead of permanently disabling all reads too.
    bool success = accepted && (!_uncertainCommands.contains(command)
                                || sameDirectionStopRetry || sameViewRetry || matchingFocusMode || validReadReport);
    if (accepted && !success) {
        if (!parameterRead) _invalidateParameter(command);
        if (focusModeCommand) {
            _focusModeRetryTarget = data.value(QStringLiteral("mode")).toInt(-1);
            _lastError = tr("Focus mode unconfirmed. Retry the same mode.");
        } else {
            _lastError = tr("Rouke acknowledged %1 after an earlier timeout or partial send. Without a transaction ID, device state remains unknown until a new endpoint session.").arg(command);
        }
    } else if (!accepted) {
        if (recordingCommand && recordingStart && _pendingStartCreatedIntent
            && !_uncertainCommands.contains(command)
            && !_recordingIntents.value(_recordingEndpointKey()).stopRequested) {
            _recordingIntents.remove(_recordingEndpointKey());
        }
        const QString detail = object.value(QStringLiteral("msg")).toString();
        _lastError = detail.isEmpty() ? tr("Rouke rejected command %1.").arg(command) : detail;
    } else {
        _lastError.clear();
        if (focusModeCommand) {
            _uncertainCommands.remove(command);
            _focusModeRetryTarget = -1;
        }
        if (command == QStringLiteral("lr1_record")) {
            _recording = recordingStart;
            _recordingKnown = true;
            if (!recordingStart) {
                _recordingIntents.remove(_recordingEndpointKey());
                _uncertainCommands.remove(command);
            }
        } else if (viewCommand) {
            _viewType = data.value(QStringLiteral("view_type")).toInt();
            _viewKnown = true;
            _viewRetryTarget = 0;
            _uncertainCommands.remove(command);
        } else if (command == QStringLiteral("lr1_take_photo")) {
            ++_photoCount;
        } else if (command == QStringLiteral("lr1_focus")) {
            _cameraParameters.remove(QStringLiteral("focusValue"));
            if (_parameterInitializationStages) {
                _verificationTargets.remove(QStringLiteral("focusValue"));
                _parameterVerification.insert(QStringLiteral("focusValue"), QStringLiteral("verifying"));
                _queueParameterRead(QStringLiteral("focusValue"), VerificationRead);
            }
        }
        success = _applyParameterAck(command, data, responseData);
    }
    // A legal unequal report has its own mismatch state; other failed reads
    // cannot retain a previous verified marker for the latest refresh attempt.
    _finishParameterVerification(command, success, accepted && validReadReport);
    if (QString *status = _programCommandStatus(command)) {
        *status = success ? QStringLiteral("success")
            : accepted ? QStringLiteral("uncertain") : QStringLiteral("failed");
    }
    _pendingStartCreatedIntent = false;
    success = _advancePhotoCaptureMode(command, success);
    qCDebug(RoukePayloadTraceLog) << "ROUKE_RX_RESULT cmd" << traceCommand(command)
        << "success" << success << "writeOutcomeUncertain" << _uncertainCommands.contains(command)
        << "parameterKnown" << (parameter && _cameraParameters.contains(QString::fromLatin1(parameter->key)));
    _sendQueuedStop();
    _scheduleParameterRead();
    emit stateChanged();
    emit commandFinished(command, success);
}

void RoukePayloadController::_gimbalCenterTimeout()
{
    if (!_gimbalCenterPending) return;
    _logTimeoutDiagnostics(QStringLiteral("gimbal_center"));
    _gimbalCenterPending = false;
    const QString command = QStringLiteral("gimbal_center");
    _uncertainCommands.insert(command);
    _gimbalCenterStatus = QStringLiteral("timeout");
    emit stateChanged();
    emit gimbalCenterFinished(false);
}

void RoukePayloadController::_timeout()
{
    const QString command = _pendingCommand;
    if (command.isEmpty()) return;
    _commandTimer.stop();
    _logTimeoutDiagnostics(command);
    if (command == QStringLiteral("lr1_record")
        && _pendingData.value(QStringLiteral("action")).toInt(-1) == 0) {
        _recordingStartOutcomeUncertain = true;
    }
    _pendingStartCreatedIntent = false;
    const auto *parameter = parameterForCommand(command);
    const bool parameterRead = parameter && isParameterRead(*parameter, command, _pendingData);
    _rememberUncertainRequest(command, _pendingData);
    _pendingCommand.clear();
    _pendingData = {};
    if (command == QStringLiteral("lr1_record")) _recordingKnown = false;
    if (QString *status = _programCommandStatus(command)) *status = QStringLiteral("timeout");
    if (!parameterRead) _invalidateParameter(command);
    _finishParameterVerification(command, false);
    _lastError = tr("No acknowledgement for Rouke command %1; device state is unknown.").arg(command);
    _advancePhotoCaptureMode(command, false);
    _sendQueuedStop();
    _scheduleParameterRead();
    emit stateChanged();
    emit commandFinished(command, false);
}
