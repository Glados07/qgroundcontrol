#include "ProximityRadarFreshness.h"

#include "Vehicle.h"
#include "VehicleLinkManager.h"

namespace {
constexpr int kDistanceTimeoutMs = 2000;

QString directionName(uint8_t orientation)
{
    switch (orientation) {
    case MAV_SENSOR_ROTATION_NONE:      return QStringLiteral("rotationNone");
    case MAV_SENSOR_ROTATION_YAW_45:    return QStringLiteral("rotationYaw45");
    case MAV_SENSOR_ROTATION_YAW_90:    return QStringLiteral("rotationYaw90");
    case MAV_SENSOR_ROTATION_YAW_135:   return QStringLiteral("rotationYaw135");
    case MAV_SENSOR_ROTATION_YAW_180:   return QStringLiteral("rotationYaw180");
    case MAV_SENSOR_ROTATION_YAW_225:   return QStringLiteral("rotationYaw225");
    case MAV_SENSOR_ROTATION_YAW_270:   return QStringLiteral("rotationYaw270");
    case MAV_SENSOR_ROTATION_YAW_315:   return QStringLiteral("rotationYaw315");
    case MAV_SENSOR_ROTATION_PITCH_90:  return QStringLiteral("rotationPitch90");
    case MAV_SENSOR_ROTATION_PITCH_270: return QStringLiteral("rotationPitch270");
    default:                            return {};
    }
}
}

ProximityRadarFreshness::ProximityRadarFreshness(Vehicle *vehicle, QObject *parent)
    : QObject(parent)
{
    _clock.start();
    _timer.setSingleShot(true);
    _timer.setTimerType(Qt::PreciseTimer);
    connect(&_timer, &QTimer::timeout, this, [this]() { _expire(false); });

    auto *links = vehicle->vehicleLinkManager();
    connect(links, &VehicleLinkManager::communicationLostChanged, this, [this](bool lost) {
        if (lost) {
            _expire(true);
        }
    });
    connect(links, &VehicleLinkManager::allLinksRemoved, this, [this]() { _expire(true); });

    // Vehicle emits this after updating the Facts, even when the distance is unchanged.
    connect(vehicle, &Vehicle::mavlinkMessageReceived, this, [this, links](const mavlink_message_t &message) {
        if (message.msgid != MAVLINK_MSG_ID_DISTANCE_SENSOR || links->communicationLost()) {
            return;
        }
        // Match the distance Facts when MAVLink 2 trims a trailing zero orientation.
        mavlink_distance_sensor_t sensor{};
        mavlink_msg_distance_sensor_decode(&message, &sensor);
        const QString name = directionName(sensor.orientation);
        if (name.isEmpty()) {
            return;
        }

        qint64 &deadline = _deadlines[name];
        const bool wasFresh = deadline != 0;
        deadline = _clock.elapsed() + kDistanceTimeoutMs;
        // Keep the pending wakeup so renewals never postpone another direction's expiry.
        if (!_timer.isActive()) {
            _timer.start(kDistanceTimeoutMs);
        }
        if (!wasFresh) {
            emit directionsChanged();
        }
    });
}

QVariantMap ProximityRadarFreshness::directions() const
{
    QVariantMap result;
    for (auto it = _deadlines.cbegin(); it != _deadlines.cend(); ++it) {
        result.insert(it.key(), it.value() != 0);
    }
    return result;
}

void ProximityRadarFreshness::_expire(bool all)
{
    _timer.stop();
    const qint64 now = _clock.elapsed();
    qint64 next = 0;
    bool changed = false;
    for (qint64 &deadline : _deadlines) {
        if (deadline == 0) {
            continue;
        }
        if (all || deadline <= now) {
            deadline = 0;
            changed = true;
        } else if (!next || deadline < next) {
            next = deadline;
        }
    }
    if (next) {
        _timer.start(static_cast<int>(next - now));
    }
    if (changed) {
        emit directionsChanged();
    }
}
