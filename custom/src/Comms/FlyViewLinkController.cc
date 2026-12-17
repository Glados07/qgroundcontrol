#include "FlyViewLinkController.h"

#include "../VideoManager/FpvRtspProfile.h"
#include "AutoConnectSettings.h"
#include "LinkManager.h"
#include "MAVLinkProtocol.h"
#include "MultiVehicleManager.h"
#include "SettingsManager.h"
#include "TCPLink.h"
#include "UDPLink.h"
#include "UniRcLinkStatus.h"
#include "UniRcOverridePolicy.h"
#include "Vehicle.h"
#include "VehicleLinkManager.h"
#include "VideoSettings.h"

#include <QtCore/QLoggingCategory>
#include <QtCore/QSettings>

Q_LOGGING_CATEGORY(FlyViewLinkLog, "gcs.custom.flyviewlink")

namespace {
constexpr quint16 kLocalPort = 14550;
constexpr quint16 kCellularPort = 62154;
constexpr int kCellularHandshakeMs = 5000;
const QString kLocalHost = QStringLiteral("192.168.144.125");
const QString kCellularHost = QStringLiteral("119.45.168.211");
using FpvRtspProfile::kLocalVideo;
using FpvRtspProfile::kCellularVideo;
const QString kAutoConnectRecoveryKey = QStringLiteral("CustomFlyViewLink/restoreAutoConnectUDP");
const QString kOverrideRateKey = QStringLiteral("CustomFlyViewLink/overrideRateHz");
const QString kQualityThresholdKey = QStringLiteral("CustomFlyViewLink/qualityThreshold");

SharedLinkConfigurationPtr cellularConfiguration()
{
    auto tcp = std::make_shared<TCPConfiguration>(QStringLiteral("4G (Flight View)"));
    tcp->setHost(kCellularHost);
    tcp->setPort(kCellularPort);
    tcp->setDynamic(true);
    tcp->setProperty("customConnectTimeoutMs", kCellularHandshakeMs);
    tcp->setProperty("customSwitchErrorText", FlyViewLinkController::tr("Switch failed"));
    return tcp;
}

const UDPConfiguration* udpConfiguration(const SharedLinkInterfacePtr& link)
{
    if (!link || link->linkConfiguration()->isForwarding()) {
        return nullptr;
    }
    return qobject_cast<const UDPConfiguration*>(link->linkConfiguration().get());
}

bool onlyTarget(const UDPConfiguration* config, const QString& host, quint16 port)
{
    if (!config || config->targetHosts().size() != 1) {
        return false;
    }
    const auto target = config->targetHosts().first();
    return target->address == QHostAddress(host) && target->port == port;
}

bool isCellularTcp(const SharedLinkInterfacePtr& link)
{
    if (!link || link->linkConfiguration()->isForwarding()) {
        return false;
    }
    const auto tcp = qobject_cast<const TCPConfiguration*>(link->linkConfiguration().get());
    return tcp && tcp->host() == kCellularHost && tcp->port() == kCellularPort;
}

bool defaultAutoConnectIsLocal()
{
    const auto settings = SettingsManager::instance()->autoConnectSettings();
    const QString host = settings->udpTargetHostIP()->rawValue().toString();
    return settings->udpListenPort()->rawValue().toUInt() == kLocalPort
        && (host.isEmpty() || (QHostAddress(host) == QHostAddress(kLocalHost)
            && settings->udpTargetHostPort()->rawValue().toUInt() == kLocalPort));
}
}

