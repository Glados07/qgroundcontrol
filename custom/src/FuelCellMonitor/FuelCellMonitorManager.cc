#include "FuelCellMonitorManager.h"

#include "AudioOutput.h"
#include "LinkInterface.h"
#include "MultiVehicleManager.h"
#include "Vehicle.h"
#include "VehicleLinkManager.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace {
constexpr qint64 kStreamTimeoutMs = 1000;
constexpr qint64 kMergeMs = 5000;
constexpr qsizetype kPendingLimit = 64;
}

FuelCellMonitorManager::FuelCellMonitorManager(QObject *parent)
    : QObject(parent)
{
    _clock.start();
    auto *vehicles = MultiVehicleManager::instance();
    _activeVehicleConnection = connect(vehicles, &MultiVehicleManager::activeVehicleChanged,
                                       this, &FuelCellMonitorManager::_bindVehicle);
    _bindVehicle(vehicles->activeVehicle());
    _timer.setInterval(100);
    connect(&_timer, &QTimer::timeout, this, &FuelCellMonitorManager::_poll);
    _timer.start();
}

QVariantList FuelCellMonitorManager::alerts() const
{
    QVariantList result;
    for (const auto &alert : _alerts) {
        result.append(QVariantMap{{QStringLiteral("text"), alert.text},
                                  {QStringLiteral("severity"), _severity(alert.kind)}});
    }
    return result;
}

void FuelCellMonitorManager::dismissAlerts()
{
    if (!_alerts.isEmpty()) {
        _alerts.clear();
        emit alertsChanged();
    }
}

void FuelCellMonitorManager::shutdown()
{
    _timer.stop();
    disconnect(_activeVehicleConnection);
    _bindVehicle(nullptr);
}

bool FuelCellMonitorManager::_live() const
{
    if (!_vehicle || !_vehicle->px4Firmware() || _vehicle->isOfflineEditingVehicle()
        || _vehicle->vehicleLinkManager()->communicationLost()) {
        return false;
    }
    const auto link = _vehicle->vehicleLinkManager()->primaryLink().lock();
    return link && link->isConnected() && !link->isLogReplay();
}

void FuelCellMonitorManager::_bindVehicle(Vehicle *vehicle)
{
    if (vehicle && vehicle == _vehicle) {
        return;
    }
    for (const auto &connection : std::as_const(_vehicleConnections)) {
        disconnect(connection);
    }
    _vehicleConnections.clear();
    _vehicle = vehicle;
    _session = 0;
    _retiredSessions.clear();
    _hasBaseline = false;
    _wasLive = false;
    _deviceConfirmed = false;
    _streamUnavailable = false;
    _lastSnapshotAt = -1;
    _receptionStartedAt = _clock.elapsed();
    _lastPromptAt = -1;
    _lastPromptKind = -1;
    _announced.clear();
    _pendingEvents.clear();
    _alerts.clear();
    if (_vehicle) {
        _vehicleConnections << connect(_vehicle, &QObject::destroyed, this, [this]() { _bindVehicle(nullptr); });
        _vehicleConnections << connect(_vehicle, &Vehicle::mavlinkMessageReceived,
                                       this, &FuelCellMonitorManager::_handleMessage);
        _vehicleConnections << connect(_vehicle, &Vehicle::fuelCellEventReceived,
                                       this, &FuelCellMonitorManager::_handleEvent);
        auto *links = _vehicle->vehicleLinkManager();
        _vehicleConnections << connect(links, &VehicleLinkManager::communicationLostChanged,
                                       this, &FuelCellMonitorManager::_poll);
        _vehicleConnections << connect(links, &VehicleLinkManager::primaryLinkChanged,
                                       this, &FuelCellMonitorManager::_poll);
        _vehicleConnections << connect(links, &VehicleLinkManager::allLinksRemoved,
                                       this, [this](Vehicle *) { _bindVehicle(nullptr); });
    }
    emit alertsChanged();
    _poll();
}

void FuelCellMonitorManager::_beginReception()
{
    _wasLive = true;
    _hasBaseline = false;
    _lastSnapshotAt = -1;
    _deviceConfirmed = false;
    _receptionStartedAt = _clock.elapsed();
    _eventWatermark = 0;
    _announced.clear();
    _pendingEvents.clear();
    _lastPromptAt = -1;
    _lastPromptKind = -1;
}

