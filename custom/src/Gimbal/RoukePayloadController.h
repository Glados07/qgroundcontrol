/****************************************************************************
 * Rouke payload commands over an independent MAVLink 2 UDP endpoint.
 ****************************************************************************/
#pragma once

#include "MAVLinkLib.h"
#include "RoukeProtocol.h"
#include "RoukeRawMavlinkTrace.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtCore/QVariantMap>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QUdpSocket>
#include <array>

class QNetworkDatagram;

class RoukePayloadController : public QObject
{
    Q_OBJECT
public:
    explicit RoukePayloadController(QObject *parent = nullptr);
    void setConfiguration(bool enabled, const QString &host, quint16 port,
                          quint16 localPort, int payloadAddress);
    bool available() const;
    bool responding() const { return _responding; }
    bool pending() const { return !_pendingCommand.isEmpty() || photoCaptureModePending(); }
    bool photoCaptureModePending() const { return _photoCaptureModeStep != PhotoCaptureModeStep::Idle; }
    QString pendingCommand() const { return _pendingCommand; }
    bool recordingStopQueued() const { return _recordingStopQueued; }
    bool recording() const { return _recording; }
    bool recordingKnown() const { return _recordingKnown; }
    // Button direction survives an unconfirmed START/STOP and link loss.
    bool recordingStopRequired() const;
    int viewType() const { return _viewType; }
    bool viewKnown() const { return _viewKnown; }
    int focusMode() const;
    int photoCount() const { return _photoCount; }
    int discoveredPayloadAddress() const { return _discoveredPayloadAddress; }
    QString lastError() const { return _lastError.isEmpty() ? _gimbalError : _lastError; }
    quint16 boundPort() const { return _socket.localPort(); }
    bool gimbalCenterPending() const { return _gimbalCenterPending; }
    // Command acknowledgement only; this does not report the gimbal's position.
    QString gimbalCenterStatus() const { return _gimbalCenterStatus; }
    // Values acknowledged by writes or explicitly reported by reads in this
    // endpoint session. Reads cannot prove which transaction produced a report.
    // Missing keys represent unknown values.
    QVariantMap cameraParameters() const { return _cameraParameters; }
    QVariantMap cameraParameterVerification() const { return _parameterVerification; }
    bool tofDistanceKnown() const { return _tofDistanceKnown; }
    int tofDistanceMeters() const { return _tofDistanceMeters; }
    // Manager starts this workflow once the configured endpoint is available.
    // The controller owns all deduplication and the finite per-session stages.
    void initializeCameraParameters();
    void notifyVideoFrameReceived();
    void refreshCameraParameters();
    void cancelCameraParameterRefresh();
    QString pendingParameter() const;
    bool sdCardStatusKnown() const { return _sdCardStatusKnown; }
    bool sdCardInserted() const { return _sdCardInserted; }
    bool sdCardQueryPending() const { return _sdCardQueryPending; }
    QString sdCardError() const { return _sdCardError; }
    // Read-only telemetry lane; never occupies or clears camera pending/error.
    bool requestSdCardStatus();

    // Each click sends the current local civil time once to the chosen device.
    bool synchronizeTime(const QString &target, const QDateTime &localTime = QDateTime::currentDateTime());
    QVariantMap timeSyncStates() const;
    // One automatic submission per device communication cycle. Computer
    // discovery and payload heartbeats are independent of manual time sync.
    void enableStartupTimeSync();

    bool exitPayloadProgram();
    QString programExitStatus() const { return _programExitStatus; }
    bool restartPayloadProgram();
    QString programRestartStatus() const { return _programRestartStatus; }

