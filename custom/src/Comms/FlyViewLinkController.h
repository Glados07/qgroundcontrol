#pragma once

#include <limits>
#include <memory>

#include "LinkInterface.h"
#include "MAVLinkLib.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtCore/QTimer>

class UniRcLinkStatus;

/// Owns the flight-view Local/4G selection; LinkManager owns its transports.
class FlyViewLinkController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString selectedProfile READ selectedProfile NOTIFY stateChanged)
    Q_PROPERTY(bool switching READ switching NOTIFY stateChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)
    Q_PROPERTY(QString videoUrl READ videoUrl NOTIFY stateChanged)
    Q_PROPERTY(QString communicationEndpoint READ communicationEndpoint NOTIFY stateChanged)
    Q_PROPERTY(bool cellularControlReady READ cellularControlReady NOTIFY stateChanged)

public:
    explicit FlyViewLinkController(UniRcLinkStatus* linkStatus = nullptr, QObject* parent = nullptr);
    ~FlyViewLinkController() override;

    QString selectedProfile() const { return _selectedProfile; }
    bool switching() const { return _switching; }
    bool connected() const { return _connected; }
    QString statusText() const { return _statusText; }
    QString videoUrl() const;
    QString communicationEndpoint() const;
    bool cellularControlReady() const { return _cellularControlReady; }
    SharedLinkInterfacePtr currentLink() const { return _link; }
    int targetSystemId() const { return _targetSystemId; }
    int targetComponentId() const { return _targetComponentId; }

    Q_INVOKABLE bool selectProfile(const QString& profile);
    bool requestFlightMode(bool returnMode);
    void shutdown();

signals:
    /// Direct listeners release the old RC override before its link is closed.
    void overrideRouteAboutToChange();
    void stateChanged();

private:
    friend class FlyViewLinkControllerTest;
    enum class Phase { Idle, Closing, Connecting };

    static QString _profileForLink(const SharedLinkInterfacePtr& link);
    static bool _isDefaultLocalAutoLink(const SharedLinkInterfacePtr& link);
    bool _selectProfile(const QString& profile, int expectedSystemId);
    void _checkLocalFailover();
    void _adoptAvailableLink();
    void _attachLink(const SharedLinkInterfacePtr& link);
    void _createSelectedLink();
    void _onMessage(LinkInterface* link, const mavlink_message_t& message);
    void _checkState();
    void _updateControlRoute();
    void _applyVideoProfile(bool enableStream);
    void _setDisconnected(const QString& status);
    void _fail(const QString& status);
    void _suspendDefaultLocalAutoConnect();
    void _restoreDefaultLocalAutoConnect();

    QString _selectedProfile = QStringLiteral("local");
    QString _statusText;
    QPointer<UniRcLinkStatus> _linkStatus;
    SharedLinkInterfacePtr _link;
    QList<SharedLinkInterfacePtr> _closingLinks;
    QTimer _stateTimer;
    QElapsedTimer _phaseElapsed;
    QElapsedTimer _heartbeatElapsed;
    QElapsedTimer _modeRequestElapsed;
    uint32_t _requestedCustomMode = 0;
    uint8_t _heartbeatBaseMode = 0;
    Phase _phase = Phase::Idle;
    int _targetSystemId = 0;
    int _targetComponentId = 0;
    int _localSessionSystemId = 0;
    int _expectedCellularSystemId = 0;
    bool _selectionMade = false;
    bool _switching = false;
    bool _connected = false;
    bool _cellularControlReady = false;
    bool _ambiguousVehicle = false;
    bool _shutdown = false;
    bool _autoConnectSuspended = false;
    bool _changingAutoConnect = false;
    bool _autoConnectChangedByUser = false;

    static constexpr int _disconnectTimeoutMs = 5000;
    static constexpr int _connectTimeoutMs = 15000;
    static constexpr int _heartbeatTimeoutMs = 4000;
    static constexpr int _weakSignalPercent = 20;
    static constexpr int _modeConfirmationTimeoutMs = 5000;
};
