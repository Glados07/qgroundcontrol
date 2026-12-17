/****************************************************************************
 *
 * QGroundControl custom build plugin implementation.
 *
 ****************************************************************************/

#include "CustomPlugin.h"

#include "AppSettings.h"
#include "AutoConnectSettings.h"
#include "Android/UniRcChannelController.h"
#include "BrandImageSettings.h"
#include "Comms/DefaultCommunicationLinkInstaller.h"
#include "Comms/FlyViewLinkController.h"
#include "Comms/UniRcOverrideController.h"
#include "FactMetaData.h"
#include "FuelCellController/FuelCellControllerManager.h"
#include "FuelCellMonitor/FuelCellMonitorManager.h"
#include "FuelCellTelemetry/FuelCellTelemetry.h"
#include "Gimbal/GimbalAzimuthProvider.h"
#include "Gimbal/GimbalCenterCoordinator.h"
#include "Gimbal/GimbalModeController.h"
#include "Gimbal/GimbalControlManager.h"
#include "Gimbal/GimbalControlSettings.h"
#include "Gimbal/GimbalVideoStreamSupport.h"
#include "Gimbal/RoukeControlManager.h"
#include "QGCLoggingCategory.h"
#include "MAVLinkProtocol.h"
#include "UDPLink.h"
#include "Utilities/FileSystem/ComponentMetadataCache.h"
#include "Settings/FlyViewCustomSettings.h"
#include "Settings/FuelCellTelemetrySettings.h"
#include "Settings/VideoCustomSettings.h"
#include "VideoManager/VideoReceiver/VideoReceiver.h"
#include "VideoManager/VideoReceiver/GStreamer/A8RtspStreamRecovery.h"
#include "VideoManager/VideoReceiver/GStreamer/AndroidVideoDecoderRecovery.h"
#include "VideoManager/VideoReceiver/GStreamer/FpvStreamDiagnostics.h"
#include "VideoManager/VideoReceiver/GStreamer/AndroidVideoDecoderPolicy.h"
#include "VideoManager/VideoReceiver/GStreamer/PulledVideoResolutionProbe.h"
#include "VideoManager/DualVideoManager.h"
#include "Viewer3D/External3DMapManager.h"
#include "Viewer3D/CustomViewer3DManager.h"
#include "Viewer3D/Viewer3DSettings.h"

#include <QtCore/qapplicationstatic.h>
#include <QtCore/QByteArray>
#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QLocale>
#include <QtCore/QMetaObject>
#include <QtCore/QPointer>
#include <QtCore/QStringList>
#include <QtCore/QVariant>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtCore/QtMath>
#include <QtQml/QQmlApplicationEngine>
#include <QtQuick/QQuickItem>
#include <atomic>

QGC_LOGGING_CATEGORY(CustomLog, "gcs.custom.customplugin")
Q_LOGGING_CATEGORY(RoukeNativeTraceLog, "gcs.custom.gimbal.rouke.native", QtInfoMsg)
Q_LOGGING_CATEGORY(RoukeNativeRawLog, "gcs.custom.gimbal.rouke.raw", QtInfoMsg)

namespace {

#ifdef QGC_GST_STREAMING
void configureGStreamerNetworkPolicy()
{
    // GstRTSPConnection uses a GSocketClient with proxy support enabled. GLib
    // can consequently route private camera RTSP URLs through the desktop
    // proxy, which may accept the TCP connection and then close
    // OPTIONS/DESCRIBE before SDP. The custom plugin is constructed before
    // VideoManager/GStreamer initialization, so select GLib's built-in dummy
    // resolver (which returns direct://) before GIO creates its process-wide
    // default resolver. This also makes other GIO-backed network sources use
    // direct connections; QtNetwork maps/downloads are not controlled by this
    // selector. Integrators that genuinely need a GStreamer/GIO proxy can opt
    // back in with QGC_GST_USE_SYSTEM_PROXY=1.
    const QByteArray systemProxyOptIn =
        qgetenv("QGC_GST_USE_SYSTEM_PROXY").trimmed().toLower();
    const bool useSystemProxy = systemProxyOptIn == "1"
        || systemProxyOptIn == "true"
        || systemProxyOptIn == "yes"
        || systemProxyOptIn == "on";
    if (!useSystemProxy) {
        if (qputenv("GIO_USE_PROXY_RESOLVER", "dummy")) {
            qCInfo(CustomLog)
                << "GStreamer GIO proxy policy: direct"
                << "resolver" << qgetenv("GIO_USE_PROXY_RESOLVER");
        } else {
            qCCritical(CustomLog)
                << "Failed to configure the direct GStreamer GIO proxy policy";
        }
    } else {
        qCInfo(CustomLog)
            << "GStreamer GIO proxy policy: environment/system"
            << "resolver" << qgetenv("GIO_USE_PROXY_RESOLVER");
    }
}
#endif

} // namespace

