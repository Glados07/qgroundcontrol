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
    Q_PROPERTY(QString openProfile READ openProfile NOTIFY stateChanged)
    Q_PROPERTY(QString pendingProfile READ pendingProfile NOTIFY stateChanged)
    Q_PROPERTY(QString localHost READ localHost NOTIFY endpointsChanged)
    Q_PROPERTY(int localPort READ localPort NOTIFY endpointsChanged)
    Q_PROPERTY(QString cellularHost READ cellularHost NOTIFY endpointsChanged)
    Q_PROPERTY(int cellularPort READ cellularPort NOTIFY endpointsChanged)
    Q_PROPERTY(bool switching READ switching NOTIFY stateChanged)
    Q_PROPERTY(bool switchFailed READ switchFailed NOTIFY stateChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)
    Q_PROPERTY(QString videoUrl READ videoUrl NOTIFY stateChanged)
    Q_PROPERTY(QString communicationEndpoint READ communicationEndpoint NOTIFY stateChanged)
    Q_PROPERTY(bool cellularControlReady READ cellularControlReady NOTIFY stateChanged)
    Q_PROPERTY(int overrideRateHz READ overrideRateHz WRITE setOverrideRateHz NOTIFY overrideRateHzChanged)
    Q_PROPERTY(int qualityThreshold READ qualityThreshold WRITE setQualityThreshold NOTIFY qualityThresholdChanged)
    Q_PROPERTY(bool weakSignalPromptVisible READ weakSignalPromptVisible NOTIFY weakSignalPromptChanged)

public:
    explicit FlyViewLinkController(UniRcLinkStatus* linkStatus = nullptr, QObject* parent = nullptr);
    ~FlyViewLinkController() override;

    QString selectedProfile() const { return _selectedProfile; }
    QString openProfile() const { return _link && !_shutdown ? _selectedProfile : QString(); }
    QString pendingProfile() const { return _profileForLink(_candidate); }
    QString localHost() const { return _local.host; }
    int localPort() const { return _local.port; }
    QString cellularHost() const { return _cellular.host; }
    int cellularPort() const { return _cellular.port; }
    bool switching() const { return _switching || _candidate != nullptr; }
    bool connected() const { return _connected; }
    QString statusText() const;
    bool switchFailed() const { return !_candidate && !_switchNotice.isEmpty(); }
    QString videoUrl() const;
    QString communicationEndpoint() const;
    bool cellularControlReady() const { return _cellularControlReady; }
    int overrideRateHz() const { return _overrideRateHz; }
    void setOverrideRateHz(int rate);
    int qualityThreshold() const { return _qualityThreshold; }
    void setQualityThreshold(int threshold);
    bool weakSignalPromptVisible() const { return _weakSignalPromptVisible; }
    Q_INVOKABLE void respondToWeakSignal(bool confirmed);
    SharedLinkInterfacePtr currentLink() const { return _link; }
    int targetSystemId() const { return _targetSystemId; }
    int targetComponentId() const { return _targetComponentId; }

    Q_INVOKABLE bool selectProfile(const QString& profile);
    Q_INVOKABLE bool disconnectProfile(const QString& profile);
    Q_INVOKABLE bool setEndpoint(const QString& profile, const QString& host, int port);
    void shutdown();

signals:
    /// Direct listeners release the old RC override before its link is closed.
    void overrideRouteAboutToChange();
    void stateChanged();
    void endpointsChanged();
    void overrideRateHzChanged(int rate);
    void qualityThresholdChanged(int threshold);
    void weakSignalPromptChanged();

private:
    friend class FlyViewLinkControllerTest;
    enum class Phase { Idle, Closing, Connecting, RetiringPrevious, Disconnecting };

    struct Endpoint {
        QString host;
        quint16 port;
        QString address() const;
        void load(const QString& key);
    };
    QString _profileForLink(const SharedLinkInterfacePtr& link) const;
    bool _isDefaultLocalAutoLink(const SharedLinkInterfacePtr& link) const;
    bool _defaultAutoConnectIsLocal() const;
    SharedLinkInterfacePtr _openLink(const QString& profile);
    void _startCandidate(const QString& profile);
    void _discardCandidate(const QString& notice);
    void _confirmCandidate(int systemId);
    void _closeProfileLinks();
    void _checkSignalQuality();
    void _setWeakSignalPrompt(bool visible);
    void _adoptAvailableLink();
    void _attachLink(const SharedLinkInterfacePtr& link);
    void _createSelectedLink();
    void _onMessage(LinkInterface* link, const mavlink_message_t& message);
    void _checkState();
    void _updateControlRoute();
    void _applyVideoProfile(bool enableStream);
    void _setDisconnected(const QString& status, bool failedSwitch = false);
    void _fail(const QString& status);
    void _suspendDefaultLocalAutoConnect();
    void _restoreDefaultLocalAutoConnect();

    Endpoint _local;
    Endpoint _cellular;
    QString _selectedProfile = QStringLiteral("local");
    QString _statusText;
    QString _switchNotice;
    SharedLinkInterfacePtr _candidate;
    QElapsedTimer _candidateElapsed;
    int _overrideRateHz;
    int _qualityThreshold = 4;
    bool _weakSignalPromptVisible = false;
    bool _weakSignalHandled = false;
    QPointer<UniRcLinkStatus> _linkStatus;
    SharedLinkInterfacePtr _link;
    QList<SharedLinkInterfacePtr> _closingLinks;
    QTimer _stateTimer;
    QElapsedTimer _phaseElapsed;
    QElapsedTimer _heartbeatElapsed;
    Phase _phase = Phase::Idle;
    int _targetSystemId = 0;
    int _targetComponentId = 0;
    int _localSessionSystemId = 0;
    bool _selectionMade = false;
    bool _switching = false;
    bool _connected = false;
    bool _videoProfilePending = false;
    bool _linkError = false;
    bool _cellularControlReady = false;
    bool _ambiguousVehicle = false;
    bool _shutdown = false;
    bool _autoConnectSuspended = false;
    bool _changingAutoConnect = false;
    bool _autoConnectChangedByUser = false;

    static constexpr int _disconnectTimeoutMs = 5000;
    static constexpr int _connectTimeoutMs = 15000;
    static constexpr int _heartbeatTimeoutMs = 4000;
};