FlyViewLinkController::FlyViewLinkController(UniRcLinkStatus* linkStatus, QObject* parent)
    : QObject(parent)
    , _statusText(tr("Not connected"))
    , _overrideRateHz(UniRcOverridePolicy::DefaultFrameRateHz)
    , _linkStatus(linkStatus)
{
    auto autoConnect = SettingsManager::instance()->autoConnectSettings()->autoConnectUDP();
    // A previous process may have exited while it temporarily owned port 14550.
    QSettings settings;
    const int storedRate = settings.value(kOverrideRateKey, _overrideRateHz).toInt();
    if (UniRcOverridePolicy::supportsFrameRate(storedRate)) {
        _overrideRateHz = storedRate;
    }
    bool ok = false;
    const int threshold = settings.value(kQualityThresholdKey, _qualityThreshold).toInt(&ok);
    if (ok && threshold >= -15 && threshold <= 30) {
        _qualityThreshold = threshold;
    }
    if (settings.contains(kAutoConnectRecoveryKey)) {
        autoConnect->setRawValue(settings.value(kAutoConnectRecoveryKey).toBool());
        settings.remove(kAutoConnectRecoveryKey);
        settings.sync();
    }
    if (videoUrl() == kCellularVideo) {
        _selectedProfile = QStringLiteral("cellular");
    }

    connect(MAVLinkProtocol::instance(), &MAVLinkProtocol::messageReceived,
            this, &FlyViewLinkController::_onMessage);
    connect(MultiVehicleManager::instance(), &MultiVehicleManager::activeVehicleChanged,
            this, [this]() { _updateControlRoute(); _checkSignalQuality(); });
    if (_linkStatus) {
        connect(_linkStatus, &UniRcLinkStatus::statusChanged, this, &FlyViewLinkController::_checkSignalQuality);
    }
    connect(SettingsManager::instance()->videoSettings()->rtspUrl(), &Fact::rawValueChanged,
            this, [this]() { emit stateChanged(); });
    connect(autoConnect, &Fact::rawValueChanged, this, [this]() {
        if (_changingAutoConnect || !_autoConnectSuspended) {
            return;
        }
        // A user edit supersedes the saved preference. Never restore over it.
        _autoConnectSuspended = false;
        QSettings settings;
        settings.remove(kAutoConnectRecoveryKey);
        settings.sync();
        if (_selectionMade && defaultAutoConnectIsLocal()) {
            _autoConnectChangedByUser = true;
            _localSessionSystemId = 0;
            _setDisconnected(tr("Automatic UDP connection changed; select the link again"));
        }
    });

    _stateTimer.setInterval(250);
    connect(&_stateTimer, &QTimer::timeout, this, &FlyViewLinkController::_checkState);
    _stateTimer.start();
    _adoptAvailableLink();
}

FlyViewLinkController::~FlyViewLinkController()
{
    shutdown();
}

QString FlyViewLinkController::statusText() const
{
    if (switchFailed()) {
        return tr("Switch failed");
    }
    return _switchNotice.isEmpty() ? _statusText : _switchNotice;
}

QString FlyViewLinkController::videoUrl() const
{
    return SettingsManager::instance()->videoSettings()->rtspUrl()->rawValue().toString();
}

QString FlyViewLinkController::communicationEndpoint() const
{
    const bool cellular = _selectedProfile == QStringLiteral("cellular");
    return QStringLiteral("%1:%2").arg(cellular ? kCellularHost : kLocalHost)
                                 .arg(cellular ? kCellularPort : kLocalPort);
}

QString FlyViewLinkController::_profileForLink(const SharedLinkInterfacePtr& link)
{
    const auto config = udpConfiguration(link);
    if (onlyTarget(config, kLocalHost, kLocalPort)) {
        return QStringLiteral("local");
    }
    if (isCellularTcp(link)) {
        return QStringLiteral("cellular");
    }
    return {};
}

bool FlyViewLinkController::_isDefaultLocalAutoLink(const SharedLinkInterfacePtr& link)
{
    const auto config = udpConfiguration(link);
    return config && config->name() == QStringLiteral("UDP Link (AutoConnect)")
        && config->localPort() == kLocalPort
        && (config->targetHosts().isEmpty() || onlyTarget(config, kLocalHost, kLocalPort));
}

void FlyViewLinkController::setOverrideRateHz(int rate)
{
    if (!UniRcOverridePolicy::supportsFrameRate(rate) || rate == _overrideRateHz) {
        return;
    }
    _overrideRateHz = rate;
    QSettings().setValue(kOverrideRateKey, rate);
    emit overrideRateHzChanged(rate);
}

void FlyViewLinkController::setQualityThreshold(int threshold)
{
    if (threshold < -15 || threshold > 30 || threshold == _qualityThreshold) {
        return;
    }
    _qualityThreshold = threshold;
    QSettings().setValue(kQualityThresholdKey, threshold);
    emit qualityThresholdChanged(threshold);
    _checkSignalQuality();
}