Q_APPLICATION_STATIC(CustomPlugin, _customPluginInstance);

CustomPlugin::CustomPlugin(QObject *parent)
    : QGCCorePlugin(parent)
{
#ifdef QGC_GST_STREAMING
    configureGStreamerNetworkPolicy();
#endif
    connect(ComponentMetadataRefreshController::instance(), &ComponentMetadataRefreshController::enabledChanged,
            this, &CustomPlugin::metadataResourceRefreshEnabledChanged);
}

CustomPlugin::~CustomPlugin() = default;

bool CustomPlugin::metadataResourceRefreshEnabled() const
{
    return ComponentMetadataRefreshController::instance()->enabled();
}

void CustomPlugin::setMetadataResourceRefreshEnabled(bool enabled)
{
    ComponentMetadataRefreshController::instance()->setEnabled(enabled);
}

QGCCorePlugin *CustomPlugin::instance()
{
    return _customPluginInstance();
}

CustomPlugin *CustomPlugin::customInstance()
{
    return _customPluginInstance();
}

void CustomPlugin::init()
{
#ifdef QGC_GST_STREAMING
    FpvStreamDiagnostics::logActivation();
#endif
    _observeNativeRoukeMessages();
    // Migrate the old persisted Local entry before LinkManager loads the list.
    DefaultCommunicationLinkInstaller::removeLegacyDefault();

    const QLocale locale;
    if (locale.name() != QStringLiteral("en_US")) {
        if (_customTranslator.load(locale, QStringLiteral("custom_"), QString(), QStringLiteral(":/i18n"))) {
            QCoreApplication::installTranslator(&_customTranslator);
            qCDebug(CustomLog) << "Loaded custom translation for" << locale.name();
        } else {
            qCDebug(CustomLog) << "No custom translation found for" << locale.name();
        }
    }

    // Viewer3D 与云台由 CustomPlugin 管理；PX4 车辆行为由 CustomFirmwarePlugin 接管。
    _ensureViewer3DSettings();
    _ensureExternal3DMapManager();
    CustomViewer3DManager::registerQmlTypes();

    _ensureFlyViewCustomSettings();

    qmlRegisterType<FuelCellTelemetry>("Custom.FuelCell", 1, 0, "FuelCellTelemetry");
    qmlRegisterSingletonType<FuelCellTelemetrySettings>("Custom.FuelCell", 1, 0, "FuelCellTelemetrySettings",
        [](QQmlEngine *, QJSEngine *) { return new FuelCellTelemetrySettings(); });
    qmlRegisterUncreatableType<FuelCellControllerManager>(
        "Custom.FuelCell", 1, 0, "FuelCellControllerManager",
        "Use QGroundControl.corePlugin.fuelCellController");
    _ensureFuelCellController();
    _ensureFuelCellMonitor();

    _ensureGimbalAzimuthProvider();
    _ensureGimbalControlSettings();
    _ensureGimbalControlManager();
    _ensureGimbalCenterCoordinator();
    _ensureGimbalModeController();
    _ensureUniRcChannelController();
    _ensureRoukeControlManager();
    _ensureVideoCustomSettings();
    _ensureDualVideoManager();
    if (!_aboutToQuitConnection) {
        _aboutToQuitConnection =
            connect(QCoreApplication::instance(),
                    &QCoreApplication::aboutToQuit,
                    this,
                    [this]() {
                        if (_fuelCellController) {
                            _fuelCellController->shutdown();
                        }
                        if (_fuelCellMonitor) {
                            _fuelCellMonitor->shutdown();
                        }
                        if (_gimbalCenterCoordinator) {
                            _gimbalCenterCoordinator->cancel();
                        }
                        if (_uniRcOverrideController) {
                            _uniRcOverrideController->shutdown();
                        }
                        if (_flyViewLinkController) {
                            _flyViewLinkController->shutdown();
                        }
                        if (_uniRcChannelController) {
                            _uniRcChannelController->shutdown();
                        }
                        _shutdownRoukeVideo();
                        if (_gimbalControlManager) {
                            _gimbalControlManager->shutdownLocalMedia(true);
                        }
                    },
                    Qt::DirectConnection);
    }
    AndroidVideoDecoderPolicy::apply(
        _gimbalControlSettings->forceAndroidH265HardwareDecoder()->rawValue().toBool());
    GimbalVideoStreamSupport::installA8MiniDefaults();
    _ensureFlyViewLinkController();
}