    bool takePhoto();
    bool setRecording(bool recording);
    bool switchView();
    bool setView(int viewType);
    bool toggleFocusMode();
    bool autoFocus();
    bool saveFocusValue();
    bool setCameraParameter(const QString &key, const QVariant &value);
    bool setPhotoCaptureMode(bool tofEnabled);
    bool requestCameraParameter(const QString &key);
    bool centerGimbal();
    // Latest velocity setpoint; never waits behind camera or gimbal ACKs.
    // Signed protocol values: 0 stops, magnitudes 35..525 map to levels 1..15.
    // Nonzero values are quantized toward zero to multiples of 35.
    bool sendGimbalSpeed(int yaw, int pitch, int roll = 0);
    // C++ transport entry point for documented commands. One complete inner
    // frame may span several consecutive 53022 messages; UI actions use this too.
    bool sendCommand(const QString &command, const QJsonObject &data = {});

signals:
    void stateChanged();
    void tofDistanceChanged();
    void photoCaptureCompleted();
    void commandFinished(const QString &command, bool success);
    void gimbalCenterFinished(bool success);
    void gimbalControlError();

private:
    bool _sendCameraCommand(const QString &command, const QJsonObject &data, bool photoCaptureModeCommand = false);
    bool _advancePhotoCaptureMode(const QString &command, bool success);
    void _handlePhotoCaptureResult(quint64 requestSerial);
    QString *_programCommandStatus(const QString &command);
    using TimeSyncSerials = std::array<quint64, 2>;
    void _readDatagrams();
    void _observeRawDatagram(const QNetworkDatagram &datagram);
    void _handleMessage(const mavlink_message_t &message, quint64 requestSerial, quint64 centerSerial,
                        quint64 sdCardSerial, const TimeSyncSerials &timeSyncSerials, quint16 sourcePort);
    void _handleFrame(const QJsonObject &object, uint16_t payloadAddress,
                      quint64 requestSerial, quint64 centerSerial, quint64 sdCardSerial,
                      const QStringList &traceFragments, const TimeSyncSerials &timeSyncSerials, quint16 sourcePort);
    bool _writeCommand(const QString &command, const QJsonObject &data, QString *error,
                       const QString &target = QStringLiteral("psdk"), quint16 destinationPort = 0);
    void _handleTimeSyncAck(const QJsonObject &object, const TimeSyncSerials &serials, quint16 sourcePort);
    bool _synchronizeTime(const QString &target, const QDateTime &localTime, quint16 remotePort);
    void _reset(bool preserveTimeSyncResults);
    void _scheduleStartupTimeSync();
    bool _startupTimeSyncReady(std::size_t index) const;
    bool _timeSyncPeerOnline(std::size_t index) const;
    quint16 _automaticOnboardTimeSyncPort() const;
    void _noteTimeSyncPeer(std::size_t index);
    void _updateTimeSyncPeerState();
    void _updateStartupTimeSyncProbe();
    void _probeStartupTimeSyncPeers();
    void _timeout();
    void _gimbalCenterTimeout();
    void _sendQueuedStop();
    void _setError(const QString &error);
    bool _applyParameterAck(const QString &command, const QJsonObject &request,
                            const QJsonObject &response);
    void _invalidateParameter(const QString &command);
    void _setSdCardState(bool known, bool inserted);
    void _setTofDistance(bool known, int meters = 0);
    void _handleSdCardAck(const QJsonObject &object, quint64 sdCardSerial);
    QString _recordingEndpointKey() const;
    void _logTimeoutDiagnostics(const QString &command);
    void _logReceiveDiagnostics(const char *reason, const QString &command = {});
    void _rememberUncertainRequest(const QString &command, const QJsonObject &data);
    enum ParameterReadReason { InitializationRead = 1, ManualRead = 2, VerificationRead = 4 };
    void _initializeParameterStage(int stage);
    void _queueParameterRead(const QString &key, int reason);
    void _dispatchParameterRead();
    void _scheduleParameterRead();
    void _finishParameterVerification(const QString &command, bool success, bool validReadReport = false);

