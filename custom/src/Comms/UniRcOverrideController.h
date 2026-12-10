#pragma once

#include "LinkInterface.h"
#include "UniRcFlightModePolicy.h"
#include "UniRcOverridePolicy.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVariantList>

// Owns only the RC forwarding session. LinkManager continues to own transport.
class UniRcOverrideController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool forwarding READ forwarding NOTIFY forwardingChanged)
public:
    explicit UniRcOverrideController(QObject *parent = nullptr);
    ~UniRcOverrideController() override;
    bool forwarding() const { return _forwarding; }
    void setRoute(SharedLinkInterfacePtr link, int targetSystem, int targetComponent, bool enabled);

public slots:
    void updateChannels(const QVariantList &channels);
    void invalidateChannels();
    void clearRoute();
    void shutdown();

signals:
    void forwardingChanged();
    void flightModeRequested(bool returnMode);

private:
    void _tick();
    bool _send(bool release);
    void _setForwarding(bool active);
    void _applicationStateChanged(Qt::ApplicationState state);

    SharedLinkInterfacePtr _link;
    QMetaObject::Connection _disconnectedConnection;
    uint8_t _targetSystem = 0;
    uint8_t _targetComponent = 0;
    bool _routeEnabled = false;
    bool _applicationActive = true;
    bool _forwarding = false;
    UniRcOverridePolicy _policy;
    UniRcFlightModePolicy _flightModePolicy;
    QTimer _timer;
    QElapsedTimer _clock;
};