void CustomPlugin::cleanup()
{
    disconnect(_roukeNativeObservationConnection);
    _roukeNativeObservationConnection = {};
    if (_roukeRawObservationTimer) _roukeRawObservationTimer->stop();
    _roukeNativeTrace.reset();
    _roukeNativeObservationClock.invalidate();
    if (_fuelCellController) {
        _fuelCellController->shutdown();
    }
    if (_fuelCellMonitor) {
        _fuelCellMonitor->shutdown();
    }
    if (_gimbalCenterCoordinator) {
        _gimbalCenterCoordinator->cancel();
    }
    if (_uniRcOverrideController) {
        _uniRcOverrideController->shutdown();
    }
    if (_flyViewLinkController) {
        _flyViewLinkController->shutdown();
    }
    if (_uniRcChannelController) {
        _uniRcChannelController->shutdown();
    }
    _shutdownRoukeVideo();
    if (_gimbalControlManager) {
        _gimbalControlManager->shutdownLocalMedia(true);
    }

    if (_qmlEngine && _selector) {
        _qmlEngine->removeUrlInterceptor(_selector);
    }

    QCoreApplication::removeTranslator(&_customTranslator);
    delete _selector;
    _selector = nullptr;
}

QObject *CustomPlugin::viewer3DSettings()
{
    return viewer3DSettingsFactGroup();
}

Viewer3DSettings *CustomPlugin::viewer3DSettingsFactGroup()
{
    _ensureViewer3DSettings();
    return _viewer3DSettings;
}

QObject *CustomPlugin::external3DMapManager()
{
    return external3DMapManagerObject();
}

External3DMapManager *CustomPlugin::external3DMapManagerObject()
{
    _ensureExternal3DMapManager();
    return _external3DMapManager;
}

bool CustomPlugin::google3DMapsAvailable() const
{
#if defined(QGC_VIEWER3D_GOOGLE_WEBENGINE)
    return true;
#else
    return false;
#endif
}

QObject *CustomPlugin::flyViewCustomSettings()
{
    return flyViewCustomSettingsFactGroup();
}

FlyViewCustomSettings *CustomPlugin::flyViewCustomSettingsFactGroup()
{
    _ensureFlyViewCustomSettings();
    return _flyViewCustomSettings;
}

QObject *CustomPlugin::gimbalControlSettings()
{
    return gimbalControlSettingsFactGroup();
}

GimbalControlSettings *CustomPlugin::gimbalControlSettingsFactGroup()
{
    _ensureGimbalControlSettings();
    return _gimbalControlSettings;
}

QObject *CustomPlugin::gimbalControlManager()
{
    return gimbalControlManagerObject();
}

GimbalControlManager *CustomPlugin::gimbalControlManagerObject()
{
    _ensureGimbalControlManager();
    return _gimbalControlManager;
}

QObject *CustomPlugin::gimbalAzimuthProvider()
{
    return gimbalAzimuthProviderObject();
}

GimbalAzimuthProvider *CustomPlugin::gimbalAzimuthProviderObject()
{
    _ensureGimbalAzimuthProvider();
    return _gimbalAzimuthProvider;
}

QObject *CustomPlugin::gimbalCenterCoordinator()
{
    return gimbalCenterCoordinatorObject();
}

QObject *CustomPlugin::gimbalModeController()
{
    _ensureGimbalModeController();
    return _gimbalModeController;
}

QObject *CustomPlugin::fuelCellController()
{
    _ensureFuelCellController();
    return _fuelCellController;
}

QObject *CustomPlugin::fuelCellMonitor()
{
    _ensureFuelCellMonitor();
    return _fuelCellMonitor;
}

GimbalCenterCoordinator *CustomPlugin::gimbalCenterCoordinatorObject()
{
    _ensureGimbalCenterCoordinator();
    return _gimbalCenterCoordinator;
}