    // Session totals. Explicit tracing samples these even while no packets
    // arrive; timeouts also report them. No per-packet logging at 20 Hz.
    struct ReceiveDiagnostics {
        quint64 datagrams = 0;
        quint64 bytes = 0;
        quint64 rejectedAddress = 0;
        quint64 rejectedPort = 0;
        quint64 matchedDatagrams = 0;
        quint64 badMavlink = 0;
        quint64 noCompleteMavlink = 0;
        quint64 otherMavlink = 0;
        // Count valid outer 53022 packets BEFORE relay/inner-field validation.
        // Datagram counts cannot distinguish a mixed telemetry/relay datagram.
        quint64 relayMavlink = 0;
        // Bounded header-only counts identify other traffic on timeouts.
        QHash<quint64, quint64> otherMavlinkHeaders;
        quint64 otherMavlinkHeaderOverflow = 0;
        quint64 invalidRelay = 0;
        quint64 innerResyncs = 0;
        quint64 expiredStreams = 0;
        quint64 streamLimit = 0;
        quint64 innerFrames = 0;
        quint64 rejectedRoute = 0;
        quint64 rejectedPayload = 0;
        quint64 matchedFrames = 0;
        quint64 unmatchedCommandAcks = 0;
        quint64 ignoredReadReports = 0;
    } _receiveDiagnostics;
    QTimer _receiveDiagnosticTimer;
    QElapsedTimer _receiveDiagnosticAge;
    QElapsedTimer _receiveDiagnosticLastReportAge;
    QElapsedTimer _lastUdpAge;
    QHostAddress _lastUdpSource;
    quint16 _lastUdpSourcePort = 0;
    QElapsedTimer _lastPeerAge;
    QElapsedTimer _lastRelayAge;
    QElapsedTimer _lastMatchedFrameAge;
    quint64 _receiveDiagnosticReport = 0;
    RoukeRawMavlinkTrace _rawTrace;