bool FlyViewLinkController::selectProfile(const QString& profile)
{
    if (_shutdown || switching()
        || (profile != QStringLiteral("local") && profile != QStringLiteral("cellular"))) {
        return false;
    }
    _adoptAvailableLink();
    _setWeakSignalPrompt(false);
    _switchNotice.clear();
    if (profile == _selectedProfile && _connected
        && (_selectionMade || profile == QStringLiteral("local"))) {
        _applyVideoProfile(true);
        emit stateChanged();
        return true;
    }
    const auto automatic = SettingsManager::instance()->autoConnectSettings();
    if (profile == QStringLiteral("local") && automatic->autoConnectUDP()->rawValue().toBool()
        && automatic->udpListenPort()->rawValue().toUInt() == kLocalPort && !defaultAutoConnectIsLocal()) {
        _switchNotice = tr("Port 14550 is used by another automatic UDP connection");
        qCWarning(FlyViewLinkLog) << _switchNotice;
        emit stateChanged();
        return false;
    }

    const auto links = LinkManager::instance()->links();
    // A multi-target link can fan RC overrides out to several peers. Leave its
    // ownership with the user and ask them to resolve that configuration first.
    for (const auto& link : links) {
        const auto config = udpConfiguration(link);
        if (!config || onlyTarget(config, kLocalHost, kLocalPort)
            || onlyTarget(config, kCellularHost, kCellularPort) || _isDefaultLocalAutoLink(link)) {
            continue;
        }
        bool containsProfileTarget = false;
        for (const auto& target : config->targetHosts()) {
            containsProfileTarget |= (target->address == QHostAddress(kLocalHost) && target->port == kLocalPort)
                || (target->address == QHostAddress(kCellularHost) && target->port == kCellularPort);
        }
        if (containsProfileTarget || (profile == QStringLiteral("local") && config->localPort() == kLocalPort)) {
            _switchNotice = tr("Conflicting UDP link: %1").arg(config->name());
            qCWarning(FlyViewLinkLog) << _switchNotice;
            emit stateChanged();
            return false;
        }
    }

    // Retain the local transport and its video until the TCP link itself
    // delivers a heartbeat from the aircraft. Use this same socket after handover.
    if (profile == QStringLiteral("cellular") && _selectedProfile == QStringLiteral("local")
        && (_link || _localSessionSystemId)) {
        _startCellularCandidate();
        return true;
    }

    emit overrideRouteAboutToChange();
    _cellularControlReady = false;
    _selectionMade = true;
    _localSessionSystemId = 0;
    _weakSignalHandled = false;
    _autoConnectChangedByUser = false;
    _selectedProfile = profile;
    _switching = true;
    _connected = false;
    _ambiguousVehicle = false;
    _targetSystemId = 0;
    _targetComponentId = 0;
    _heartbeatElapsed.invalidate();
    _phase = Phase::Closing;
    _phaseElapsed.start();
    _statusText = tr("Switching link");
    _suspendDefaultLocalAutoConnect();
    _link.reset();
    _closeProfileLinks();
    qCInfo(FlyViewLinkLog) << "Selecting" << profile
                         << (profile == QStringLiteral("cellular") ? "TCP" : "UDP") << communicationEndpoint();
    emit stateChanged();
    _checkState();
    return true;
}

void FlyViewLinkController::_closeProfileLinks()
{
    _closingLinks.clear();
    for (const auto& link : LinkManager::instance()->links()) {
        if (link == _link) {
            continue;
        }
        // Retire a previous single-target UDP profile only during a switch.
        if (!_profileForLink(link).isEmpty() || _isDefaultLocalAutoLink(link)
            || onlyTarget(udpConfiguration(link), kCellularHost, kCellularPort)) {
            _closingLinks.append(link);
        }
    }
    for (const auto& link : _closingLinks) {
        link->disconnect();
    }
}