QObject *CustomPlugin::uniRcChannelController()
{
    return uniRcChannelControllerObject();
}

UniRcChannelController *CustomPlugin::uniRcChannelControllerObject()
{
    _ensureUniRcChannelController();
    return _uniRcChannelController;
}

QObject *CustomPlugin::flyViewLinkController()
{
    _ensureFlyViewLinkController();
    return _flyViewLinkController;
}

QObject *CustomPlugin::roukeControlManager()
{
    return roukeControlManagerObject();
}

RoukeControlManager *CustomPlugin::roukeControlManagerObject()
{
    _ensureRoukeControlManager();
    return _roukeControlManager;
}

QObject *CustomPlugin::videoCustomSettings()
{
    return videoCustomSettingsFactGroup();
}

VideoCustomSettings *CustomPlugin::videoCustomSettingsFactGroup()
{
    _ensureVideoCustomSettings();
    return _videoCustomSettings;
}

QObject *CustomPlugin::dualVideoManager()
{
    return dualVideoManagerObject();
}

DualVideoManager *CustomPlugin::dualVideoManagerObject()
{
    _ensureDualVideoManager();
    return _dualVideoManager;
}

bool CustomPlugin::mavlinkMessage(Vehicle *vehicle, LinkInterface *link, const mavlink_message_t &message)
{
    Q_UNUSED(link);

    _ensureGimbalAzimuthProvider();
    _gimbalAzimuthProvider->handleMavlinkMessage(vehicle, message);

    return !GimbalVideoStreamSupport::shouldFilterMavlinkMessage(_gimbalControlSettings, message);
}

void CustomPlugin::_observeNativeRoukeMessages()
{
    static_assert(RoukeNativeMavlinkTrace::ChannelCount == MAVLINK_COMM_NUM_BUFFERS,
                  "Native Rouke trace must cover every QGC MAVLink channel");
    if (_roukeNativeObservationConnection) return;
    _roukeNativeObservationClock.start();
    ++_roukeRawObservationSession;
    if (!_roukeRawObservationTimer) {
        _roukeRawObservationTimer = new QTimer(this);
        _roukeRawObservationTimer->setInterval(1000);
        connect(_roukeRawObservationTimer, &QTimer::timeout, this, [this]() {
            if (RoukeNativeRawLog().isDebugEnabled()) {
                qCDebug(RoukeNativeRawLog).noquote()
                    << _roukeNativeTrace.raw().summary(QStringLiteral("native"), _roukeRawObservationSession)
                           + QStringLiteral(" liveOnly=1");
            }
        });
    }
    _roukeRawObservationTimer->start();
    _roukeNativeObservationConnection = connect(
        MAVLinkProtocol::instance(), &MAVLinkProtocol::messageReceived, this,
        [this](LinkInterface *link, const mavlink_message_t &message) {
            if ((!RoukeNativeTraceLog().isDebugEnabled() && !RoukeNativeRawLog().isDebugEnabled())
                || message.msgid != MAVLINK_MSG_ID_VK_PAYLOAD_DATA_RELAY) return;
            // Native receiveBytes holds a shared link while emitting. Observe
            // it synchronously; never queue a raw link or retain packet bytes.
            // The native path runs on the application thread. Do not inspect
            // QObject/configuration state if a future caller violates that.
            if (QThread::currentThread() != thread() || !link
                || link->thread() != QThread::currentThread()) {
                static std::atomic_bool reported{false};
                if (!reported.exchange(true)) {
                    qCDebug(RoukeNativeTraceLog) << "ROUKE_NATIVE_OBSERVER skipped unsafe-thread-or-null-link";
                    qCDebug(RoukeNativeRawLog) << "ROUKE_NATIVE_OBSERVER skipped unsafe-thread-or-null-link";
                }
                return;
            }
            if (!link->mavlinkChannelIsSet()) return;
            const int channel = link->mavlinkChannel();
            const auto sample = _roukeNativeTrace.observe(link, channel, _roukeNativeObservationClock.elapsed());
            // Replayed telemetry is not live arrival evidence. Keep it only
            // in the legacy metadata observer with its explicit logReplay flag.
            const auto rawSample = RoukeNativeRawLog().isDebugEnabled() && !link->isLogReplay()
                ? _roukeNativeTrace.raw().observe(message, _roukeNativeObservationClock.elapsed())
                : RoukeRawMavlinkTrace::Sample{};
            if ((!RoukeNativeTraceLog().isDebugEnabled() || !sample.log) && !rawSample.log) return;
            const auto configuration = link->linkConfiguration();
            const auto *udp = configuration ? qobject_cast<const UDPConfiguration *>(configuration.get()) : nullptr;
            if (rawSample.log) {
                const QString context = QStringLiteral(" channel=%1 linkType=%2 udpConfiguredLocalPort=%3 logReplay=%4 decision=observe-only")
                    .arg(channel).arg(configuration ? int(configuration->type()) : -1)
                    .arg(udp ? int(udp->localPort()) : -1).arg(link->isLogReplay());
                for (const QString &line : _roukeNativeTrace.raw().sampleLines(rawSample, message,
                            QStringLiteral("native"), _roukeRawObservationSession, context)) {
                    qCDebug(RoukeNativeRawLog).noquote() << line;
                }
            }
            if (sample.log) qCDebug(RoukeNativeTraceLog) << "ROUKE_NATIVE_RX msgid" << message.msgid
                << "magic" << message.magic << "sys" << message.sysid << "comp" << message.compid
                << "seq" << message.seq << "len" << message.len << "channel" << channel
                << "linkClass" << link->metaObject()->className()
                << "linkType" << (configuration ? int(configuration->type()) : -1)
                << "udpConfiguredLocalPort" << (udp ? int(udp->localPort()) : -1)
                << "logReplay" << link->isLogReplay() << "channelCount" << sample.count;
        }, Qt::DirectConnection);
    qCDebug(RoukeNativeTraceLog) << "ROUKE_NATIVE_OBSERVER installed observation-only";
}