bool FuelCellMonitorManager::_fresh() const
{
    return _live() && _lastSnapshotAt >= 0 && _clock.elapsed() - _lastSnapshotAt < kStreamTimeoutMs;
}

void FuelCellMonitorManager::_poll()
{
    if (!_live()) {
        const auto link = _vehicle ? _vehicle->vehicleLinkManager()->primaryLink().lock() : nullptr;
        if (link && link->isLogReplay()) {
            dismissAlerts();
        }
        if (_wasLive) {
            _wasLive = false;
            _hasBaseline = false;
            _pendingEvents.clear();
            _streamUnavailable = false;
            _alerts.removeIf([](const Alert &alert) { return alert.kind == StreamLoss; });
            _syncAlerts();
            emit alertsChanged();
        }
        return;
    }
    if (!_wasLive) {
        _beginReception();
    }
    const qint64 last = _lastSnapshotAt >= 0 ? _lastSnapshotAt : _receptionStartedAt;
    if (_clock.elapsed() - last >= kStreamTimeoutMs) {
        _setStreamUnavailable(true);
    }
    _syncAlerts();
}

void FuelCellMonitorManager::_handleMessage(const mavlink_message_t &message)
{
    if (!_live() || message.msgid != MAVLINK_MSG_ID_FUEL_CELL_MONITOR_STATUS
        || message.sysid != _vehicle->id() || message.compid != _vehicle->compId()) {
        return;
    }
    if (!_wasLive) {
        _beginReception();
    }
    mavlink_fuel_cell_monitor_status_t snapshot{};
    mavlink_msg_fuel_cell_monitor_status_decode(&message, &snapshot);
    if (!snapshot.monitor_session_id || snapshot.connection_state > 2 || snapshot.device_state > 15
        || snapshot.link_episode_id > snapshot.transition_seq || snapshot.device_episode_id > snapshot.transition_seq
        || (snapshot.connection_state == 2) != (snapshot.link_episode_id != 0)
        || (snapshot.connection_state == 1 && snapshot.device_state <= 13
            && (snapshot.device_state >= 9) != (snapshot.device_episode_id != 0))) {
        return;
    }
    _acceptSnapshot(snapshot);
}

void FuelCellMonitorManager::_acceptSnapshot(const mavlink_fuel_cell_monitor_status_t &snapshot)
{
    if (_retiredSessions.contains(snapshot.monitor_session_id)) {
        return;
    }
    const bool newSession = _session != snapshot.monitor_session_id;
    if (newSession) {
        if (_session) {
            _retiredSessions.append(_session);
            if (_retiredSessions.size() > 8) {
                _retiredSessions.removeFirst();
            }
        }
        _session = snapshot.monitor_session_id;
        _hasBaseline = false;
        _lastSnapshotAt = -1;
        _announced.clear();
        _alerts.removeIf([](const Alert &alert) { return alert.kind != StreamLoss; });
        emit alertsChanged();
        _lastPromptAt = -1;
        _lastPromptKind = -1;
    }
    const bool first = !_hasBaseline;
    if (!first) {
        // Source time wraps at 32 bits. Identical stale snapshots do not refresh freshness.
        const qint32 elapsed = static_cast<qint32>(snapshot.time_boot_ms - _sourceTime);
        if (elapsed < 0 || snapshot.transition_seq < _snapshotSequence
            || (elapsed == 0 && snapshot.transition_seq == _snapshotSequence)) {
            return;
        }
    }
    if (first) {
        // Only the first snapshot establishes the event cutoff. Later snapshots do not advance it.
        _eventWatermark = snapshot.transition_seq;
        _linkSequence = _deviceSequence = snapshot.transition_seq;
        _hasBaseline = true;
    }
    _sourceTime = snapshot.time_boot_ms;
    _snapshotSequence = snapshot.transition_seq;
    _lastSnapshotAt = _clock.elapsed();
    if (snapshot.transition_seq >= _linkSequence) {
        _linkSequence = snapshot.transition_seq;
        _connectionState = snapshot.connection_state;
        _linkEpisode = snapshot.link_episode_id;
    }
    if (snapshot.transition_seq >= _deviceSequence) {
        _deviceSequence = snapshot.transition_seq;
        _deviceState = snapshot.device_state;
        _deviceEpisode = snapshot.device_episode_id;
        _deviceConfirmed = snapshot.connection_state == 1 && snapshot.device_state <= 13
            && snapshot.transition_seq >= _linkSequence;
    }
    _setStreamUnavailable(false);
    _syncAlerts();
    _announceCurrent(first);
    if (first) {
        const auto pending = std::exchange(_pendingEvents, {});
        for (const auto &event : pending) {
            _handleEvent(event);
        }
    }
}