void FlyViewLinkController::_startCellularCandidate()
{
    auto config = cellularConfiguration();
    auto* manager = LinkManager::instance();
    _candidateElapsed.start();
    qCInfo(FlyViewLinkLog) << "4G candidate connecting" << kCellularHost << kCellularPort
                          << "timeoutMs" << kCellularHandshakeMs << "localSystemId" << _localSessionSystemId;
    if (manager->createConnectedLink(config)) {
        _candidate = manager->sharedLinkInterfacePointerForLink(config->link());
    }
    if (!_candidate) {
        _discardCandidate(tr("Could not create the communication link"));
        return;
    }
    _switchNotice = tr("Connecting to the 4G server");
    auto* const tcp = _candidate.get();
    // LinkManager may keep a cancelled connection until its worker finishes.
    tcp->setProperty("customPendingCellular", true);
    connect(tcp, &LinkInterface::connected, this, [this, tcp]() {
        if (_candidate.get() == tcp) {
            qCInfo(FlyViewLinkLog) << "4G candidate TCP connected" << _candidateElapsed.elapsed() << "ms";
            _switchNotice = tr("4G connected, waiting for flight controller heartbeat");
            emit stateChanged();
        }
    });
    connect(tcp, &LinkInterface::communicationError, this, [this, tcp](const QString&, const QString& error) {
        if (_candidate.get() == tcp) {
            qCWarning(FlyViewLinkLog) << "4G TCP error" << error;
            _discardCandidate(tr("4G connection failed. Check the ground station's Internet access and server port 62154."));
        }
    });
    connect(tcp, &LinkInterface::disconnected, this, [this, tcp]() {
        if (_candidate.get() == tcp) {
            _discardCandidate(tr("4G server disconnected before the flight controller heartbeat"));
        }
    });
    emit stateChanged();
}

void FlyViewLinkController::_discardCandidate(const QString& notice)
{
    const auto tcp = _candidate;
    _candidate.reset();
    _switchNotice = notice;
    qCInfo(FlyViewLinkLog) << (notice.isEmpty() ? "4G candidate cancelled" : "4G candidate rejected")
                          << notice << "elapsedMs" << _candidateElapsed.elapsed();
    if (tcp && LinkManager::instance()->containsLink(tcp.get())) {
        tcp->disconnect();
    }
    emit stateChanged();
}

void FlyViewLinkController::_confirmCandidate(int systemId)
{
    qCInfo(FlyViewLinkLog) << "4G candidate confirmed" << systemId << "elapsedMs" << _candidateElapsed.elapsed();
    emit overrideRouteAboutToChange();
    _switchNotice.clear();
    _selectionMade = true;
    _localSessionSystemId = 0;
    _weakSignalHandled = false;
    _autoConnectChangedByUser = false;
    _selectedProfile = QStringLiteral("cellular");
    _switching = true;
    _phase = Phase::RetiringLocal;
    _phaseElapsed.start();
    _suspendDefaultLocalAutoConnect();
    _candidate->setProperty("customPendingCellular", false);
    _attachLink(_candidate);
    _candidate.reset();
    _closeProfileLinks();
    _applyVideoProfile(true);
}

void FlyViewLinkController::_adoptAvailableLink()
{
    if (_selectionMade || _link || _shutdown) {
        return;
    }
    for (const auto& link : LinkManager::instance()->links()) {
        if (link->property("customPendingCellular").toBool()) {
            continue;
        }
        const QString profile = _isDefaultLocalAutoLink(link) ? QStringLiteral("local") : _profileForLink(link);
        if (!profile.isEmpty()) {
            _selectedProfile = profile;
            _attachLink(link);
            // Preserve custom video URLs; reconcile the two built-in profiles.
            if (videoUrl() == kLocalVideo || videoUrl() == kCellularVideo) {
                _applyVideoProfile(false);
            }
            emit stateChanged();
            return;
        }
    }
}

void FlyViewLinkController::_attachLink(const SharedLinkInterfacePtr& link)
{
    _link = link;
    _linkError = false;
    _targetSystemId = 0;
    _targetComponentId = 0;
    _heartbeatElapsed.invalidate();
    _connected = false;
    _ambiguousVehicle = false;
    _statusText = link->isConnected() ? tr("Waiting for flight controller heartbeat") : tr("Connecting");
    LinkInterface* const expectedLink = link.get();
    connect(link.get(), &LinkInterface::connected, this, [this, expectedLink]() {
        if (_link.get() != expectedLink || _shutdown) {
            return;
        }
        if (_selectionMade) {
            _applyVideoProfile(true);
        }
        _statusText = tr("Waiting for flight controller heartbeat");
        emit stateChanged();
    });
    connect(link.get(), &LinkInterface::disconnected, this, [this, expectedLink]() {
        if (_link.get() == expectedLink && !_shutdown) {
            if (expectedLink->property("customDisconnectRequested").toBool()) {
                _localSessionSystemId = 0;
            }
            // TCPWorker emits the socket error before its disconnect notification.
            if (!_linkError) {
                _fail(tr("Disconnected; select the link to reconnect"));
            }
            _link.reset();
        }
    });
    connect(link.get(), &LinkInterface::communicationError, this,
            [this, expectedLink](const QString&, const QString& error) {
        if (_link.get() == expectedLink && !_shutdown) {
            _linkError = true;
            _fail(tr("Connection failed: %1").arg(error));
        }
    });
}