bool CustomPlugin::overrideSettingsGroupVisibility(const QString &name)
{
    if (name == BrandImageSettings::name) {
        return false;
    }
    return QGCCorePlugin::overrideSettingsGroupVisibility(name);
}

bool CustomPlugin::adjustSettingMetaData(const QString &settingsGroup, FactMetaData &metaData)
{
    const bool visible = QGCCorePlugin::adjustSettingMetaData(settingsGroup, metaData);

    if (settingsGroup == AutoConnectSettings::settingsGroup
        && metaData.name() == AutoConnectSettings::autoConnectUDPName) {
        // Keep the native setting visible and user-controlled, but default it
        // to off when no saved value exists.
        metaData.setRawDefaultValue(false);
    }

#ifdef Q_OS_ANDROID
    if (settingsGroup == AppSettings::settingsGroup &&
        metaData.name() == AppSettings::appFontPointSizeName) {
        // The regular Android baseline is 14 pt; 11 pt displays as 79%.
        metaData.setRawDefaultValue(11U);
    }
#endif

    return visible;
}

void CustomPlugin::_ensureViewer3DSettings()
{
    if (!_viewer3DSettings) {
        _viewer3DSettings = new Viewer3DSettings(this);
    }
}

void CustomPlugin::_ensureExternal3DMapManager()
{
    _ensureViewer3DSettings();
    if (!_external3DMapManager) {
        _external3DMapManager = new External3DMapManager(_viewer3DSettings, this);
    }
}

void CustomPlugin::_ensureFlyViewCustomSettings()
{
    if (!_flyViewCustomSettings) {
        _flyViewCustomSettings = new FlyViewCustomSettings(this);
    }
}

void CustomPlugin::_ensureGimbalAzimuthProvider()
{
    if (!_gimbalAzimuthProvider) {
        _gimbalAzimuthProvider = new GimbalAzimuthProvider(this);
    }
}

void CustomPlugin::_ensureGimbalControlSettings()
{
    if (!_gimbalControlSettings) {
        _gimbalControlSettings = new GimbalControlSettings(this);
    }
}

void CustomPlugin::_ensureGimbalControlManager()
{
    _ensureGimbalControlSettings();
    if (!_gimbalControlManager) {
        _gimbalControlManager = new GimbalControlManager(_gimbalControlSettings, this);
    }
}

void CustomPlugin::_ensureGimbalCenterCoordinator()
{
    if (!_gimbalCenterCoordinator) {
        _gimbalCenterCoordinator = new GimbalCenterCoordinator(this);
    }
}

