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
#include "Vehicle.h"
#include "VehicleLinkManager.h"
#include "VideoSettings.h"

#include <QtCore/QLoggingCategory>
#include <QtCore/QSettings>

Q_LOGGING_CATEGORY(FlyViewLinkLog, "gcs.custom.flyviewlink")

namespace {
constexpr quint16 kLocalPort = 14550;
constexpr quint16 kCellularPort = 62154;
const QString kLocalHost = QStringLiteral("192.168.144.125");
const QString kCellularHost = QStringLiteral("119.45.168.211");
using FpvRtspProfile::kLocalVideo;
using FpvRtspProfile::kCellularVideo;
const QString kAutoConnectRecoveryKey = QStringLiteral("CustomFlyViewLink/restoreAutoConnectUDP");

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
    , _linkStatus(linkStatus)
{
    auto autoConnect = SettingsManager::instance()->autoConnectSettings()->autoConnectUDP();
    // A previous process may have exited while it temporarily owned port 14550.
    QSettings settings;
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
            this, [this]() { _updateControlRoute(); });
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

bool FlyViewLinkController::selectProfile(const QString& profile)
{
    return _selectProfile(profile, 0);
}

bool FlyViewLinkController::_selectProfile(const QString& profile, int expectedSystemId)
{
    if (_shutdown || _switching
        || (profile != QStringLiteral("local") && profile != QStringLiteral("cellular"))) {
        return false;
    }
    if (_selectionMade && profile == _selectedProfile && _connected) {
        _applyVideoProfile(true);
        return true;
    }
    const auto automatic = SettingsManager::instance()->autoConnectSettings();
    if (profile == QStringLiteral("local") && automatic->autoConnectUDP()->rawValue().toBool()
        && automatic->udpListenPort()->rawValue().toUInt() == kLocalPort && !defaultAutoConnectIsLocal()) {
        _statusText = tr("Port 14550 is used by another automatic UDP connection");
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
            _statusText = tr("Conflicting UDP link: %1").arg(config->name());
            emit stateChanged();
            return false;
        }
    }

    emit overrideRouteAboutToChange();
    _cellularControlReady = false;
    _selectionMade = true;
    _localSessionSystemId = 0;
    _expectedCellularSystemId = expectedSystemId;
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

    _closingLinks.clear();
    for (const auto& link : links) {
        // Retire a previous single-target UDP profile only during a switch.
        if (!_profileForLink(link).isEmpty() || _isDefaultLocalAutoLink(link)
            || onlyTarget(udpConfiguration(link), kCellularHost, kCellularPort)) {
            _closingLinks.append(link);
        }
    }
    _link.reset();
    for (const auto& link : _closingLinks) {
        link->disconnect();
    }
    qCInfo(FlyViewLinkLog) << "Selecting" << profile
                         << (profile == QStringLiteral("cellular") ? "TCP" : "UDP") << communicationEndpoint();
    emit stateChanged();
    _checkState();
    return true;
}