void FlyViewLinkController::_createSelectedLink()
{
    _closingLinks.clear();
    // Initial connection and return to local can start video before aircraft power-up.
    _applyVideoProfile(true);
    SharedLinkConfigurationPtr config;
    if (_selectedProfile == QStringLiteral("cellular")) {
        config = cellularConfiguration();
    } else {
        auto udp = std::make_shared<UDPConfiguration>(QStringLiteral("local (Flight View)"));
        udp->setLocalPort(kLocalPort);
        udp->addHost(kLocalHost, kLocalPort);
        config = udp;
    }
    config->setDynamic(true);
    _phase = Phase::Connecting;
    _phaseElapsed.start();
    if (!LinkManager::instance()->createConnectedLink(config)) {
        _fail(tr("Could not create the communication link"));
        return;
    }
    const auto link = LinkManager::instance()->sharedLinkInterfacePointerForLink(config->link());
    if (!link) {
        _fail(tr("Could not create the communication link"));
        return;
    }
    _attachLink(link);
    if (link->isConnected()) {
        _applyVideoProfile(true);
    }
    emit stateChanged();
}

void FlyViewLinkController::_onMessage(LinkInterface* link, const mavlink_message_t& message)
{
    if (_shutdown || !link || message.msgid != MAVLINK_MSG_ID_HEARTBEAT) {
        return;
    }
    _adoptAvailableLink();
    const bool candidate = link == _candidate.get();
    if ((!candidate && (_autoConnectChangedByUser || link != _link.get()))
        || !link->isConnected() || _phase == Phase::Closing) {
        return;
    }
    mavlink_heartbeat_t heartbeat{};
    mavlink_msg_heartbeat_decode(&message, &heartbeat);
    if (message.sysid == 0 || message.compid != MAV_COMP_ID_AUTOPILOT1 || heartbeat.type == MAV_TYPE_GCS
        || heartbeat.autopilot == MAV_AUTOPILOT_INVALID) {
        return;
    }
    if (candidate) {
        const int expected = _localSessionSystemId ? _localSessionSystemId : _targetSystemId;
        if (_candidateElapsed.elapsed() >= _connectTimeoutMs) {
            _discardCandidate(tr("No 4G flight controller heartbeat within 15 seconds"));
            return;
        }
        if (_ambiguousVehicle || (expected && expected != message.sysid)) {
            _discardCandidate(tr("4G flight controller identity does not match local"));
            return;
        }
        _confirmCandidate(message.sysid);
    }
    if ((_targetSystemId && _targetSystemId != message.sysid)
        || (_targetComponentId && _targetComponentId != message.compid)) {
        _localSessionSystemId = 0;
        _ambiguousVehicle = true;
        _fail(tr("Multiple flight controllers detected; check the link routing"));
        return;
    }
    if (_ambiguousVehicle) {
        return;
    }

    const bool wasConnected = _connected;
    if (!wasConnected && _selectedProfile == QStringLiteral("cellular")) {
        _link->linkConfiguration()->setProperty("customSwitchErrorText", QVariant());
    }
    _localSessionSystemId = _selectedProfile == QStringLiteral("local") ? message.sysid : 0;
    _targetSystemId = message.sysid;
    _targetComponentId = message.compid;
    _heartbeatElapsed.restart();
    _linkError = false;
    _connected = true;
    if (_phase != Phase::RetiringLocal) {
        _switching = false;
        _phase = Phase::Idle;
    }
    _statusText = _selectedProfile == QStringLiteral("cellular") && !_selectionMade
        ? tr("Connected; select 4G to enable remote control") : tr("Connected");
    if (!wasConnected && !_candidate) {
        _switchNotice.clear();
    }
    if (_phase == Phase::RetiringLocal) {
        _checkState();
    }
    _updateControlRoute();
    if (!wasConnected) {
        _checkSignalQuality();
        qCInfo(FlyViewLinkLog) << "Flight controller heartbeat on" << _selectedProfile
                             << "system" << _targetSystemId << "component" << _targetComponentId;
        emit stateChanged();
    }
}