void CustomPlugin::_ensureGimbalModeController()
{
    if (!_gimbalModeController) {
        _ensureGimbalControlManager();
        _gimbalModeController = new GimbalModeController(_gimbalControlManager, this);
        _ensureGimbalCenterCoordinator();
        connect(_gimbalCenterCoordinator, &GimbalCenterCoordinator::gimbalActionRequestStarted,
                _gimbalModeController, &GimbalModeController::cancelModeCommand);
    }
}

void CustomPlugin::_ensureFuelCellController()
{
    if (!_fuelCellController) {
        _fuelCellController = new FuelCellControllerManager(this);
    }
}

void CustomPlugin::_ensureFuelCellMonitor()
{
    if (!_fuelCellMonitor) {
        _fuelCellMonitor = new FuelCellMonitorManager(this);
    }
}

void CustomPlugin::_ensureUniRcChannelController()
{
#ifdef Q_OS_ANDROID
    _ensureGimbalControlSettings();
    _ensureGimbalControlManager();
    _ensureGimbalCenterCoordinator();
    _ensureRoukeControlManager();
    if (!_uniRcChannelController) {
        _uniRcChannelController =
            new UniRcChannelController(_gimbalControlSettings,
                                       _gimbalControlManager,
                                       _gimbalCenterCoordinator,
                                       _roukeControlManager,
                                       this);
    }
#endif
}

void CustomPlugin::_ensureFlyViewLinkController()
{
    if (_flyViewLinkController) {
        return;
    }

    _ensureUniRcChannelController();
    auto* linkStatus = _uniRcChannelController ? _uniRcChannelController->linkStatus() : nullptr;
    _flyViewLinkController = new FlyViewLinkController(linkStatus, this);
    _uniRcOverrideController = new UniRcOverrideController(this);
    _uniRcOverrideController->setFrameRateHz(_flyViewLinkController->overrideRateHz());
    connect(_flyViewLinkController, &FlyViewLinkController::overrideRateHzChanged,
            _uniRcOverrideController, &UniRcOverrideController::setFrameRateHz);
    connect(_flyViewLinkController, &FlyViewLinkController::overrideRouteAboutToChange,
            _uniRcOverrideController, &UniRcOverrideController::clearRoute);
    connect(_flyViewLinkController, &FlyViewLinkController::stateChanged, this, [this]() {
        _uniRcOverrideController->setRoute(_flyViewLinkController->currentLink(),
                                         _flyViewLinkController->targetSystemId(),
                                         _flyViewLinkController->targetComponentId(),
                                         _flyViewLinkController->cellularControlReady());
    });
    if (_uniRcChannelController) {
        connect(_uniRcChannelController, &UniRcChannelController::rawChannelsReceived,
                _uniRcOverrideController, &UniRcOverrideController::updateChannels);
        connect(_uniRcChannelController, &UniRcChannelController::rawChannelsInvalidated,
                _uniRcOverrideController, &UniRcOverrideController::invalidateChannels);
    }
}

void CustomPlugin::_ensureRoukeControlManager()
{
    _ensureGimbalControlSettings();
    if (!_roukeControlManager) {
        _roukeControlManager = new RoukeControlManager(_gimbalControlSettings, this);
    }
}

void CustomPlugin::_ensureVideoCustomSettings()
{
    if (!_videoCustomSettings) {
        _videoCustomSettings = new VideoCustomSettings(this);
    }
}

void CustomPlugin::_ensureDualVideoManager()
{
    _ensureVideoCustomSettings();
    _ensureRoukeControlManager();
    if (_dualVideoManager) {
        return;
    }

    _dualVideoManager = new DualVideoManager(_videoCustomSettings, this);
    connect(_dualVideoManager,
            &DualVideoManager::videoObjectsAboutToBeReleased,
            _roukeControlManager,
            [manager = QPointer<RoukeControlManager>(_roukeControlManager)]() {
                if (!manager) {
                    return;
                }
                manager->shutdownLocalMedia(true);
                manager->setVideoReceiver(nullptr);
                manager->setVideoItem(nullptr);
            },
            Qt::DirectConnection);
    connect(_dualVideoManager,
            &DualVideoManager::videoObjectsReleased,
            _roukeControlManager,
            [manager = QPointer<RoukeControlManager>(_roukeControlManager)]() {
                if (manager) {
                    manager->finalizeDetachedLocalMedia();
                }
            },
            Qt::DirectConnection);
    const auto syncVideoObjects =
        [manager = QPointer<RoukeControlManager>(_roukeControlManager),
         dual = QPointer<DualVideoManager>(_dualVideoManager)]() {
            if (!manager || !dual) {
                return;
            }
            manager->setVideoItem(dual->videoItem());
            manager->setVideoReceiver(dual->videoReceiver());
        };
    connect(_dualVideoManager,
            &DualVideoManager::videoReceiverChanged,
            _roukeControlManager,
            syncVideoObjects);
    connect(_dualVideoManager,
            &DualVideoManager::videoItemChanged,
            _roukeControlManager,
            syncVideoObjects);
}