void FuelCellMonitorManager::_handleEvent(const mavlink_event_t &event)
{
    if (!_live()) {
        return;
    }
    if (!_wasLive) {
        _beginReception();
    }
    FuelCellMonitorProtocol::Transition transition;
    if (!FuelCellMonitorProtocol::decode(event, transition) || _retiredSessions.contains(transition.session)) {
        return;
    }
    if (!_hasBaseline || transition.session != _session) {
        if (_pendingEvents.size() == kPendingLimit) {
            _pendingEvents.removeFirst();
        }
        _pendingEvents.append(event);
        return;
    }
    if (transition.sequence <= _eventWatermark) {
        return;
    }
    _eventWatermark = transition.sequence;
    _applyEvent(transition);
}

void FuelCellMonitorManager::_applyEvent(const FuelCellMonitorProtocol::Transition &transition)
{
    const bool link = transition.domain == FuelCellMonitorProtocol::Link;
    quint32 &sequence = link ? _linkSequence : _deviceSequence;
    if (transition.sequence > sequence) {
        sequence = transition.sequence;
        if (link) {
            _connectionState = transition.state;
            _linkEpisode = transition.episode;
            if (transition.state == 2) _deviceConfirmed = false;
        } else {
            _deviceState = transition.state;
            _deviceEpisode = transition.episode;
            _deviceConfirmed = _connectionState == 1 && transition.state <= 13;
        }
    }
    _syncAlerts();
    if (transition.episode && transition.episode != transition.previousEpisode && !(transition.flags & 2)) {
        const Kind kind = link ? LinkLoss : _deviceKind(transition.state);
        const Kind previous = link ? LinkLoss : _deviceKind(transition.previousState);
        _announce(kind, transition.episode, false, previous != Unconfirmed && previous != kind);
    }
    _announceCurrent();
}

void FuelCellMonitorManager::_announceCurrent(bool history)
{
    if (_linkEpisode) {
        _announce(LinkLoss, _linkEpisode, history);
    }
    if (_deviceEpisode) {
        Kind kind = _deviceKind(_deviceState);
        if (kind == Unconfirmed) {
            kind = _announced.value(_deviceEpisode, Unconfirmed);
        }
        _announce(kind, _deviceEpisode, history);
    }
}

FuelCellMonitorManager::Kind FuelCellMonitorManager::_deviceKind(quint8 state)
{
    if (state == 9 || state == 10) return Fault;
    if (state == 11 || state == 12) return Emergency;
    if (state == 13) return Limited;
    return Unconfirmed;
}

int FuelCellMonitorManager::_severity(Kind kind)
{
    if (kind == Emergency) return MAV_SEVERITY_CRITICAL;
    if (kind == LinkLoss || kind == Fault) return MAV_SEVERITY_ERROR;
    return MAV_SEVERITY_WARNING;
}

