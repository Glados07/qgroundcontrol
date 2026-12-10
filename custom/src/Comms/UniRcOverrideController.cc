#include "UniRcOverrideController.h"

#include "MAVLinkProtocol.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QLoggingCategory>
#include <QtGui/QGuiApplication>

#include <utility>

Q_LOGGING_CATEGORY(UniRcOverrideLog, "gcs.custom.communicationlink.rcoverride")

UniRcOverrideController::UniRcOverrideController(QObject *parent) : QObject(parent)
{
    _clock.start();
    _timer.setInterval(UniRcOverridePolicy::PeriodMs);
    _timer.setTimerType(Qt::PreciseTimer);
    connect(&_timer, &QTimer::timeout, this, &UniRcOverrideController::_tick);
    if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        _applicationActive = app->applicationState() == Qt::ApplicationActive;
        connect(app, &QGuiApplication::applicationStateChanged, this, &UniRcOverrideController::_applicationStateChanged);
    }
}

UniRcOverrideController::~UniRcOverrideController() { shutdown(); }

void UniRcOverrideController::setRoute(SharedLinkInterfacePtr link, int targetSystem, int targetComponent, bool enabled)
{
    enabled = enabled && link && link->isConnected() && !link->isLogReplay()
        && targetSystem > 0 && targetSystem <= 255 && targetComponent > 0 && targetComponent <= 255;
    if (enabled == _routeEnabled && link == _link
        && targetSystem == _targetSystem && targetComponent == _targetComponent) return;
    clearRoute();
    if (!enabled) return;
    _link = std::move(link);
    _targetSystem = uint8_t(targetSystem);
    _targetComponent = uint8_t(targetComponent);
    _routeEnabled = true;
    _policy.setEnabled(_applicationActive);
    _disconnectedConnection = connect(_link.get(), &LinkInterface::disconnected, this, &UniRcOverrideController::clearRoute);
    _timer.start();
    qCInfo(UniRcOverrideLog) << "RC_OVERRIDE route enabled target" << _targetSystem << _targetComponent;
}

void UniRcOverrideController::clearRoute()
{
    _flightModePolicy.invalidate();
    _policy.setEnabled(false);
    _tick(); // Release on the old route before the caller disconnects it.
    _timer.stop();
    disconnect(_disconnectedConnection);
    _disconnectedConnection = {};
    _link.reset();
    _targetSystem = _targetComponent = 0;
    _routeEnabled = false;
    _setForwarding(false);
}

void UniRcOverrideController::shutdown() { clearRoute(); }

void UniRcOverrideController::updateChannels(const QVariantList &channels)
{
    if (!_routeEnabled || !_applicationActive) return;
    if (channels.size() != UniRcOverridePolicy::ChannelCount) {
        invalidateChannels();
        return;
    }
    UniRcOverridePolicy::Input sample{};
    for (int i = 0; i < UniRcOverridePolicy::ChannelCount; ++i) {
        bool valid = false;
        sample[i] = channels[i].toInt(&valid);
        if (!valid || channels[i].toDouble() != sample[i]) {
            invalidateChannels();
            return;
        }
    }
    const auto now = _clock.elapsed();
    if (!_policy.update(sample, now)) {
        invalidateChannels();
        return;
    }
    _tick();
    if (!_forwarding) {
        _flightModePolicy.invalidate();
        return;
    }
    const auto mode = _flightModePolicy.update(sample[UniRcFlightModePolicy::ChannelIndex], now);
    if (mode != UniRcFlightModePolicy::Action::None) {
        const bool returnMode = mode == UniRcFlightModePolicy::Action::Return;
        qCInfo(UniRcOverrideLog) << "CH15 transition PWM" << sample[UniRcFlightModePolicy::ChannelIndex]
                               << "requested mode" << (returnMode ? "Return" : "Hold");
        emit flightModeRequested(returnMode);
    }
}

void UniRcOverrideController::invalidateChannels()
{
    _flightModePolicy.invalidate();
    _policy.invalidate();
    _tick();
}

void UniRcOverrideController::_applicationStateChanged(Qt::ApplicationState state)
{
    _applicationActive = state == Qt::ApplicationActive;
    if (!_applicationActive) _flightModePolicy.invalidate();
    _policy.setEnabled(_routeEnabled && _applicationActive);
    _tick();
}

void UniRcOverrideController::_tick()
{
    if (!_link || !_link->isConnected()) _policy.setEnabled(false);
    const auto action = _policy.poll(_clock.elapsed());
    if (action == UniRcOverridePolicy::Action::None) return;
    const bool release = action == UniRcOverridePolicy::Action::Release;
    if (release) _flightModePolicy.invalidate();
    const bool sent = _send(release);
    _setForwarding(!release && sent);
    if (!sent) {
        _policy.invalidate();
        _flightModePolicy.invalidate();
    }
}

bool UniRcOverrideController::_send(bool release)
{
    if (!_link || !_link->isConnected() || !_link->mavlinkChannelIsSet()) return false;
    auto *protocol = MAVLinkProtocol::instance();
    if (!protocol) return false;
    const auto packet = _policy.packet(_targetSystem, _targetComponent, release);
    mavlink_message_t message{};
    auto *status = mavlink_get_channel_status(_link->mavlinkChannel());
    // CH9-16 require MAVLink 2. Use the link's sequence and signing state, but
    // do not change the protocol preference for its other message producers.
    const auto originalFlags = status->flags;
    status->flags &= ~MAVLINK_STATUS_FLAG_OUT_MAVLINK1;
    mavlink_msg_rc_channels_override_encode_chan(uint8_t(protocol->getSystemId()),
        uint8_t(protocol->getComponentId()), _link->mavlinkChannel(), &message, &packet);
    status->flags = originalFlags;
    uint8_t buffer[MAVLINK_MAX_PACKET_LEN];
    const auto length = mavlink_msg_to_send_buffer(buffer, &message);
    _link->writeBytesThreadSafe(reinterpret_cast<const char *>(buffer), length);
    if (release) qCInfo(UniRcOverrideLog) << "RC_OVERRIDE released target" << _targetSystem << _targetComponent;
    return true;
}

void UniRcOverrideController::_setForwarding(bool active)
{
    if (_forwarding == active) return;
    _forwarding = active;
    qCInfo(UniRcOverrideLog) << "RC_OVERRIDE forwarding" << active;
    emit forwardingChanged();
}