    QUdpSocket _socket;
    QHostAddress _host;
    quint16 _port = 0;
    quint16 _localPort = 0;
    int _payloadAddress = -1;
    bool _enabled = false;
    bool _responding = false;
    bool _recording = false;
    bool _recordingKnown = false;
    int _viewType = 4;
    bool _viewKnown = false;
    int _viewRetryTarget = 0;
    int _focusModeRetryTarget = -1;
    int _photoCount = 0;
    int _discoveredPayloadAddress = -1;
    QString _lastError;
    QString _gimbalError;
    bool _gimbalCenterPending = false;
    QString _gimbalCenterStatus = QStringLiteral("idle");
    bool _speedMayBeActive = false;
    bool _speedErrorNotified = false;
    QString _pendingCommand;
    enum class PhotoCaptureModeStep { Idle, Mode, Trigger };
    PhotoCaptureModeStep _photoCaptureModeStep = PhotoCaptureModeStep::Idle;
    quint64 _lastTriggerRequestSerial = 0;
    bool _photoCaptureModeTof = false;
    QString _programExitStatus = QStringLiteral("idle");
    QString _programRestartStatus = QStringLiteral("idle");
    QJsonObject _pendingData;
    QVariantMap _cameraParameters;
    QVariantMap _parameterVerification;
    QHash<QString, int> _verificationTargets;
    QStringList _parameterReadQueue;
    QHash<QString, int> _parameterReadReasons;
    QTimer _parameterReadTimer;
    int _parameterInitializationStages = 0;
    bool _recordingStopQueued = false;
    struct RecordingIntent {
        bool stopRequired = false;
        bool stopRequested = false;
    };
    // In-memory obligations belong to the physical camera, not the local UDP
    // socket. Switching away must not send a stop to an unrelated payload.
    QHash<QString, RecordingIntent> _recordingIntents;
    bool _pendingStartCreatedIntent = false;
    bool _recordingStartOutcomeUncertain = false;
    // A timed-out or partially sent request can still have an ambiguous outcome.
    // Without a transaction ID, subsequent same-command ACKs cannot confirm a
    // later write/action outcome. A valid GET may still report a value without
    // clearing this protection.
    QSet<QString> _uncertainCommands;
    // GET cannot change device state, but its delayed value ACK can share a
    // command name with a later SET. Keep that risk separate from write locks.
    QSet<QString> _possiblyDelayedReadCommands;
    QTimer _commandTimer;
    QTimer _responseTimer;
    QTimer _gimbalCenterTimer;
    QTimer _sdCardQueryTimer;
    QTimer _sdCardFreshnessTimer;
    QTimer _tofFreshnessTimer;
    bool _tofDistanceKnown = false;
    int _tofDistanceMeters = 0;
    bool _sdCardQueryPending = false;
    bool _sdCardStatusKnown = false;
    bool _sdCardInserted = false;
    QString _sdCardError;
    struct TimeSyncState {
        QTimer *timer = nullptr;
        QString status = QStringLiteral("idle");
        QString time;
        QString message;
        quint64 serial = 0;
        // Pin each attempt to the route selected at submission, even if the
        // payload goes online/offline while its acknowledgement is in flight.
        quint16 remotePort = 0;
        bool uncertain = false;
    };
    // Index 0 is the onboard computer (osdk); index 1 is the payload (psdk).
    std::array<TimeSyncState, 2> _timeSync;
    bool _startupTimeSyncEnabled = false;
    bool _startupTimeSyncQueued = false;
    QTimer _startupTimeSyncProbeTimer;
    QTimer _timeSyncPeerTimer;
    struct TimeSyncPeer {
        // Monotonic heartbeat age: OSDK comes from the standalone service,
        // PSDK from the payload router. Each peer owns its submission cycle.
        QElapsedTimer lastSeen;
        quint64 cycle = 0;
        bool online = false;
        bool submitted = false;
    };
    std::array<TimeSyncPeer, 2> _timeSyncPeers;
    QElapsedTimer _onboardTimeSyncObservation;
    bool _payloadTimeSyncSuppressed = false;
    QElapsedTimer _payloadMaintenanceQuiet;
    // Manual route selected by payload receive/timeout events. Automatic sync
    // selects an explicit route from its separate heartbeat observation window.
    // Zero means that this endpoint's initial payload detection is in progress.
    quint16 _onboardTimeSyncPort = 0;
    bool _onboardRouteProbeSent = false;
    // Report the first valid router telemetry packet once for diagnostics;
    // this is independent of the startup time-sync submission conditions.
    bool _onboardTransportReady = false;
    // This transport owns its MAVLink sequence/parser state. It must never
    // consume a QGC vehicle channel or alter the flight link's protocol flags.
    mavlink_status_t _txStatus{};
    mavlink_status_t _rxStatus{};
    mavlink_message_t _rxMessage{};
    QElapsedTimer _txSpeedTraceElapsed;
    QElapsedTimer _rxSpeedTraceElapsed;
    bool _lastTracedSpeedZero = true;
    bool _lastTracedSpeedAccepted = true;
    struct ResponseStream {
        RoukeProtocol::StreamDecoder decoder;
        QElapsedTimer lastFragment;
        quint64 requestSerial = 0;
        quint64 centerSerial = 0;
        quint64 sdCardSerial = 0;
        TimeSyncSerials timeSyncSerials{};
        // Only populated while explicit tracing is enabled; bounded even for
        // unusually fragmented frames. Entries contain sequence/length only.
        QStringList traceFragments;
    };
    // Keep the router and direct time service, MAVLink senders and payload
    // addresses separate when reassembling their inner frames.
    QHash<quint64, ResponseStream> _responseStreams;
    quint64 _requestSerial = 0;
    quint64 _centerSerial = 0;
    quint64 _sdCardRequestSerial = 0;
    quint64 _configurationSerial = 0;
};