void CustomPlugin::_shutdownRoukeVideo()
{
    // Receiver release has the authoritative stop/detach/finalize sequence.
    // If no receiver exists, run the manager fallback exactly once so a local
    // photo worker or Android publication is still drained on application exit.
    const bool hasReceiver = _dualVideoManager
        && _dualVideoManager->videoReceiver();
    if (_dualVideoManager) {
        _dualVideoManager->cleanup();
    }
    if (!hasReceiver && _roukeControlManager) {
        _roukeControlManager->shutdownLocalMedia(true);
    }
}

QQmlApplicationEngine *CustomPlugin::createQmlApplicationEngine(QObject *parent)
{
    _qmlEngine = QGCCorePlugin::createQmlApplicationEngine(parent);
    connect(_qmlEngine, &QObject::destroyed, this, [this]() { _qmlEngine = nullptr; });

    if (!_selector) {
        _selector = new CustomOverrideInterceptor();
    }
    _qmlEngine->addUrlInterceptor(_selector);

    return _qmlEngine;
}

void *CustomPlugin::createVideoSink(QQuickItem *widget, QObject *parent)
{
    _ensureVideoCustomSettings();
    auto *receiver = qobject_cast<VideoReceiver *>(parent);
    void *sink = QGCCorePlugin::createVideoSink(widget, parent);
#if defined(Q_OS_ANDROID) && defined(QGC_GST_STREAMING)
    _ensureGimbalControlSettings();
    A8RtspStreamRecovery::install(receiver, sink, _gimbalControlSettings);
#endif

    const bool isSecondaryVideoReceiver = receiver
        && _dualVideoManager
        && receiver->parent() == _dualVideoManager;
    const bool isMainVideoReceiver = receiver
        && !receiver->isThermal()
        && !isSecondaryVideoReceiver;
    if (isMainVideoReceiver) {
        _ensureDualVideoManager();
        _dualVideoManager->setPrimaryVideoReceiver(receiver);
#if defined(Q_OS_ANDROID) && defined(QGC_GST_STREAMING)
        AndroidVideoDecoderRecovery::install(receiver);
#endif
    }
    GimbalControlManager *manager =
        isMainVideoReceiver ? gimbalControlManagerObject() : nullptr;
    // Camera-control SDKs remain independent from the generic video layout.
    // The current product profile associates Video 1 with A8 and Video 2 with
    // Rouke for local photo/recording capture.
    RoukeControlManager *roukeManager = isSecondaryVideoReceiver
        ? roukeControlManagerObject() : nullptr;

    if (widget && manager) {
        manager->setMainVideoItem(widget);
    }
    if (receiver && manager) {
        manager->setMainVideoReceiver(receiver);
    }
    if (widget && roukeManager) {
        roukeManager->setVideoItem(widget);
    }
    if (receiver && roukeManager) {
        roukeManager->setVideoReceiver(receiver);
    }

    static constexpr const char* kLocalMediaSignalsConnected =
        "customLocalMediaSignalsConnected";
    if (receiver
        && manager
        && !receiver->property(kLocalMediaSignalsConnected).toBool()) {
        receiver->setProperty(kLocalMediaSignalsConnected, true);
        QPointer<VideoReceiver> guardedReceiver(receiver);
        connect(receiver,
                &VideoReceiver::onStartRecordingComplete,
                manager,
                [manager, guardedReceiver](VideoReceiver::STATUS status) {
                    manager->handleMainVideoRecordingStartResult(
                        status == VideoReceiver::STATUS_OK,
                        guardedReceiver
                            ? guardedReceiver->recordingOutput()
                            : QString());
                });
    }

    static constexpr const char* kRoukeLocalMediaSignalsConnected =
        "customRoukeLocalMediaSignalsConnected";
    if (receiver
        && roukeManager
        && !receiver->property(kRoukeLocalMediaSignalsConnected).toBool()) {
        receiver->setProperty(kRoukeLocalMediaSignalsConnected, true);
        QPointer<VideoReceiver> guardedReceiver(receiver);
        QPointer<RoukeControlManager> guardedManager(roukeManager);
        connect(receiver,
                &VideoReceiver::onStartRecordingComplete,
                roukeManager,
                [guardedManager, guardedReceiver](VideoReceiver::STATUS status) {
                    if (!guardedManager) {
                        return;
                    }
                    guardedManager->handleVideoRecordingStartResult(
                        status == VideoReceiver::STATUS_OK,
                        guardedReceiver
                            ? guardedReceiver->recordingOutput()
                            : QString());
                });
    }

#ifdef QGC_GST_STREAMING
    if (isMainVideoReceiver && manager) {
        QPointer<GimbalControlManager> guardedManager(manager);
        const auto queueNegotiatedResolution =
            [guardedManager](const QSize& videoSize) {
                if (!guardedManager) {
                    return;
                }
                QMetaObject::invokeMethod(
                    guardedManager.data(),
                    [guardedManager, videoSize]() {
                        if (guardedManager) {
                            guardedManager->setNegotiatedPulledVideoResolution(
                                videoSize);
                        }
                    },
                    Qt::QueuedConnection);
            };
        (void) PulledVideoResolutionProbe::install(
            sink,
            parent,
            queueNegotiatedResolution);

        if (widget) {
            QPointer<QQuickItem> guardedWidget(widget);
            const auto reportVideoItemResolution =
                [guardedWidget, guardedManager]() {
                    if (!guardedWidget || !guardedManager) {
                        return;
                    }

                    const QSize videoSize(
                        qRound(guardedWidget->implicitWidth()),
                        qRound(guardedWidget->implicitHeight()));
                    guardedManager->setNegotiatedPulledVideoResolution(videoSize);
                };

            connect(widget,
                    &QQuickItem::implicitWidthChanged,
                    manager,
                    reportVideoItemResolution);
            connect(widget,
                    &QQuickItem::implicitHeightChanged,
                    manager,
                    reportVideoItemResolution);
            QMetaObject::invokeMethod(
                manager,
                reportVideoItemResolution,
                Qt::QueuedConnection);
        }
    }

    if (isSecondaryVideoReceiver && roukeManager) {
        // The probe publishes only after a real decoded buffer has arrived.
        // RoukeControlManager consumes the receiver's videoSizeChanged signal
        // and rejects callbacks which belong to a detached receiver.
        (void) PulledVideoResolutionProbe::install(sink, parent);
    }
#endif

    return sink;
}