void FlyViewLinkController::_checkState()
{
    if (_shutdown) {
        return;
    }
    if (_candidate && _candidateElapsed.elapsed() >= _connectTimeoutMs) {
        _discardCandidate(tr("No 4G flight controller heartbeat within 15 seconds"));
    }
    if (_connected && (!_heartbeatElapsed.isValid() || _heartbeatElapsed.elapsed() >= _heartbeatTimeoutMs)) {
        _setDisconnected(tr("Flight controller heartbeat lost"));
    }
    if (_phase == Phase::Closing || _phase == Phase::RetiringLocal) {
        bool allDisconnected = true;
        for (const auto& link : _closingLinks) {
            allDisconnected &= !LinkManager::instance()->containsLink(link.get());
        }
        if (allDisconnected) {
            if (_phase == Phase::Closing) {
                _createSelectedLink();
            } else {
                _closingLinks.clear();
                _phase = Phase::Idle;
                _switching = false;
                _updateControlRoute();
                emit stateChanged();
            }
        } else if (_phaseElapsed.elapsed() >= _disconnectTimeoutMs) {
            if (_phase == Phase::RetiringLocal) {
                _ambiguousVehicle = true;
            }
            _fail(tr("The previous link is still disconnecting; retry shortly"));
        }
        return;
    }
    if (_link && _link->property("customDisconnectRequested").toBool()) {
        _localSessionSystemId = 0;
    }
    if (_link && !LinkManager::instance()->containsLink(_link.get())) {
        _setDisconnected(tr("Disconnected; select the link to reconnect"));
        _link.reset();
    }
    _adoptAvailableLink();
    if (_phase == Phase::Connecting && _phaseElapsed.elapsed() >= _connectTimeoutMs) {
        _fail(tr("No flight controller heartbeat; check the link"));
        // Leave the socket open so an aircraft powered on later can be found.
    }
    _updateControlRoute();
    _checkSignalQuality();
}

void FlyViewLinkController::_setWeakSignalPrompt(bool visible)
{
    if (_weakSignalPromptVisible != visible) {
        _weakSignalPromptVisible = visible;
        emit weakSignalPromptChanged();
    }
}

void FlyViewLinkController::_checkSignalQuality()
{
    const auto* vehicle = MultiVehicleManager::instance()->activeVehicle();
    const bool local = _selectedProfile == QStringLiteral("local")
        && (_localSessionSystemId || (_link && _link->isConnected()))
        && (!_link || !_link->property("customDisconnectRequested").toBool());
    if (_shutdown || !_linkStatus || !local || _ambiguousVehicle || _autoConnectChangedByUser
        || (vehicle && _localSessionSystemId && vehicle->id() != _localSessionSystemId)) {
        _weakSignalHandled = false;
        _setWeakSignalPrompt(false);
        return;
    }
    // Missing samples cannot open a prompt or re-arm a dismissed one.
    if (switching() || !_linkStatus->hasFreshSample()) {
        return;
    }
    if (_linkStatus->signalQuality() > _qualityThreshold) {
        _weakSignalHandled = false;
        _setWeakSignalPrompt(false);
    } else if (!_weakSignalHandled) {
        _weakSignalHandled = true;
        qCInfo(FlyViewLinkLog) << "Weak local signal prompt" << "quality" << _linkStatus->signalQuality()
                              << "threshold" << _qualityThreshold << "system" << _localSessionSystemId;
        _setWeakSignalPrompt(true);
    }
}

void FlyViewLinkController::respondToWeakSignal(bool confirmed)
{
    if (!_weakSignalPromptVisible) {
        return;
    }
    _checkSignalQuality();
    if (!_weakSignalPromptVisible || switching()) {
        return;
    }
    _setWeakSignalPrompt(false);
    qCInfo(FlyViewLinkLog) << "Weak local signal response" << (confirmed ? "confirmed" : "cancelled");
    if (confirmed) {
        selectProfile(QStringLiteral("cellular"));
    }
}

