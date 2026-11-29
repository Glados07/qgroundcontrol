/****************************************************************************
 * Fuel-cell monitoring and presentation policy for the active vehicle.
 ****************************************************************************/
#pragma once

#include "FuelCellMonitorProtocol.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QVariantList>

class Vehicle;

class FuelCellMonitorManager final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList alerts READ alerts NOTIFY alertsChanged)

public:
    explicit FuelCellMonitorManager(QObject *parent = nullptr);
    QVariantList alerts() const;
    Q_INVOKABLE void dismissAlerts();
    void shutdown();

signals:
    void alertsChanged();

private:
    enum Kind { LinkLoss, Fault, Emergency, Limited, Unconfirmed, StreamLoss };
    struct Alert {
        Kind kind;
        quint32 episode;
        QString text;
        bool ended = false;
    };

    void _bindVehicle(Vehicle *vehicle);
    bool _live() const;
    void _beginReception();
    void _poll();
    void _handleMessage(const mavlink_message_t &message);
    void _handleEvent(const mavlink_event_t &event);
    void _applyEvent(const FuelCellMonitorProtocol::Transition &transition);
    void _acceptSnapshot(const mavlink_fuel_cell_monitor_status_t &snapshot);
    void _announceCurrent(bool history = false);
    void _announce(Kind kind, quint32 episode, bool history = false, bool force = false);
    void _syncAlerts();
    void _setStreamUnavailable(bool unavailable);
    bool _fresh() const;
    QString _text(const Alert &alert, bool &ended) const;
    static Kind _deviceKind(quint8 state);
    static int _severity(Kind kind);

    QPointer<Vehicle> _vehicle;
    QMetaObject::Connection _activeVehicleConnection;
    QList<QMetaObject::Connection> _vehicleConnections;
    QElapsedTimer _clock;
    QTimer _timer;
    QList<Alert> _alerts;
    QList<mavlink_event_t> _pendingEvents;
    QList<quint64> _retiredSessions;
    QHash<quint32, Kind> _announced;
    qint64 _lastPromptAt = -1;
    int _lastPromptKind = -1;
    quint64 _session = 0;
    quint32 _eventWatermark = 0;
    quint32 _snapshotSequence = 0;
    quint32 _sourceTime = 0;
    quint32 _linkSequence = 0;
    quint32 _deviceSequence = 0;
    quint32 _linkEpisode = 0;
    quint32 _deviceEpisode = 0;
    quint8 _connectionState = 0;
    quint8 _deviceState = 0;
    qint64 _lastSnapshotAt = -1;
    qint64 _receptionStartedAt = 0;
    bool _hasBaseline = false;
    bool _wasLive = false;
    bool _streamUnavailable = false;
    bool _deviceConfirmed = false;
};