CustomOverrideInterceptor::CustomOverrideInterceptor()
    : QQmlAbstractUrlInterceptor()
{
}

QUrl CustomOverrideInterceptor::intercept(const QUrl &url, QQmlAbstractUrlInterceptor::DataType type)
{
    using DataType = QQmlAbstractUrlInterceptor::DataType;

    switch (type) {
    case DataType::QmlFile:
    case DataType::JavaScriptFile:
    case DataType::QmldirFile:
    case DataType::UrlString:
        if (url.scheme() == QStringLiteral("qrc")) {
            const QString origPath = url.path();
            QStringList overrideCandidates;
            overrideCandidates << QStringLiteral(":/Custom%1").arg(origPath);

            if (origPath.startsWith(QStringLiteral("/qt/qml/"))) {
                overrideCandidates << QStringLiteral(":/Custom/qml/%1").arg(origPath.mid(QStringLiteral("/qt/qml/").size()));
            } else if (origPath.startsWith(QStringLiteral("/QGroundControl/"))) {
                overrideCandidates << QStringLiteral(":/Custom/qml%1").arg(origPath);
            }

            // 只替换 custom.qrc 中实际存在的文件，其他 QML 继续使用 QGC 原生资源。
            for (const QString &overrideResource : overrideCandidates) {
                if (QFile::exists(overrideResource)) {
                    QUrl result;
                    result.setScheme(QStringLiteral("qrc"));
                    result.setPath('/' + overrideResource.mid(2));
                    return result;
                }
            }
        }
        break;
    default:
        break;
    }

    return url;
}