void FuelCellMonitorManager::_announce(Kind kind, quint32 episode, bool history, bool force)
{
    if (_announced.contains(episode) && (_announced.value(episode) != Unconfirmed || kind == Unconfirmed)) {
        return;
    }
    _announced.insert(episode, kind);
    if (_announced.size() > 512) {
        quint32 oldest = std::numeric_limits<quint32>::max();
        for (auto it = _announced.cbegin(); it != _announced.cend(); ++it) {
            if (it.key() != _linkEpisode && it.key() != _deviceEpisode) oldest = std::min(oldest, it.key());
        }
        _announced.remove(oldest);
    }
    const qint64 now = _clock.elapsed();
    const bool merge = !force && _lastPromptKind == kind && _lastPromptAt >= 0
        && now - _lastPromptAt < kMergeMs;
    Alert alert{kind, episode, {}, false};
    alert.text = _text(alert, alert.ended);
    // Keep a newer active process visible when an older online transient arrives late.
    const bool keepActive = alert.ended && std::any_of(_alerts.cbegin(), _alerts.cend(), [kind](const Alert &item) {
        return item.kind == kind && !item.ended;
    });
    if (keepActive) {
        if (merge) return;
        _alerts.removeIf([kind](const Alert &item) { return item.kind == kind && item.ended; });
    }
    auto existing = std::find_if(_alerts.begin(), _alerts.end(), [kind, episode](const Alert &alert) {
        return (alert.kind == kind && alert.episode == episode)
            || (alert.kind == Unconfirmed && alert.episode == episode);
    });
    if (!keepActive && existing == _alerts.end()) {
        existing = std::find_if(_alerts.begin(), _alerts.end(), [kind](const Alert &item) { return item.kind == kind; });
    }
    if (merge && existing == _alerts.end()) {
        return; // Closing the earlier prompt does not make a merged recurrence reopen it.
    }
    if (existing == _alerts.end()) {
        _alerts.append(alert);
    } else {
        *existing = alert;
    }
    emit alertsChanged();
    if (history) {
        _vehicle->addFuelCellMessage(static_cast<MAV_SEVERITY>(_severity(kind)), QStringLiteral("当前监测：%1").arg(alert.text));
    }
    if (!merge) {
        _lastPromptAt = now;
        _lastPromptKind = kind;
        if (kind == LinkLoss || kind == Fault || kind == Emergency) {
            AudioOutput::instance()->say(alert.text);
        }
    }
}

QString FuelCellMonitorManager::_text(const Alert &alert, bool &ended) const
{
    if (alert.kind == StreamLoss) {
        ended = !_streamUnavailable;
        return ended ? QStringLiteral("燃料电池监测数据已恢复")
                     : QStringLiteral("燃料电池监测数据超过 1 秒未更新，当前状态不可用");
    }
    const bool link = alert.kind == LinkLoss;
    ended = alert.episode != (link ? _linkEpisode : _deviceEpisode);
    QString text;
    switch (alert.kind) {
    case LinkLoss: text = QStringLiteral("燃料电池控制器 CAN 通信断开"); break;
    case Fault: text = QStringLiteral("燃料电池：故障停机"); break;
    case Emergency: text = QStringLiteral("燃料电池：紧急停机"); break;
    case Limited: text = QStringLiteral("燃料电池：输出电流受限"); break;
    default: text = QStringLiteral("燃料电池：此前设备异常"); break;
    }
    if (ended) {
        return text + (link ? QStringLiteral("（已恢复）") : QStringLiteral("（已退出该状态）"));
    }
    if (!_fresh() || (!link && (!_deviceConfirmed || _connectionState != 1 || _deviceState >= 14))) {
        return text + QStringLiteral("（状态待确认）");
    }
    if (!link && _deviceKind(_deviceState) == alert.kind) {
        return QStringLiteral("燃料电池：%1").arg(FuelCellMonitorProtocol::stateText(_deviceState));
    }
    return text;
}

void FuelCellMonitorManager::_syncAlerts()
{
    bool changed = false;
    for (auto &alert : _alerts) {
        bool ended = false;
        const QString text = _text(alert, ended);
        if (text != alert.text || ended != alert.ended) {
            alert.text = text;
            alert.ended = ended;
            changed = true;
        }
    }
    if (changed) emit alertsChanged();
}

void FuelCellMonitorManager::_setStreamUnavailable(bool unavailable)
{
    if (_streamUnavailable == unavailable) return;
    _streamUnavailable = unavailable;
    if (unavailable) {
        _alerts.removeIf([](const Alert &alert) { return alert.kind == StreamLoss; });
        Alert alert{StreamLoss, 0, {}, false};
        alert.text = _text(alert, alert.ended);
        _alerts.append(alert);
        _vehicle->addFuelCellMessage(MAV_SEVERITY_WARNING, alert.text);
        emit alertsChanged();
    } else {
        _vehicle->addFuelCellMessage(MAV_SEVERITY_INFO, QStringLiteral("燃料电池监测数据已恢复"));
        _syncAlerts();
    }
}