void FlyViewLinkController::_adoptAvailableLink()
{
    if (_selectionMade || _link || _shutdown) {
        return;
    }
    for (const auto& link : LinkManager::instance()->links()) {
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
    // Video is an independent link. Selecting a profile updates it even when
    // the flight-controller socket cannot open or the aircraft is still off.
    _applyVideoProfile(true);
    SharedLinkConfigurationPtr config;
    if (_selectedProfile == QStringLiteral("cellular")) {
        auto tcp = std::make_shared<TCPConfiguration>(QStringLiteral("4G (Flight View)"));
        tcp->setHost(kCellularHost);
        tcp->setPort(kCellularPort);
        config = tcp;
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
    if (_shutdown || _autoConnectChangedByUser || message.msgid != MAVLINK_MSG_ID_HEARTBEAT) {
        return;
    }
    _adoptAvailableLink();
    if (!_link || link != _link.get() || !link->isConnected() || _phase == Phase::Closing) {
        return;
    }
    mavlink_heartbeat_t heartbeat{};
    mavlink_msg_heartbeat_decode(&message, &heartbeat);
    if (message.sysid == 0 || message.compid != MAV_COMP_ID_AUTOPILOT1 || heartbeat.type == MAV_TYPE_GCS
        || heartbeat.autopilot == MAV_AUTOPILOT_INVALID) {
        return;
    }
    if ((_expectedCellularSystemId && _expectedCellularSystemId != message.sysid)
        || (_targetSystemId && _targetSystemId != message.sysid)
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
    _localSessionSystemId = _selectedProfile == QStringLiteral("local") ? message.sysid : 0;
    _targetSystemId = message.sysid;
    _targetComponentId = message.compid;
    _heartbeatElapsed.restart();
    _linkError = false;
    _connected = true;
    _switching = false;
    _phase = Phase::Idle;
    _statusText = _selectedProfile == QStringLiteral("cellular") && !_selectionMade
        ? tr("Connected; select 4G to enable remote control") : tr("Connected");
    _updateControlRoute();
    if (!wasConnected) {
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
    if (_phase == Phase::Closing) {
        bool allDisconnected = true;
        for (const auto& link : _closingLinks) {
            allDisconnected &= !LinkManager::instance()->containsLink(link.get());
        }
        if (allDisconnected) {
            _createSelectedLink();
        } else if (_phaseElapsed.elapsed() >= _disconnectTimeoutMs) {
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
    if (_connected && (!_heartbeatElapsed.isValid() || _heartbeatElapsed.elapsed() >= _heartbeatTimeoutMs)) {
        _setDisconnected(tr("Flight controller heartbeat lost"));
    }
    _updateControlRoute();
    _checkLocalFailover();
}

void FlyViewLinkController::_checkLocalFailover()
{
    // Only an established local session can be lost. Keep checking after loss
    // because the next valid 0x44 sample may arrive after the heartbeat timeout.
    if (!_localSessionSystemId || _selectedProfile != QStringLiteral("local")
        || _connected || _switching || _ambiguousVehicle || _autoConnectChangedByUser
        || !_linkStatus || !_linkStatus->hasFreshSample()
        || _linkStatus->strengthPercent() > _weakSignalPercent) {
        return;
    }
    // A transient UDP error also clears _connected, even with a live heartbeat.
    if (_link && _heartbeatElapsed.isValid() && _heartbeatElapsed.elapsed() < _heartbeatTimeoutMs) {
        return;
    }
    const auto* vehicle = MultiVehicleManager::instance()->activeVehicle();
    if (vehicle && vehicle->id() != _localSessionSystemId) {
        return;
    }

    // Consume this loss once, including when an existing UDP configuration
    // blocks selection. A fresh local heartbeat arms the next transition.
    const int systemId = _localSessionSystemId;
    _localSessionSystemId = 0;
    qCInfo(FlyViewLinkLog) << "Automatic local to 4G switch: local link lost, system"
                          << systemId << "UniRC 0x44 strength (%)" << _linkStatus->strengthPercent();
    if (!_selectProfile(QStringLiteral("cellular"), systemId)) {
        qCWarning(FlyViewLinkLog) << "Automatic 4G selection blocked:" << _statusText;
    }
}

void FlyViewLinkController::_updateControlRoute()
{
    const auto vehicle = MultiVehicleManager::instance()->activeVehicle();
    const bool ready = !_shutdown && !_autoConnectChangedByUser && _selectedProfile == QStringLiteral("cellular")
        && _connected && !_switching && !_ambiguousVehicle && _link && _link->isConnected()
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

void FlyViewLinkController::_setDisconnected(const QString& status)
{
    if (_cellularControlReady) {
        emit overrideRouteAboutToChange();
    }
    _cellularControlReady = false;
    _connected = false;
    _statusText = status;
    emit stateChanged();
}

void FlyViewLinkController::_fail(const QString& status)
{
    _switching = false;
    _phase = Phase::Idle;
    _setDisconnected(status);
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
    _stateTimer.stop();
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