void FlyViewLinkController::_updateControlRoute()
{
    const auto vehicle = MultiVehicleManager::instance()->activeVehicle();
    const bool ready = !_shutdown && !_autoConnectChangedByUser && _selectedProfile == QStringLiteral("cellular")
        && _connected && !switching() && !_ambiguousVehicle && _link && _link->isConnected()
        && _heartbeatElapsed.isValid() && _heartbeatElapsed.elapsed() < _heartbeatTimeoutMs
        && _selectionMade && isCellularTcp(_link)
        && vehicle && vehicle->id() == _targetSystemId
        && vehicle->defaultComponentId() == _targetComponentId
        && vehicle->vehicleLinkManager()->containsLink(_link.get());
    if (ready == _cellularControlReady) {
        return;
    }
    if (_cellularControlReady) {
        emit overrideRouteAboutToChange();
    }
    _cellularControlReady = ready;
    emit stateChanged();
}

void FlyViewLinkController::_setDisconnected(const QString& status, bool failedSwitch)
{
    if (_cellularControlReady) {
        emit overrideRouteAboutToChange();
    }
    _cellularControlReady = false;
    _connected = false;
    if (!_candidate) {
        _switchNotice = failedSwitch ? status : QString();
    }
    _statusText = status;
    emit stateChanged();
}

void FlyViewLinkController::_fail(const QString& status)
{
    const bool failedSwitch = _switching;
    _switching = false;
    _phase = Phase::Idle;
    _setDisconnected(status, failedSwitch);
    qCWarning(FlyViewLinkLog) << status;
}

void FlyViewLinkController::_applyVideoProfile(bool enableStream)
{
    auto video = SettingsManager::instance()->videoSettings();
    video->rtspUrl()->setRawValue(_selectedProfile == QStringLiteral("cellular") ? kCellularVideo : kLocalVideo);
    if (enableStream) {
        video->videoSource()->setRawValue(VideoSettings::videoSourceRTSP);
        video->streamEnabled()->setRawValue(true);
    }
    qCDebug(FlyViewLinkLog) << "FPV_VIDEO_PROFILE" << _selectedProfile
                            << "uri" << video->rtspUrl()->rawValue().toString()
                            << "enabled" << video->streamEnabled()->rawValue().toBool();
}

void FlyViewLinkController::_suspendDefaultLocalAutoConnect()
{
    auto fact = SettingsManager::instance()->autoConnectSettings()->autoConnectUDP();
    if (_autoConnectSuspended || !defaultAutoConnectIsLocal() || !fact->rawValue().toBool()) {
        return;
    }
    // Native LinkManager recreates the default UDP listener every second. Save
    // its preference before temporarily taking over that one local endpoint.
    QSettings settings;
    settings.setValue(kAutoConnectRecoveryKey, fact->rawValue());
    settings.sync();
    _autoConnectSuspended = true;
    _changingAutoConnect = true;
    fact->setRawValue(false);
    _changingAutoConnect = false;
}

void FlyViewLinkController::_restoreDefaultLocalAutoConnect()
{
    if (!_autoConnectSuspended) {
        return;
    }
    QSettings settings;
    _changingAutoConnect = true;
    SettingsManager::instance()->autoConnectSettings()->autoConnectUDP()->setRawValue(
        settings.value(kAutoConnectRecoveryKey, true).toBool());
    _changingAutoConnect = false;
    _autoConnectSuspended = false;
    settings.remove(kAutoConnectRecoveryKey);
    settings.sync();
}

void FlyViewLinkController::shutdown()
{
    if (_shutdown) {
        return;
    }
    emit overrideRouteAboutToChange();
    _shutdown = true;
    _setWeakSignalPrompt(false);
    _stateTimer.stop();
    if (_candidate) {
        _discardCandidate({});
    }
    _cellularControlReady = false;
    _connected = false;
    _switching = false;
    if (_selectionMade && _link && LinkManager::instance()->containsLink(_link.get())) {
        _link->disconnect();
    }
    _link.reset();
    _closingLinks.clear();
    _restoreDefaultLocalAutoConnect();
}
