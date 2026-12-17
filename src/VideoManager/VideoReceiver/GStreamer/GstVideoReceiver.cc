/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

//-----------------------------------------------------------------------------
// Our pipeline look like this:
//
//              +-->queue-->_decoderValve[-->_decoder-->_videoSink]
//              |
// _source-->_tee
//              |
//              +-->queue-->_recorderValve[-->_fileSink]
//-----------------------------------------------------------------------------

#include "GstVideoReceiver.h"
#include "GStreamerHelpers.h"
#include "QGCLoggingCategory.h"

#ifdef QGC_CUSTOM_RTSP_SOURCE_HEADER
#include QGC_CUSTOM_RTSP_SOURCE_HEADER
#endif

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QDebug>
#include <QtCore/QUrl>
#include <QtCore/QVariant>
#include <QtQuick/QQuickItem>

#include <gst/gst.h>
#include <gst/rtsp/gstrtspmessage.h>

QGC_LOGGING_CATEGORY(GstVideoReceiverLog, "qgc.videomanager.videoreceiver.gstreamer.gstvideoreceiver")

namespace {
constexpr uint32_t kMinimumRtspTimeoutSeconds = 8;
constexpr guint64 kRtspTeardownTimeoutNanoseconds = GST_SECOND;
constexpr const char *kExplicitH265DecoderFactoryProperty =
    "customAndroidH265DecoderFactory";
constexpr const char *kH265ParserOutputFormatProperty =
    "customAndroidH265ParserOutputFormat";

struct ObjectPipelineContext {
    QString uri;
    QString explicitH265DecoderFactory;
    QString h265ParserOutputFormat;
    quint64 generation = 0;
};

struct ReceiverPipelineProbeContext : ObjectPipelineContext {
    GstVideoReceiver *receiver = nullptr;
};

struct DecoderOutputProbeContext : ReceiverPipelineProbeContext {
    QString plugin;
    QString factory;
};

struct H265ParameterSetGateContext {
    QString uri;
    quint64 generation = 0;
    quint64 droppedAccessUnits = 0;
};

struct H265AnnexBBootstrapScan {
    bool mapped = false;
    bool foundNal = false;
    bool vps = false;
    bool sps = false;
    bool pps = false;
    bool ppsAfterSps = false;
    bool irap = false;
    bool parameterSetsBeforeIrap = false;

    bool complete() const
    {
        // h265parse treats VPS as optional; SPS and PPS are the required
        // picture headers. Preserve and report VPS when present, but do not
        // permanently block an otherwise valid byte-stream without it.
        return mapped && foundNal && parameterSetsBeforeIrap;
    }
};

GQuark pipelineContextQuark()
{
    static const GQuark quark =
        g_quark_from_static_string("qgc-video-pipeline-context");
    return quark;
}

GQuark explicitDecoderQuark()
{
    static const GQuark quark =
        g_quark_from_static_string("qgc-explicit-h265-decoder");
    return quark;
}

bool isExplicitDecoder(GstElement *element)
{
    return element
        && GPOINTER_TO_INT(g_object_get_qdata(
               G_OBJECT(element), explicitDecoderQuark())) != 0;
}

void destroyObjectPipelineContext(gpointer data)
{
    delete static_cast<ObjectPipelineContext *>(data);
}

void destroyReceiverPipelineProbeContext(gpointer data)
{
    delete static_cast<ReceiverPipelineProbeContext *>(data);
}

void destroyDecoderOutputProbeContext(gpointer data)
{
    delete static_cast<DecoderOutputProbeContext *>(data);
}

void destroyH265ParameterSetGateContext(gpointer data)
{
    delete static_cast<H265ParameterSetGateContext *>(data);
}

void setObjectPipelineContext(GObject *object,
                              const QString &uri,
                              quint64 generation,
                              const QString &explicitH265DecoderFactory = {},
                              const QString &h265ParserOutputFormat = {})
{
    if (!object) {
        return;
    }

    auto *const context = new ObjectPipelineContext;
    context->uri = uri;
    context->explicitH265DecoderFactory = explicitH265DecoderFactory;
    context->h265ParserOutputFormat = h265ParserOutputFormat;
    context->generation = generation;
    g_object_set_qdata_full(object,
                            pipelineContextQuark(),
                            context,
                            destroyObjectPipelineContext);
}

const ObjectPipelineContext *objectPipelineContext(GObject *object)
{
    return object
        ? static_cast<const ObjectPipelineContext *>(
              g_object_get_qdata(object, pipelineContextQuark()))
        : nullptr;
}

VideoReceiver::VIDEO_CODEC videoCodecFromCaps(const GstCaps *caps)
{
    if (!caps || gst_caps_is_any(caps) || gst_caps_is_empty(caps)) {
        return VideoReceiver::VIDEO_CODEC_UNKNOWN;
    }

    for (guint index = 0; index < gst_caps_get_size(caps); ++index) {
        const GstStructure *const structure =
            gst_caps_get_structure(caps, index);
        if (!structure) {
            continue;
        }

        const gchar *const mediaType = gst_structure_get_name(structure);
        if (g_strcmp0(mediaType, "video/x-h264") == 0) {
            return VideoReceiver::VIDEO_CODEC_H264;
        }
        if (g_strcmp0(mediaType, "video/x-h265") == 0) {
            return VideoReceiver::VIDEO_CODEC_H265;
        }

        if (g_strcmp0(mediaType, "application/x-rtp") == 0) {
            const gchar *const encodingName =
                gst_structure_get_string(structure, "encoding-name");
            if (encodingName
                && g_ascii_strcasecmp(encodingName, "H264") == 0) {
                return VideoReceiver::VIDEO_CODEC_H264;
            }
            if (encodingName
                && g_ascii_strcasecmp(encodingName, "H265") == 0) {
                return VideoReceiver::VIDEO_CODEC_H265;
            }
        }
    }

    return VideoReceiver::VIDEO_CODEC_UNKNOWN;
}

bool capsAreCompatibleH265(const GstCaps *caps)
{
    if (!caps || gst_caps_is_any(caps) || gst_caps_is_empty(caps)
        || gst_caps_get_size(caps) == 0) {
        return false;
    }

    GstCaps *const h265Caps = gst_caps_from_string("video/x-h265");
    const bool compatible = h265Caps
        && gst_caps_can_intersect(caps, h265Caps);
    if (h265Caps) {
        gst_caps_unref(h265Caps);
    }
    return compatible;
}

bool usesH265ByteStreamRoute(const ObjectPipelineContext *pipelineContext)
{
    return pipelineContext
        && pipelineContext->h265ParserOutputFormat.compare(
               QStringLiteral("byte-stream"),
               Qt::CaseInsensitive) == 0;
}

H265AnnexBBootstrapScan scanH265AnnexBBootstrap(GstBuffer *buffer)
{
    H265AnnexBBootstrapScan result;
    if (!buffer) {
        return result;
    }

    GstMapInfo map = {};
    if (!gst_buffer_map(buffer, &map, GST_MAP_READ)) {
        return result;
    }
    result.mapped = true;

    // This gate is only installed for the frozen byte-stream/AU route. In an
    // Annex-B stream, emulation prevention keeps 00 00 01 out of NAL payloads,
    // so scanning three- and four-byte start codes is sufficient here and
    // avoids adding another codec-parser dependency to the receiver core.
    for (gsize offset = 0; offset + 3 < map.size;) {
        gsize nalHeaderOffset = G_MAXSIZE;
        if (offset + 4 < map.size
            && map.data[offset] == 0
            && map.data[offset + 1] == 0
            && map.data[offset + 2] == 0
            && map.data[offset + 3] == 1) {
            nalHeaderOffset = offset + 4;
        } else if (map.data[offset] == 0
                   && map.data[offset + 1] == 0
                   && map.data[offset + 2] == 1) {
            nalHeaderOffset = offset + 3;
        }

        if (nalHeaderOffset == G_MAXSIZE) {
            ++offset;
            continue;
        }
        if (nalHeaderOffset + 1 >= map.size) {
            break;
        }

        result.foundNal = true;
        const guint nalType = (map.data[nalHeaderOffset] >> 1) & 0x3f;
        result.vps = result.vps || nalType == 32;
        result.sps = result.sps || nalType == 33;
        if (nalType == 34) {
            result.pps = true;
            result.ppsAfterSps = result.ppsAfterSps || result.sps;
        }
        // BLA, IDR and CRA occupy HEVC NAL unit types 16..21. Do not accept
        // reserved IRAP types 22/23 as a usable decoder bootstrap picture.
        const bool isIrap = nalType >= 16 && nalType <= 21;
        result.irap = result.irap || isIrap;
        if (isIrap && result.ppsAfterSps) {
            result.parameterSetsBeforeIrap = true;
        }
        offset = nalHeaderOffset + 2;
    }

    gst_buffer_unmap(buffer, &map);
    return result;
}

void configureH265ByteStreamParser(GstBin *bin,
                                   GstBin * /* subBin */,
                                   GstElement *element,
                                   gpointer /* data */)
{
    const ObjectPipelineContext *const pipelineContext = bin
        ? objectPipelineContext(G_OBJECT(bin)) : nullptr;
    if (!usesH265ByteStreamRoute(pipelineContext) || !element) {
        return;
    }

    GstElementFactory *const factory = gst_element_get_factory(element);
    const gchar *const factoryName = factory
        ? gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory)) : nullptr;
    if (g_strcmp0(factoryName, "h265parse") != 0) {
        return;
    }

    GObjectClass *const objectClass = G_OBJECT_GET_CLASS(element);
    GParamSpec *const configIntervalProperty =
        g_object_class_find_property(objectClass, "config-interval");
    if (!configIntervalProperty
        || !(configIntervalProperty->flags & G_PARAM_WRITABLE)) {
        qCWarning(GstVideoReceiverLog)
            << "Unable to enable H.265 parameter-set repetition on source parser"
            << "uri" << pipelineContext->uri
            << "generation" << pipelineContext->generation;
        return;
    }

    g_object_set(element, "config-interval", -1, nullptr);

    // GStreamer 1.22 currently parses H.265 even when upstream caps already
    // look compatible. Keep this explicit when the property is available so
    // a future passthrough optimization cannot bypass parameter-set caching.
    GParamSpec *const disablePassthroughProperty =
        g_object_class_find_property(objectClass, "disable-passthrough");
    const bool passthroughDisabled = disablePassthroughProperty
        && (disablePassthroughProperty->flags & G_PARAM_WRITABLE);
    if (passthroughDisabled) {
        g_object_set(element, "disable-passthrough", TRUE, nullptr);
    }

    qCInfo(GstVideoReceiverLog)
        << "Configured generation-scoped H.265 byte-stream source parser"
        << "uri" << pipelineContext->uri
        << "generation" << pipelineContext->generation
        << "configInterval" << -1
        << "disablePassthrough" << passthroughDisabled;
}

GstPadProbeReturn gateH265ByteStreamUntilBootstrap(
    GstPad *,
    GstPadProbeInfo *info,
    gpointer data)
{
    auto *const context =
        static_cast<H265ParameterSetGateContext *>(data);
    GstBuffer *const buffer = info
        ? gst_pad_probe_info_get_buffer(info) : nullptr;
    if (!context || !buffer) {
        return GST_PAD_PROBE_OK;
    }

    const H265AnnexBBootstrapScan bootstrap =
        scanH265AnnexBBootstrap(buffer);
    if (bootstrap.complete()) {
        qCInfo(GstVideoReceiverLog)
            << "Released H.265 byte-stream decoder input at complete Annex-B bootstrap access unit"
            << "uri" << context->uri
            << "generation" << context->generation
            << "droppedAccessUnits" << context->droppedAccessUnits
            << "vps" << bootstrap.vps
            << "sps" << bootstrap.sps
            << "pps" << bootstrap.pps
            << "ppsAfterSps" << bootstrap.ppsAfterSps
            << "irap" << bootstrap.irap
            << "parameterSetsBeforeIrap"
            << bootstrap.parameterSetsBeforeIrap
            << "bufferDelta"
            << GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DELTA_UNIT)
            << "bufferHeader"
            << GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_HEADER);
        return GST_PAD_PROBE_REMOVE;
    }

    // Do not infer decoder readiness from BUFFER_FLAG_HEADER or from a
    // non-delta flag: HEADER also covers SEI, while h265parse can mark an
    // ordinary I picture non-delta without inserting parameter sets. The
    // generation-scoped source parser puts its cached parameter sets in the
    // same byte-stream buffer as every IRAP. SPS+PPS+IRAP is the exact parser
    // bootstrap boundary; VPS is preserved and reported when the stream has
    // one, but h265parse does not require it for valid picture headers.
    ++context->droppedAccessUnits;
    if (context->droppedAccessUnits == 1) {
        qCInfo(GstVideoReceiverLog)
            << "Holding H.265 byte-stream decoder input until a complete Annex-B bootstrap access unit"
            << "uri" << context->uri
            << "generation" << context->generation
            << "mapped" << bootstrap.mapped
            << "foundNal" << bootstrap.foundNal
            << "vps" << bootstrap.vps
            << "sps" << bootstrap.sps
            << "pps" << bootstrap.pps
            << "ppsAfterSps" << bootstrap.ppsAfterSps
            << "irap" << bootstrap.irap
            << "parameterSetsBeforeIrap"
            << bootstrap.parameterSetsBeforeIrap;
    }
    return GST_PAD_PROBE_DROP;
}

bool installH265ParameterSetGate(
    GstElement *decoder,
    const ObjectPipelineContext *pipelineContext,
    int videoCodec)
{
    if (!usesH265ByteStreamRoute(pipelineContext)
        || videoCodec != VideoReceiver::VIDEO_CODEC_H265) {
        return true;
    }

    GstPad *const sinkPad = decoder
        ? gst_element_get_static_pad(decoder, "sink") : nullptr;
    if (!sinkPad) {
        qCWarning(GstVideoReceiverLog)
            << "Unable to install H.265 parameter-set gate: decoder has no static sink pad"
            << "uri" << pipelineContext->uri
            << "generation" << pipelineContext->generation;
        return false;
    }

    auto *const gateContext = new H265ParameterSetGateContext;
    gateContext->uri = pipelineContext->uri;
    gateContext->generation = pipelineContext->generation;
    const gulong probeId = gst_pad_add_probe(
        sinkPad,
        GST_PAD_PROBE_TYPE_BUFFER,
        gateH265ByteStreamUntilBootstrap,
        gateContext,
        destroyH265ParameterSetGateContext);
    gst_object_unref(sinkPad);

    if (probeId == 0) {
        delete gateContext;
        qCWarning(GstVideoReceiverLog)
            << "Unable to install H.265 parameter-set gate"
            << "uri" << pipelineContext->uri
            << "generation" << pipelineContext->generation;
        return false;
    }

    qCInfo(GstVideoReceiverLog)
        << "Armed H.265 byte-stream decoder input for parameter-set/random-access bootstrap"
        << "uri" << pipelineContext->uri
        << "generation" << pipelineContext->generation;
    return true;
}

void elementFactoryIdentity(GstElementFactory *factory,
                            QString &pluginName,
                            QString &factoryName)
{
    pluginName = QStringLiteral("unknown");
    factoryName = QStringLiteral("unknown");
    if (!factory) {
        return;
    }

    GstPluginFeature *const feature = GST_PLUGIN_FEATURE(factory);
    const gchar *const featureName = gst_plugin_feature_get_name(feature);
    if (featureName) {
        factoryName = QString::fromUtf8(featureName);
    }

    GstPlugin *const plugin = gst_plugin_feature_get_plugin(feature);
    if (plugin) {
        const gchar *const name = gst_plugin_get_name(plugin);
        if (name) {
            pluginName = QString::fromUtf8(name);
        }
        gst_object_unref(plugin);
    }
}
}

GstVideoReceiver::GstVideoReceiver(QObject *parent)
    : VideoReceiver(parent)
    , _worker(new GstVideoWorker(this))
{
    // qCDebug(GstVideoReceiverLog) << this;

    _worker->start();
    (void) connect(&_watchdogTimer, &QTimer::timeout, this, &GstVideoReceiver::_watchdog);
    _watchdogTimer.start(1000);
}

GstVideoReceiver::~GstVideoReceiver()
{
    stop();
    _worker->shutdown();

    // qCDebug(GstVideoReceiverLog) << this;
}

void GstVideoReceiver::start(uint32_t timeout)
{
    const QString startUri = _uri;
    const bool lowLatencyMode = lowLatency();
    const QString explicitH265DecoderFactory =
        property(kExplicitH265DecoderFactoryProperty).toString().trimmed();
    const QString h265ParserOutputFormat =
        property(kH265ParserOutputFormatProperty).toString().trimmed();
    quint64 generation = 0;
    while (generation == 0) {
        generation = _pipelineGenerationCounter.fetch_add(1) + 1;
    }

    if (!startUri.isEmpty()) {
        emit onStartAttempt(startUri);
    }

    if (_needDispatch()) {
        // Freeze all GUI-owned configuration before crossing to the private
        // worker. Fact changes may update the receiver while this generation
        // is still queued; the worker must never read a concurrently-mutated
        // implicitly-shared QString, dynamic property, or silently start a
        // different URI/decoder route.
        _worker->dispatch(
            [this,
             timeout,
             startUri,
             lowLatencyMode,
             generation,
             explicitH265DecoderFactory,
             h265ParserOutputFormat]() {
                _start(timeout,
                       startUri,
                       lowLatencyMode,
                       generation,
                       explicitH265DecoderFactory,
                       h265ParserOutputFormat);
            });
        return;
    }

    _start(timeout,
           startUri,
           lowLatencyMode,
           generation,
           explicitH265DecoderFactory,
           h265ParserOutputFormat);
}

void GstVideoReceiver::_start(uint32_t timeout,
                              const QString &startUri,
                              bool lowLatencyMode,
                              quint64 generation,
                              const QString &explicitH265DecoderFactory,
                              const QString &h265ParserOutputFormat)
{
    if (_pipeline) {
        qCDebug(GstVideoReceiverLog) << "Already running!" << startUri;
        _dispatchSignal([this]() { emit onStartComplete(STATUS_INVALID_STATE); });
        return;
    }

    if (startUri.isEmpty()) {
        qCDebug(GstVideoReceiverLog) << "Failed because URI is not specified";
        _dispatchSignal([this]() { emit onStartComplete(STATUS_INVALID_URL); });
        return;
    }

    _resetPipelineDiagnostics();
    _setPipelineUri(startUri);
    _activePipelineGeneration.store(generation);
    _dispatchSignal([this, startUri, generation]() {
        emit videoPipelineGenerationStarted(startUri, generation);
    });

    _rtspTeardownPending.store(false);
    _lastRtspMethod.store(static_cast<int>(GST_RTSP_INVALID));

    const bool isRtsp = QUrl(startUri).scheme().startsWith(
        QStringLiteral("rtsp"), Qt::CaseInsensitive);
    if (isRtsp) {
        const bool uriChanged = _lastRtspUri != startUri;
        if (uriChanged) {
            // OPTIONS compatibility is a property of the server/URI. Never
            // leak it to a different stream.
            _rtspOptionsCompatibility.store(0);
            _lastRtspUri = startUri;
            _lastReportedRtspResourceError.store(-1);
        }
    } else {
        _lastRtspUri.clear();
        _rtspOptionsCompatibility.store(0);
        _lastReportedRtspResourceError.store(-1);
    }
    _activeRtspOptionsCompatibility.store(
        _rtspOptionsCompatibility.load());
    _timeout = isRtsp ? qMax(timeout, kMinimumRtspTimeoutSeconds) : timeout;
    _buffer = lowLatencyMode ? -1 : 0;

    if (isRtsp && _timeout != timeout) {
        qCWarning(GstVideoReceiverLog)
            << "Raised an unsafe RTSP timeout" << timeout
            << "to" << _timeout << "seconds for" << startUri;
    } else if (!isRtsp) {
        qCDebug(GstVideoReceiverLog)
            << "Starting" << startUri << ", lowLatency" << lowLatencyMode
            << ", timeout" << _timeout;
    }

    _endOfStream = false;

    bool running = false;
    bool pipelineUp = false;

    GstElement *decoderQueue = nullptr;
    GstElement *recorderQueue = nullptr;

    do {
        _tee = gst_element_factory_make("tee", nullptr);
        if (!_tee)  {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('tee') failed";
            break;
        }

        GstPad *pad = gst_element_get_static_pad(_tee, "sink");
        if (!pad) {
            qCCritical(GstVideoReceiverLog) << "gst_element_get_static_pad() failed";
            break;
        }

        _lastSourceFrameTime = 0;

        auto *const teeProbeContext = new ReceiverPipelineProbeContext;
        teeProbeContext->receiver = this;
        teeProbeContext->uri = startUri;
        teeProbeContext->generation = generation;
        _teeProbeId = gst_pad_add_probe(
            pad,
            static_cast<GstPadProbeType>(GST_PAD_PROBE_TYPE_BUFFER
                                         | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM),
            _teeProbe,
            teeProbeContext,
            destroyReceiverPipelineProbeContext);
        if (_teeProbeId == 0) {
            delete teeProbeContext;
            qCCritical(GstVideoReceiverLog)
                << "Unable to install source diagnostics probe";
            gst_clear_object(&pad);
            break;
        }
        gst_clear_object(&pad);

        decoderQueue = gst_element_factory_make("queue", nullptr);
        if (!decoderQueue)  {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('queue') failed";
            break;
        }

        _decoderValve = gst_element_factory_make("valve", nullptr);
        if (!_decoderValve)  {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('valve') failed";
            break;
        }

        g_object_set(_decoderValve,
                     "drop", TRUE,
                     nullptr);

        recorderQueue = gst_element_factory_make("queue", nullptr);
        if (!recorderQueue)  {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('queue') failed";
            break;
        }

        _recorderValve = gst_element_factory_make("valve", nullptr);
        if (!_recorderValve) {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('valve') failed";
            break;
        }

        g_object_set(_recorderValve,
                     "drop", TRUE,
                     nullptr);

        _pipeline = gst_pipeline_new("receiver");
        if (!_pipeline) {
            qCCritical(GstVideoReceiverLog) << "gst_pipeline_new() failed";
            break;
        }

        setObjectPipelineContext(G_OBJECT(_pipeline),
                                 startUri,
                                 generation,
                                 explicitH265DecoderFactory,
                                 h265ParserOutputFormat);

        g_object_set(_pipeline,
                     "message-forward", TRUE,
                     nullptr);

        _source = _makeSource(startUri);
        if (!_source) {
            qCCritical(GstVideoReceiverLog) << "_makeSource() failed";
            break;
        }

        gst_bin_add_many(GST_BIN(_pipeline), _source, _tee, decoderQueue, _decoderValve, recorderQueue, _recorderValve, nullptr);

        pipelineUp = true;

        GstPad *srcPad = nullptr;
        GstIterator *it = gst_element_iterate_src_pads(_source);
        GValue vpad = G_VALUE_INIT;
        switch (gst_iterator_next(it, &vpad)) {
            case GST_ITERATOR_OK:
                srcPad = GST_PAD(g_value_get_object(&vpad));
                (void) gst_object_ref(srcPad);
                (void) g_value_reset(&vpad);
                break;
            case GST_ITERATOR_RESYNC:
                gst_iterator_resync(it);
                break;
            default:
                break;
        }
        g_value_unset(&vpad);
        gst_iterator_free(it);

        if (srcPad) {
            _onNewSourcePad(srcPad);
            gst_clear_object(&srcPad);
        } else {
            (void) g_signal_connect(_source, "pad-added", G_CALLBACK(_onNewPad), this);
        }

        if (!gst_element_link_many(_tee, decoderQueue, _decoderValve, nullptr)) {
            qCCritical(GstVideoReceiverLog) << "Unable to link decoder queue";
            break;
        }

        if (!gst_element_link_many(_tee, recorderQueue, _recorderValve, nullptr)) {
            qCCritical(GstVideoReceiverLog) << "Unable to link recorder queue";
            break;
        }

        GstBus *bus = gst_pipeline_get_bus(GST_PIPELINE(_pipeline));
        if (bus) {
            setObjectPipelineContext(G_OBJECT(bus), startUri, generation);
            gst_bus_enable_sync_message_emission(bus);
            (void) g_signal_connect(bus, "sync-message", G_CALLBACK(_onBusMessage), this);
            gst_clear_object(&bus);
        }

        GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-initial");
        running = (gst_element_set_state(_pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE);
    } while(0);

    if (!running) {
        qCCritical(GstVideoReceiverLog) << "Failed";

        if (_pipeline) {
            _rtspTeardownPending.store(true);
            (void) gst_element_set_state(_pipeline, GST_STATE_NULL);
            gst_clear_object(&_pipeline);
        }

        if (!pipelineUp) {
            gst_clear_object(&_recorderValve);
            gst_clear_object(&recorderQueue);
            gst_clear_object(&_decoderValve);
            gst_clear_object(&decoderQueue);
            gst_clear_object(&_tee);
            gst_clear_object(&_source);
        }
        _activePipelineGeneration.store(0);
        _setPipelineUri(QString());
        _resetPipelineDiagnostics();

        // Rate limit restarts on failure. This sleep is OK because we're in the video worker thread.
        QThread::sleep(1);
        _dispatchSignal([this]() { emit onStartComplete(STATUS_FAIL); });
    } else {
        GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-started");
        qCDebug(GstVideoReceiverLog) << "Started" << startUri;

        // A successful start generation owns exactly one stop completion.
        // Multiple queued stop requests must not each trigger an owner-side
        // restart timer for the same pipeline.
        _stopCompletionPending = true;
        _dispatchSignal([this]() { emit onStartComplete(STATUS_OK); });
    }
}

void GstVideoReceiver::stop()
{
    if (_needDispatch()) {
        _worker->dispatch([this]() { stop(); });
        return;
    }

    const QString stoppingUri = _pipelineUri();

    if (!_pipeline && !_stopCompletionPending) {
        // start()/stop() are queued on the private worker. More than one GUI
        // side restart request can therefore leave a stale stop behind the
        // stop that already released the pipeline. Do not emit another
        // onStopComplete: every completion schedules another owner restart.
        qCDebug(GstVideoReceiverLog)
            << "Ignoring redundant stop; receiver has no active pipeline"
            << stoppingUri;
        return;
    }

    qCDebug(GstVideoReceiverLog) << "Stopping" << stoppingUri;

    if (_teeProbeId != 0) {
        GstPad *sinkpad = gst_element_get_static_pad(_tee, "sink");
        if (sinkpad) {
            gst_pad_remove_probe(sinkpad, _teeProbeId);
            gst_clear_object(&sinkpad);
        }
        _teeProbeId = 0;
    }

    if (_pipeline) {
        GstBus *bus = gst_pipeline_get_bus(GST_PIPELINE(_pipeline));
        if (bus) {
            gst_bus_disable_sync_message_emission(bus);
            (void) g_signal_handlers_disconnect_by_data(bus, this);

            gboolean recordingValveClosed = TRUE;
            g_object_get(_recorderValve, "drop", &recordingValveClosed, nullptr);

            if (!recordingValveClosed) {
                (void) gst_element_send_event(_pipeline, gst_event_new_eos());

                GstMessage *msg = gst_bus_timed_pop_filtered(bus, GST_CLOCK_TIME_NONE, (GstMessageType)(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
                if (msg) {
                    switch (GST_MESSAGE_TYPE(msg)) {
                    case GST_MESSAGE_EOS:
                        qCDebug(GstVideoReceiverLog) << "End of stream received!";
                        break;
                    case GST_MESSAGE_ERROR:
                        qCCritical(GstVideoReceiverLog) << "Error stopping pipeline!";
                        break;
                    default:
                        break;
                    }

                    gst_clear_message(&msg);
                } else {
                    qCCritical(GstVideoReceiverLog) << "gst_bus_timed_pop_filtered() failed";
                }
            }

            gst_clear_object(&bus);
        } else {
            qCCritical(GstVideoReceiverLog) << "gst_pipeline_get_bus() failed";
        }

        // rtspsrc otherwise sends PAUSE while the pipeline passes through
        // PAUSED on its way to NULL. The before-send callback suppresses only
        // that teardown-time PAUSE and leaves TEARDOWN enabled.
        _rtspTeardownPending.store(true);
        (void) gst_element_set_state(_pipeline, GST_STATE_NULL);

        // FIXME: check if branch is connected and remove all elements from branch
        if (_fileSink) {
           _shutdownRecordingBranch();
        }

        if (_videoSink) {
            _shutdownDecodingBranch();
        }
        _clearDiagnosticDecoder();

        GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-stopped");

        gst_clear_object(&_pipeline);
        _pipeline = nullptr;

        _recorderValve = nullptr;
        _decoderValve = nullptr;
        _tee = nullptr;
        _source = nullptr;
        // Keep teardown mode set until the next _start(). set_state(NULL)
        // may complete asynchronously, and a late rtspsrc before-send(PAUSE)
        // must still be suppressed after the pipeline reference is cleared.
        _activePipelineGeneration.store(0);
        _setPipelineUri(QString());
        _resetPipelineDiagnostics();

        _lastSourceFrameTime = 0;

        if (_streaming) {
            _streaming = false;
            qCDebug(GstVideoReceiverLog) << "Streaming stopped" << stoppingUri;
            _dispatchSignal([this]() { emit streamingChanged(_streaming); });
        } else {
            qCDebug(GstVideoReceiverLog) << "Streaming did not start" << stoppingUri;
        }
    }

    if (_activePipelineGeneration.exchange(0) != 0) {
        _setPipelineUri(QString());
        _resetPipelineDiagnostics();
    }

    qCDebug(GstVideoReceiverLog) << "Stopped" << stoppingUri;

    if (_stopCompletionPending) {
        _stopCompletionPending = false;
        _dispatchSignal([this]() { emit onStopComplete(STATUS_OK); });
    }
}

void GstVideoReceiver::startDecoding(void *sink)
{
    if (!sink) {
        qCCritical(GstVideoReceiverLog) << "VideoSink is NULL" << _pipelineUri();
        return;
    }

    if (_needDispatch()) {
        _worker->dispatch([this, sink]() mutable { startDecoding(sink); });
        return;
    }

    qCDebug(GstVideoReceiverLog) << "Starting decoding" << _pipelineUri();

    if (!_widget) {
        qCDebug(GstVideoReceiverLog) << "Video Widget is NULL" << _pipelineUri();
        _dispatchSignal([this]() { emit onStartDecodingComplete(STATUS_FAIL); });
        return;
    }

    if (!_pipeline) {
        gst_clear_object(&_videoSink);
    }

    if (_videoSink || _decoding) {
        qCDebug(GstVideoReceiverLog) << "Already decoding!" << _pipelineUri();
        _dispatchSignal([this]() { emit onStartDecodingComplete(STATUS_INVALID_STATE); });
        return;
    }

    GstElement *videoSink = GST_ELEMENT(sink);
    GstPad *pad = gst_element_get_static_pad(videoSink, "sink");
    if (!pad) {
        qCCritical(GstVideoReceiverLog) << "Unable to find sink pad of video sink" << _pipelineUri();
        _dispatchSignal([this]() { emit onStartDecodingComplete(STATUS_FAIL); });
        return;
    }

    _lastVideoFrameTime = 0;
    _resetVideoSink = true;
    _decoderFrameReceived.store(false);
    _sinkFrameReceived.store(false);

    gst_clear_object(&pad);

    _videoSink = videoSink;
    gst_object_ref(_videoSink);

    _removingDecoder = false;

    if (!_streaming) {
        _dispatchSignal([this]() { emit onStartDecodingComplete(STATUS_OK); });
        return;
    }

    // qml6glsink must enter READY/PAUSED before decodebin creates an Android
    // MediaCodec path. Adding the GL sink only after the decoder exposes its
    // dynamic src pad is too late: the decoder has already negotiated without
    // the Qt GL context and a second hardware-decoded stream can remain black.
    if (!_ensureVideoSinkInPipeline()) {
        qCCritical(GstVideoReceiverLog)
            << "Unable to prepare video sink before decoder negotiation"
            << _pipelineUri();
        _shutdownDecodingBranch();
        _dispatchSignal([this]() { emit onStartDecodingComplete(STATUS_FAIL); });
        return;
    }

    if (!_addDecoder(_decoderValve)) {
        qCCritical(GstVideoReceiverLog) << "_addDecoder() failed" << _pipelineUri();
        _shutdownDecodingBranch();
        _dispatchSignal([this]() { emit onStartDecodingComplete(STATUS_FAIL); });
        return;
    }

    const ObjectPipelineContext *const pipelineContext = _pipeline
        ? objectPipelineContext(G_OBJECT(_pipeline)) : nullptr;
    if (!installH265ParameterSetGate(_decoder,
                                     pipelineContext,
                                     _actualVideoCodec.load())) {
        qCCritical(GstVideoReceiverLog)
            << "Unable to prepare H.265 byte-stream decoder input"
            << _pipelineUri();
        _shutdownDecodingBranch();
        _dispatchSignal([this]() { emit onStartDecodingComplete(STATUS_FAIL); });
        return;
    }

    g_object_set(_decoderValve,
                 "drop", FALSE,
                 nullptr);

    qCDebug(GstVideoReceiverLog) << "Decoding started" << _pipelineUri();

    _dispatchSignal([this]() { emit onStartDecodingComplete(STATUS_OK); });
}

void GstVideoReceiver::stopDecoding()
{
    if (_needDispatch()) {
        _worker->dispatch([this]() { stopDecoding(); });
        return;
    }

    qCDebug(GstVideoReceiverLog) << "Stopping decoding" << _pipelineUri();

    if (!_pipeline || !_decoding) {
        qCDebug(GstVideoReceiverLog) << "Not decoding!" << _pipelineUri();
        _dispatchSignal([this]() { emit onStopDecodingComplete(STATUS_INVALID_STATE); });
        return;
    }

    g_object_set(_decoderValve,
                 "drop", TRUE,
                 nullptr);

    _removingDecoder = true;

    const bool ret = _unlinkBranch(_decoderValve);

    // FIXME: it is much better to emit onStopDecodingComplete() after decoding is really stopped
    // (which happens later due to async design) but as for now it is also not so bad...
    _dispatchSignal([this, ret](){ emit onStopDecodingComplete(ret ? STATUS_OK : STATUS_FAIL); });
}

void GstVideoReceiver::startRecording(const QString &videoFile, FILE_FORMAT format)
{
    if (_needDispatch()) {
        const QString cachedVideoFile = videoFile;
        _worker->dispatch([this, cachedVideoFile, format]() { startRecording(cachedVideoFile, format); });
        return;
    }

    qCDebug(GstVideoReceiverLog) << "Starting recording" << _pipelineUri();

    if (!_pipeline) {
        qCDebug(GstVideoReceiverLog) << "Streaming is not active!" << _pipelineUri();
        _dispatchSignal([this](){ emit onStartRecordingComplete(STATUS_INVALID_STATE); });
        return;
    }

    if (_recording) {
        qCDebug(GstVideoReceiverLog) << "Already recording!" << _pipelineUri();
        _dispatchSignal([this]() { emit onStartRecordingComplete(STATUS_INVALID_STATE); });
        return;
    }

    qCDebug(GstVideoReceiverLog) << "New video file:" << videoFile << _pipelineUri();

    _fileSink = _makeFileSink(videoFile, format);
    if (!_fileSink) {
        qCCritical(GstVideoReceiverLog) << "_makeFileSink() failed" << _pipelineUri();
        _dispatchSignal([this]() { emit onStartRecordingComplete(STATUS_FAIL); });
        return;
    }

    _removingRecorder = false;

    (void) gst_object_ref(_fileSink);

    gst_bin_add(GST_BIN(_pipeline), _fileSink);

    if (!gst_element_link(_recorderValve, _fileSink)) {
        qCCritical(GstVideoReceiverLog) << "Failed to link valve and file sink" << _pipelineUri();
        _dispatchSignal([this]() { emit onStartRecordingComplete(STATUS_FAIL); });
        return;
    }

    (void) gst_element_sync_state_with_parent(_fileSink);

    GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-with-filesink");

    // Install a probe on the recording branch to drop buffers until we hit our first keyframe
    // When we hit our first keyframe, we can offset the timestamps appropriately according to the first keyframe time
    // This will ensure the first frame is a keyframe at t=0, and decoding can begin immediately on playback
    GstPad *probepad = gst_element_get_static_pad(_recorderValve, "src");
    if (!probepad) {
        qCCritical(GstVideoReceiverLog) << "gst_element_get_static_pad() failed" << _pipelineUri();
        _dispatchSignal([this]() { emit onStartRecordingComplete(STATUS_FAIL); });
        return;
    }

    (void) gst_pad_add_probe(probepad, GST_PAD_PROBE_TYPE_BUFFER, _keyframeWatch, this, nullptr); // to drop the buffers until key frame is received
    gst_clear_object(&probepad);

    g_object_set(_recorderValve,
                 "drop", FALSE,
                 nullptr);

    _recordingOutput = videoFile;
    _recording = true;
    qCDebug(GstVideoReceiverLog) << "Recording started" << _pipelineUri();
    _dispatchSignal([this]() {
        emit onStartRecordingComplete(STATUS_OK);
        emit recordingChanged(_recording);
    });
}

void GstVideoReceiver::stopRecording()
{
    if (_needDispatch()) {
        _worker->dispatch([this]() { stopRecording(); });
        return;
    }

    qCDebug(GstVideoReceiverLog) << "Stopping recording" << _pipelineUri();

    if (!_pipeline || !_recording) {
        qCDebug(GstVideoReceiverLog) << "Not recording!" << _pipelineUri();
        _dispatchSignal([this]() { emit onStopRecordingComplete(STATUS_INVALID_STATE); });
        return;
    }

    g_object_set(_recorderValve,
                 "drop", TRUE,
                 nullptr);

    _removingRecorder = true;

    const bool ret = _unlinkBranch(_recorderValve);

    // FIXME: it is much better to emit onStopRecordingComplete() after recording is really stopped
    // (which happens later due to async design) but as for now it is also not so bad...
    _dispatchSignal([this, ret]() { emit onStopRecordingComplete(ret ? STATUS_OK : STATUS_FAIL); });
}

void GstVideoReceiver::takeScreenshot(const QString &imageFile)
{
    if (_needDispatch()) {
        const QString cachedImageFile = imageFile;
        _worker->dispatch([this, cachedImageFile]() { takeScreenshot(cachedImageFile); });
        return;
    }

    qCDebug(GstVideoReceiverLog) << "taking screenshot" << _pipelineUri();

    // FIXME: record screenshot here
    _dispatchSignal([this]() { emit onTakeScreenshotComplete(STATUS_NOT_IMPLEMENTED); });
}

void GstVideoReceiver::_watchdog()
{
    _worker->dispatch([this]() {
        if (!_pipeline) {
            return;
        }

        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (_lastSourceFrameTime == 0) {
            _lastSourceFrameTime = now;
        }

        qint64 elapsed = now - _lastSourceFrameTime;
        if (elapsed > _timeout) {
            const QString streamUri = _pipelineUri();
            const bool isRtsp = QUrl(streamUri).scheme().startsWith(
                QStringLiteral("rtsp"), Qt::CaseInsensitive);
            if (isRtsp) {
                qCWarning(GstVideoReceiverLog)
                    << "RTSP stream timeout, no frames for" << elapsed
                    << "seconds" << streamUri;
            } else {
                qCWarning(GstVideoReceiverLog)
                    << "Stream timeout, no frames for" << elapsed
                    << "seconds" << streamUri;
            }
            _dispatchSignal([this]() { emit timeout(); });
            stop();
        }

        if (_decoding && !_removingDecoder) {
            if (_lastVideoFrameTime == 0) {
                _lastVideoFrameTime = now;
            }

            elapsed = now - _lastVideoFrameTime;
            if (elapsed > (_timeout * 2)) {
                qCDebug(GstVideoReceiverLog) << "Video decoder timeout, no frames for" << elapsed << _pipelineUri();
                _dispatchSignal([this]() { emit timeout(); });
                stop();
            }
        }
    });
}

void GstVideoReceiver::_handleEOS()
{
    if (!_pipeline) {
        return;
    }

    if (_endOfStream) {
        stop();
    } else if (_decoding && _removingDecoder) {
        _shutdownDecodingBranch();
    } else if (_recording && _removingRecorder) {
        _shutdownRecordingBranch();
    } /*else {
        qCWarning(GstVideoReceiverLog) << "Unexpected EOS!";
        stop();
    }*/
}

gboolean GstVideoReceiver::_filterParserCaps(GstElement *bin, GstPad *pad, GstElement *element, GstQuery *query, gpointer data)
{
    Q_UNUSED(pad); Q_UNUSED(element); Q_UNUSED(data)

    if (GST_QUERY_TYPE(query) != GST_QUERY_CAPS) {
        return FALSE;
    }

    GstCaps *srcCaps;
    gst_query_parse_caps(query, &srcCaps);
    if (!srcCaps || gst_caps_is_any(srcCaps) || gst_caps_is_empty(srcCaps)
        || gst_caps_get_size(srcCaps) == 0) {
        return FALSE;
    }

    GstCaps *sinkCaps = nullptr;
    GstCaps *filter = nullptr;
    GstStructure *structure = gst_caps_get_structure(srcCaps, 0);
    if (gst_structure_has_name(structure, "video/x-h265")) {
        filter = gst_caps_from_string("video/x-h265");
        if (gst_caps_can_intersect(srcCaps, filter)) {
            const ObjectPipelineContext *const pipelineContext =
                bin ? objectPipelineContext(G_OBJECT(bin)) : nullptr;
            const bool useNativeByteStream = pipelineContext
                && pipelineContext->h265ParserOutputFormat.compare(
                       QStringLiteral("byte-stream"),
                       Qt::CaseInsensitive) == 0;
            sinkCaps = gst_caps_from_string(
                useNativeByteStream
                    ? "video/x-h265,stream-format=byte-stream,alignment=au"
                    : "video/x-h265,stream-format=hvc1");
        }
        gst_clear_caps(&filter);
    } else if (gst_structure_has_name(structure, "video/x-h264")) {
        filter = gst_caps_from_string("video/x-h264");
        if (gst_caps_can_intersect(srcCaps, filter)) {
            sinkCaps = gst_caps_from_string("video/x-h264,stream-format=avc");
        }
        gst_clear_caps(&filter);
    }

    if (sinkCaps) {
        gst_query_set_caps_result(query, sinkCaps);
        gst_clear_caps(&sinkCaps);
        return TRUE;
    }

    return FALSE;
}

GstElement *GstVideoReceiver::_makeSource(const QString &input)
{
    if (input.isEmpty()) {
        qCCritical(GstVideoReceiverLog) << "Failed because URI is not specified";
        return nullptr;
    }

    const QUrl sourceUrl(input);

    const bool isRtsp = sourceUrl.scheme().startsWith("rtsp", Qt::CaseInsensitive);
    const bool isUdp264 = input.contains("udp://", Qt::CaseInsensitive);
    const bool isUdp265 = input.contains("udp265://", Qt::CaseInsensitive);
    const bool isUdpMPEGTS = input.contains("mpegts://", Qt::CaseInsensitive);
    const bool isTcpMPEGTS = input.contains("tcp://", Qt::CaseInsensitive);

    GstElement *source = nullptr;
    GstElement *buffer = nullptr;
    GstElement *tsdemux = nullptr;
    GstElement *parser = nullptr;
    GstElement *bin = nullptr;
    GstElement *srcbin = nullptr;

    do {
        if (isRtsp) {
            if (!GStreamer::is_valid_rtsp_uri(input.toUtf8().constData())) {
                qCCritical(GstVideoReceiverLog) << "Invalid RTSP URI:" << input;
                break;
            }

            source = gst_element_factory_make("rtspsrc", "source");
            if (!source) {
                qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('rtspsrc') failed";
                break;
            }

            (void) g_signal_connect(source,
                                    "before-send",
                                    G_CALLBACK(_onRtspBeforeSend),
                                    this);

            const int optionsCompatibility =
                _activeRtspOptionsCompatibility.load();
            const gboolean useBasicHeaders =
                optionsCompatibility >= 1 ? TRUE : FALSE;
            const gboolean skipOptions =
                optionsCompatibility >= 2 ? TRUE : FALSE;
            // Leave "protocols" at the rtspsrc default. GStreamer then
            // negotiates the available RTP lower transport, including TCP,
            // without a product-specific transport setting.
            g_object_set(source,
                         "location", input.toUtf8().constData(),
                         "latency", 25,
                         // Embedded camera servers often need longer than
                         // rtspsrc's 100 ms default to consume TEARDOWN before
                         // accepting the next client session.
                         "teardown-timeout", kRtspTeardownTimeoutNanoseconds,
                         // Some embedded RTSP implementations close the
                         // control socket when they receive OPTIONS. After
                         // detecting that exact failure, use only the basic
                         // request headers without changing rtspsrc's normal
                         // reconnect behavior for an established UDP stream.
                         "short-header", useBasicHeaders,
                         // In skip mode there is no OPTIONS response, so
                         // rtspsrc would later choose OPTIONS for keepalive.
                         // Do not reintroduce the rejected method after PLAY.
                         "do-rtsp-keep-alive", !skipOptions,
                         nullptr);
#ifdef QGC_CUSTOM_RTSP_SOURCE_HEADER
            CustomRtspSource::configure(source, _tee, input, _activePipelineGeneration.load());
#endif
        } else if (isTcpMPEGTS) {
            source = gst_element_factory_make("tcpclientsrc", "source");
            if (!source) {
                qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('tcpclientsrc') failed";
                break;
            }

            const QString host = sourceUrl.host();
            const quint16 port = sourceUrl.port();
            g_object_set(source,
                         "host", host.toUtf8().constData(),
                         "port", port,
                         nullptr);
        } else if (isUdp264 || isUdp265 || isUdpMPEGTS) {
            source = gst_element_factory_make("udpsrc", "source");
            if (!source) {
                qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('udpsrc') failed";
                break;
            }

            const QString uri = QStringLiteral("udp://%1:%2").arg(sourceUrl.host(), QString::number(sourceUrl.port()));
            g_object_set(source,
                         "uri", uri.toUtf8().constData(),
                         nullptr);

            GstCaps *caps = nullptr;
            if (isUdp264) {
                caps = gst_caps_from_string("application/x-rtp, media=(string)video, clock-rate=(int)90000, encoding-name=(string)H264");
                if (!caps) {
                    qCCritical(GstVideoReceiverLog) << "gst_caps_from_string() failed";
                    break;
                }
            } else if (isUdp265) {
                caps = gst_caps_from_string("application/x-rtp, media=(string)video, clock-rate=(int)90000, encoding-name=(string)H265");
                if (!caps) {
                    qCCritical(GstVideoReceiverLog) << "gst_caps_from_string() failed";
                    break;
                }
            }

            if (caps) {
                g_object_set(source,
                             "caps", caps,
                             nullptr);
                gst_clear_caps(&caps);
            }
        } else {
            qCDebug(GstVideoReceiverLog) << "URI is not recognized";
        }

        if (!source) {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make() for data source failed";
            break;
        }

        bin = gst_bin_new("sourcebin");
        if (!bin) {
            qCCritical(GstVideoReceiverLog) << "gst_bin_new('sourcebin') failed";
            break;
        }

        parser = gst_element_factory_make("parsebin", "parser");
        if (!parser) {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('parsebin') failed";
            break;
        }

        // Copy the immutable generation context onto parsebin itself. Its
        // autoplug query may run on a streaming thread while receiver
        // teardown is in progress, so the callback must not dereference the
        // receiver's mutable _pipeline pointer.
        const ObjectPipelineContext *const pipelineContext = _pipeline
            ? objectPipelineContext(G_OBJECT(_pipeline)) : nullptr;
        if (pipelineContext) {
            setObjectPipelineContext(G_OBJECT(parser),
                                     pipelineContext->uri,
                                     pipelineContext->generation,
                                     pipelineContext->explicitH265DecoderFactory,
                                     pipelineContext->h265ParserOutputFormat);
        }
        (void) g_signal_connect(parser,
                                "deep-element-added",
                                G_CALLBACK(configureH265ByteStreamParser),
                                nullptr);
        (void) g_signal_connect(parser,
                                "autoplug-query",
                                G_CALLBACK(_filterParserCaps),
                                nullptr);

        gst_bin_add_many(GST_BIN(bin), source, parser, nullptr);

        // FIXME: AV: Android does not determine MPEG2-TS via parsebin - have to explicitly state which demux to use
        // FIXME: AV: tsdemux handling is a bit ugly - let's try to find elegant solution for that later
        if (isTcpMPEGTS || isUdpMPEGTS) {
            tsdemux = gst_element_factory_make("tsdemux", nullptr);
            if (!tsdemux) {
                qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('tsdemux') failed";
                break;
            }

            (void) gst_bin_add(GST_BIN(bin), tsdemux);

            if (!gst_element_link(source, tsdemux)) {
                qCCritical(GstVideoReceiverLog) << "gst_element_link() failed";
                break;
            }

            source = tsdemux;
            tsdemux = nullptr;
        }

        int probeRes = 0;
        (void) gst_element_foreach_src_pad(source, _padProbe, &probeRes);

        if (probeRes & 1) {
            if ((probeRes & 2) && (_buffer >= 0)) {
                buffer = gst_element_factory_make("rtpjitterbuffer", nullptr);
                if (!buffer) {
                    qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('rtpjitterbuffer') failed";
                    break;
                }

                (void) gst_bin_add(GST_BIN(bin), buffer);

                if (!gst_element_link_many(source, buffer, parser, nullptr)) {
                    qCCritical(GstVideoReceiverLog) << "gst_element_link() failed";
                    break;
                }
            } else {
                if (!gst_element_link(source, parser)) {
                    qCCritical(GstVideoReceiverLog) << "gst_element_link() failed";
                    break;
                }
            }
        } else {
            (void) g_signal_connect(source, "pad-added", G_CALLBACK(_linkPad), parser);
        }

        (void) g_signal_connect(parser, "pad-added", G_CALLBACK(_wrapWithGhostPad), nullptr);

        source = tsdemux = buffer = parser = nullptr;

        srcbin = bin;
        bin = nullptr;
    } while(0);

    gst_clear_object(&bin);
    gst_clear_object(&parser);
    gst_clear_object(&tsdemux);
    gst_clear_object(&buffer);
    gst_clear_object(&source);

    return srcbin;
}

GstElement *GstVideoReceiver::_makeDecoder(GstCaps *caps, GstElement *videoSink)
{
    Q_UNUSED(videoSink);

    // The QObject dynamic property belongs to the receiver's GUI thread. Its
    // value was frozen in start() and copied into this immutable generation's
    // pipeline context before GStreamer entered PLAYING, so decoder callbacks
    // never read QObject dynamic-property storage across threads.
    const ObjectPipelineContext *const pipelineContext = _pipeline
        ? objectPipelineContext(G_OBJECT(_pipeline))
        : nullptr;
    const QString explicitH265Factory = pipelineContext
        ? pipelineContext->explicitH265DecoderFactory
        : QString();
    const bool capsUnknown = !caps || gst_caps_is_any(caps)
        || gst_caps_is_empty(caps);
    const bool compatibleH265Caps = capsAreCompatibleH265(caps);
    const bool currentGenerationConfirmedH265 =
        _actualVideoCodec.load() == VIDEO_CODEC_H265;
    // A source-pad hint normally supplies the negotiated hvc1 caps. If a
    // late startDecoding() sees only ANY on the still-closed valve, the tee's
    // current-generation CAPS milestone is an equally scoped H.265 proof;
    // parsebin's autoplug query already constrains that stream to the
    // generation-frozen H.265 packetization route (hvc1 or byte-stream/AU).
    // The current-generation codec milestone is the stream identity. A late
    // valve caps query may legitimately return a union containing H.264 and
    // H.265 alternatives; requiring every structure to be H.265 would reject
    // the frozen H.265 route even though its hvc1 branch is compatible.
    const bool confirmedH265Route = currentGenerationConfirmedH265
        && (capsUnknown || compatibleH265Caps);

    if (confirmedH265Route && !explicitH265Factory.isEmpty()) {
        _actualVideoCodec.store(VIDEO_CODEC_H265);
        const QByteArray factoryName = explicitH265Factory.toUtf8();
        GstElement *const decoder =
            gst_element_factory_make(factoryName.constData(), nullptr);
        gchar *const capsText = caps ? gst_caps_to_string(caps) : nullptr;

        if (!decoder) {
            qCCritical(GstVideoReceiverLog)
                << "Explicit H.265 decoder factory could not be created"
                << "receiver" << this
                << "name" << name()
                << "uri" << _pipelineUri()
                << "factory" << explicitH265Factory
                << "caps" << (capsText ? capsText : "unknown");
        } else {
            g_object_set_qdata(G_OBJECT(decoder),
                               explicitDecoderQuark(),
                               GINT_TO_POINTER(1));
            qCInfo(GstVideoReceiverLog)
                << "Using receiver-specific explicit H.265 decoder factory"
                << "receiver" << this
                << "name" << name()
                << "uri" << _pipelineUri()
                << "factory" << explicitH265Factory
                << "caps" << (capsText ? capsText : "unknown");
        }

        g_free(capsText);
        return decoder;
    }

    if (!explicitH265Factory.isEmpty()) {
        gchar *const capsText = caps ? gst_caps_to_string(caps) : nullptr;
        qCCritical(GstVideoReceiverLog)
            << "Refusing receiver-specific explicit H.265 decoder factory "
               "because this generation is not confirmed as compatible H.265"
            << "receiver" << this
            << "name" << name()
            << "uri" << _pipelineUri()
            << "factory" << explicitH265Factory
            << "currentGenerationCodec" << _actualVideoCodec.load()
            << "h265CompatibleCaps" << compatibleH265Caps
            << "caps" << (capsText ? capsText : "unknown");
        g_free(capsText);
        return nullptr;
    }

    GstElement *decoder = gst_element_factory_make("decodebin3", nullptr);
    if (!decoder) {
        qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('decodebin3') failed";
    } else {
        (void) g_signal_connect(decoder,
                                "deep-element-added",
                                G_CALLBACK(_onDecoderElementAdded),
                                this);
    }

    return decoder;
}

GstElement *GstVideoReceiver::_makeFileSink(const QString &videoFile, FILE_FORMAT format)
{
    GstElement *fileSink = nullptr;
    GstElement *inputParser = nullptr;
    GstElement *mux = nullptr;
    GstElement *sink = nullptr;
    GstElement *bin = nullptr;
    bool releaseElements = true;

    do {
        if (!isValidFileFormat(format)) {
            qCCritical(GstVideoReceiverLog) << "Unsupported file format";
            break;
        }

        mux = gst_element_factory_make(_kFileMux[format], nullptr);
        if (!mux) {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('" << _kFileMux[format] << "') failed";
            break;
        }

        sink = gst_element_factory_make("filesink", nullptr);
        if (!sink) {
            qCCritical(GstVideoReceiverLog) << "gst_element_factory_make('filesink') failed";
            break;
        }

        g_object_set(sink,
                     "location", qPrintable(videoFile),
                     nullptr);

        bin = gst_bin_new("sinkbin");
        if (!bin) {
            qCCritical(GstVideoReceiverLog) << "gst_bin_new('sinkbin') failed";
            break;
        }

        const ObjectPipelineContext *const pipelineContext = _pipeline
            ? objectPipelineContext(G_OBJECT(_pipeline)) : nullptr;
        int recordingCodec = _actualVideoCodec.load();
        if (recordingCodec == VIDEO_CODEC_UNKNOWN && _recorderValve) {
            GstPad *const recorderInputPad =
                gst_element_get_static_pad(_recorderValve, "sink");
            GstCaps *const recorderInputCaps = recorderInputPad
                ? gst_pad_get_current_caps(recorderInputPad) : nullptr;
            recordingCodec = videoCodecFromCaps(recorderInputCaps);
            if (recorderInputCaps) {
                gst_caps_unref(recorderInputCaps);
            }
            if (recorderInputPad) {
                gst_object_unref(recorderInputPad);
            }
        }
        const bool nativeH265Route = pipelineContext
            && pipelineContext->h265ParserOutputFormat.compare(
                   QStringLiteral("byte-stream"),
                   Qt::CaseInsensitive) == 0;
        if (nativeH265Route && recordingCodec == VIDEO_CODEC_UNKNOWN) {
            // The native route may also carry H.264 (the MT11 supports both
            // codecs). Do not guess which parser to insert before negotiated
            // source CAPS identify the active codec.
            qCWarning(GstVideoReceiverLog)
                << "Deferring native-route recording until video codec CAPS are available"
                << _pipelineUri();
            break;
        }
        const bool nativeH265ByteStream =
            nativeH265Route && recordingCodec == VIDEO_CODEC_H265;
        if (nativeH265ByteStream) {
            // MT11 bypasses the fragile RTP H.265 -> hvc1 conversion before
            // the tee so Android MediaCodec receives native Annex-B/AU. File
            // muxers still require hvc1/hev1, therefore convert only inside
            // the recording branch and let the selected mux negotiate which
            // packetized format it accepts.
            inputParser = gst_element_factory_make(
                "h265parse", "recording_h265_parser");
            if (!inputParser) {
                qCCritical(GstVideoReceiverLog)
                    << "gst_element_factory_make('h265parse') failed for native H.265 recording"
                    << _pipelineUri();
                break;
            }
            g_object_set(inputParser,
                         "config-interval", -1,
                         nullptr);
        }

        GstPadTemplate *padTemplate = gst_element_class_get_pad_template(GST_ELEMENT_GET_CLASS(mux), "video_%u");
        if (!padTemplate) {
            qCCritical(GstVideoReceiverLog) << "gst_element_class_get_pad_template(mux) failed";
            break;
        }

        // FIXME: pad handling is potentially leaking (and other similar places too!)
        GstPad *pad = gst_element_request_pad(mux, padTemplate, nullptr, nullptr);
        if (!pad) {
            qCCritical(GstVideoReceiverLog) << "gst_element_request_pad(mux) failed";
            break;
        }

        if (inputParser) {
            gst_bin_add_many(GST_BIN(bin), inputParser, mux, sink, nullptr);
        } else {
            gst_bin_add_many(GST_BIN(bin), mux, sink, nullptr);
        }

        releaseElements = false;

        GstPad *ghostTargetPad = pad;
        GstPad *parserSrcPad = nullptr;
        GstPad *parserSinkPad = nullptr;
        if (inputParser) {
            parserSrcPad = gst_element_get_static_pad(inputParser, "src");
            parserSinkPad = gst_element_get_static_pad(inputParser, "sink");
            if (!parserSrcPad || !parserSinkPad
                || gst_pad_link(parserSrcPad, pad) != GST_PAD_LINK_OK) {
                qCCritical(GstVideoReceiverLog)
                    << "Unable to link native H.265 recording parser to mux"
                    << _pipelineUri();
                gst_clear_object(&parserSrcPad);
                gst_clear_object(&parserSinkPad);
                gst_clear_object(&pad);
                break;
            }
            ghostTargetPad = parserSinkPad;
        }

        GstPad *ghostpad = gst_ghost_pad_new("sink", ghostTargetPad);
        if (!ghostpad || !gst_element_add_pad(bin, ghostpad)) {
            qCCritical(GstVideoReceiverLog)
                << "Unable to expose recording sink pad" << _pipelineUri();
            gst_clear_object(&ghostpad);
            gst_clear_object(&parserSrcPad);
            gst_clear_object(&parserSinkPad);
            gst_clear_object(&pad);
            break;
        }
        gst_clear_object(&parserSrcPad);
        gst_clear_object(&parserSinkPad);
        gst_clear_object(&pad);

        if (!gst_element_link(mux, sink)) {
            qCCritical(GstVideoReceiverLog) << "gst_element_link() failed";
            break;
        }

        fileSink = bin;
        bin = nullptr;
    } while(0);

    if (releaseElements) {
        gst_clear_object(&sink);
        gst_clear_object(&mux);
        gst_clear_object(&inputParser);
    }

    gst_clear_object(&bin);
    return fileSink;
}

void GstVideoReceiver::_onNewSourcePad(GstPad *pad)
{
    // FIXME: check for caps - if this is not video stream (and preferably - one of these which we have to support) then simply skip it
    // Capture the negotiated codec before publishing streaming=true. A sink
    // can be attached from that notification (or can already be absent here),
    // and late startDecoding() must not see a transient UNKNOWN codec when it
    // selects a generation-frozen explicit H.265 route and installs its gate.
    GstCaps *sourceCaps = gst_pad_get_current_caps(pad);
    if (!sourceCaps) {
        sourceCaps = gst_pad_query_caps(pad, nullptr);
    }
    const int sourceCodec = videoCodecFromCaps(sourceCaps);
    if (sourceCodec != VIDEO_CODEC_UNKNOWN) {
        _actualVideoCodec.store(sourceCodec);
    }

    if (!gst_element_link(_source, _tee)) {
        qCCritical(GstVideoReceiverLog) << "Unable to link source";
        gst_clear_caps(&sourceCaps);
        return;
    }

    if (!_streaming) {
        _streaming = true;
        _dispatchSignal([this]() { emit streamingChanged(_streaming); });
    }

    (void) gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM, _eosProbe, this, nullptr);
    if (!_videoSink) {
        gst_clear_caps(&sourceCaps);
        return;
    }

    GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-with-new-source-pad");

    if (!_ensureVideoSinkInPipeline()) {
        qCCritical(GstVideoReceiverLog)
            << "Unable to prepare video sink before decoder negotiation"
            << _pipelineUri();
        gst_clear_caps(&sourceCaps);
        _shutdownDecodingBranch();
        return;
    }

    // The parsebin pad owns the most specific negotiated codec caps at this
    // point. Pass them through instead of depending on sticky CAPS having
    // already propagated across the newly-linked tee/valve branch.
    const ObjectPipelineContext *const pipelineContext = _pipeline
        ? objectPipelineContext(G_OBJECT(_pipeline)) : nullptr;

    if (sourceCaps && !gst_caps_is_any(sourceCaps)
        && !gst_caps_is_empty(sourceCaps)
        && gst_caps_get_size(sourceCaps) > 0) {
        const GstStructure *const structure =
            gst_caps_get_structure(sourceCaps, 0);
        const gchar *const streamFormat =
            gst_structure_get_string(structure, "stream-format");
        const gchar *const alignment =
            gst_structure_get_string(structure, "alignment");
        const gchar *const profile =
            gst_structure_get_string(structure, "profile");
        const gchar *const level =
            gst_structure_get_string(structure, "level");
        gint width = 0;
        gint height = 0;
        (void) gst_structure_get_int(structure, "width", &width);
        (void) gst_structure_get_int(structure, "height", &height);
        gsize codecDataBytes = 0;
        const GValue *const codecDataValue =
            gst_structure_get_value(structure, "codec_data");
        if (codecDataValue && GST_VALUE_HOLDS_BUFFER(codecDataValue)) {
            GstBuffer *const codecData = gst_value_get_buffer(codecDataValue);
            codecDataBytes = codecData ? gst_buffer_get_size(codecData) : 0;
        }
        qCInfo(GstVideoReceiverLog)
            << "Negotiated compressed video source caps"
            << "uri" << _pipelineUri()
            << "generation" << _activePipelineGeneration.load()
            << "codec" << sourceCodec
            << "streamFormat" << (streamFormat ? streamFormat : "unknown")
            << "alignment" << (alignment ? alignment : "unknown")
            << "profile" << (profile ? profile : "unknown")
            << "level" << (level ? level : "unknown")
            << "size" << QSize(width, height)
            << "codecDataBytes" << static_cast<qulonglong>(codecDataBytes)
            << "requestedH265Route"
            << (pipelineContext
                    && !pipelineContext->h265ParserOutputFormat.isEmpty()
                    ? pipelineContext->h265ParserOutputFormat
                    : QStringLiteral("hvc1"));
    }

    const bool decoderAdded = _addDecoder(_decoderValve, sourceCaps);
    gst_clear_caps(&sourceCaps);
    if (!decoderAdded) {
        qCCritical(GstVideoReceiverLog) << "_addDecoder() failed";
        _shutdownDecodingBranch();
        return;
    }

    const int gateCodec = sourceCodec != VIDEO_CODEC_UNKNOWN
        ? sourceCodec : _actualVideoCodec.load();
    if (!installH265ParameterSetGate(_decoder,
                                     pipelineContext,
                                     gateCodec)) {
        qCCritical(GstVideoReceiverLog)
            << "Unable to prepare H.265 byte-stream decoder input"
            << _pipelineUri();
        _shutdownDecodingBranch();
        return;
    }

    g_object_set(_decoderValve,
                 "drop", FALSE,
                 nullptr);

    qCDebug(GstVideoReceiverLog) << "Decoding started" << _pipelineUri();
}

bool GstVideoReceiver::_onNewDecoderPad(GstPad *pad,
                                        bool syncSinkWithParent)
{
    qCDebug(GstVideoReceiverLog) << "_onNewDecoderPad" << _pipelineUri();

    GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-with-new-decoder-pad");

    if (!_addVideoSink(pad, syncSinkWithParent)) {
        qCCritical(GstVideoReceiverLog) << "_addVideoSink() failed";
        return false;
    }

    return true;
}

bool GstVideoReceiver::_addDecoder(GstElement *src, GstCaps *capsHint)
{
    GstPad *srcpad = gst_element_get_static_pad(src, "src");
    if (!srcpad) {
        qCCritical(GstVideoReceiverLog) << "gst_element_get_static_pad() failed";
        return false;
    }

    // The dynamic parsebin pad can provide a generation-scoped negotiated
    // hint before sticky CAPS reach this valve. Late startDecoding() calls do
    // not have that pad, so retain the native current/query fallback.
    GstCaps *caps = capsHint ? gst_caps_ref(capsHint) : nullptr;
    if (!caps) {
        caps = gst_pad_get_current_caps(srcpad);
    }
    if (!caps) {
        caps = gst_pad_query_caps(srcpad, nullptr);
    }
    if (!caps) {
        qCCritical(GstVideoReceiverLog)
            << "Unable to obtain current or query caps for the decoder branch";
        gst_clear_object(&srcpad);
        return false;
    }

    gst_clear_object(&srcpad);

    _decoder = _makeDecoder(caps, _videoSink);
    if (!_decoder) {
        qCCritical(GstVideoReceiverLog) << "_makeDecoder() failed";
        gst_clear_caps(&caps);
        return false;
    }

    const quint64 generation = _activePipelineGeneration.load();
    const QString streamUri = _pipelineUri();
    const bool explicitDecoder = isExplicitDecoder(_decoder);
    _setDiagnosticDecoderRoot(_decoder, streamUri, generation);
    if (explicitDecoder) {
        _observeExplicitDecoder(_decoder, streamUri, generation);
    }

    // Keep one receiver-owned non-floating reference independently of the
    // pipeline. gst_bin_add() then takes its own parent reference on success,
    // while a rejected add still leaves this reference valid for cleanup.
    (void) gst_object_ref_sink(_decoder);

    gst_clear_caps(&caps);

    if (!gst_bin_add(GST_BIN(_pipeline), _decoder)) {
        qCCritical(GstVideoReceiverLog) << "Unable to add decoder to pipeline";
        return false;
    }

    const auto prepareDecoderOutput = [this, explicitDecoder]() -> bool {
        GstPad *srcPad = nullptr;
        GstIterator *it = gst_element_iterate_src_pads(_decoder);
        GValue vpad = G_VALUE_INIT;
        bool iterationComplete = false;
        while (!iterationComplete) {
            switch (gst_iterator_next(it, &vpad)) {
                case GST_ITERATOR_OK:
                    srcPad = GST_PAD(g_value_get_object(&vpad));
                    (void) gst_object_ref(srcPad);
                    (void) g_value_reset(&vpad);
                    iterationComplete = true;
                    break;
                case GST_ITERATOR_RESYNC:
                    gst_iterator_resync(it);
                    break;
                default:
                    iterationComplete = true;
                    break;
            }
        }
        g_value_unset(&vpad);
        gst_iterator_free(it);

        if (srcPad) {
            const bool linked = _onNewDecoderPad(
                srcPad, !explicitDecoder);
            gst_object_unref(srcPad);
            return linked;
        }

        const gulong handlerId = g_signal_connect(
            _decoder, "pad-added", G_CALLBACK(_onNewPad), this);
        if (handlerId == 0) {
            qCCritical(GstVideoReceiverLog)
                << "Unable to observe decoder output pad";
            return false;
        }
        return true;
    };

    if (explicitDecoder) {
        // Unlike decodebin3, a direct MediaCodec has static pads and can enter
        // set_format as soon as it changes state. Match the working adapter
        // topology: connect compressed input and the already-PAUSED GL sink
        // before allowing MediaCodec to inherit PLAYING from the pipeline.
        if (!gst_element_link(src, _decoder)) {
            qCCritical(GstVideoReceiverLog)
                << "Unable to link explicit H.265 decoder input";
            return false;
        }
        if (!prepareDecoderOutput()) {
            return false;
        }
        if (!gst_element_sync_state_with_parent(_decoder)) {
            qCCritical(GstVideoReceiverLog)
                << "Explicit H.265 decoder failed to enter the pipeline state";
            return false;
        }
        if (!gst_element_sync_state_with_parent(_videoSink)) {
            qCCritical(GstVideoReceiverLog)
                << "Video sink failed to enter the pipeline state after explicit H.265 decoder setup";
            return false;
        }
    } else {
        // Preserve the established A8 Mini decodebin/adapter startup route.
        if (!gst_element_sync_state_with_parent(_decoder)) {
            qCCritical(GstVideoReceiverLog)
                << "Decoder failed to enter the pipeline state";
            return false;
        }
        if (!gst_element_link(src, _decoder)) {
            qCCritical(GstVideoReceiverLog) << "Unable to link decoder";
            return false;
        }
        if (!prepareDecoderOutput()) {
            return false;
        }
    }

    GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-with-decoder");
    return true;
}

bool GstVideoReceiver::_ensureVideoSinkInPipeline()
{
    if (!_videoSink || !_pipeline || !_widget) {
        return false;
    }

    if (_videoSinkProbeId == 0) {
        GstPad *const diagnosticSinkPad =
            gst_element_get_static_pad(_videoSink, "sink");
        if (!diagnosticSinkPad) {
            return false;
        }

        auto *const probeContext = new ReceiverPipelineProbeContext;
        probeContext->receiver = this;
        probeContext->uri = _pipelineUri();
        probeContext->generation = _activePipelineGeneration.load();
        _videoSinkProbeId = gst_pad_add_probe(
            diagnosticSinkPad,
            GST_PAD_PROBE_TYPE_BUFFER,
            _videoSinkProbe,
            probeContext,
            destroyReceiverPipelineProbeContext);
        if (_videoSinkProbeId == 0) {
            delete probeContext;
            gst_object_unref(diagnosticSinkPad);
            return false;
        }
        gst_object_unref(diagnosticSinkPad);
    }

    GstObject *parent = gst_element_get_parent(_videoSink);
    if (parent) {
        const bool alreadyInThisPipeline = parent == GST_OBJECT(_pipeline);
        gst_object_unref(parent);
        return alreadyInThisPipeline;
    }

    // Reinforce the render target before the sink changes state. This is
    // intentionally done on every fresh pipeline because the QML item can be
    // replaced after a Fly View/window lifecycle transition.
    g_object_set(_videoSink,
                 "widget", _widget,
                 "sync", (_buffer >= 0),
                 nullptr);

    // Preserve the receiver-owned reference while the pipeline takes its own.
    (void) gst_object_ref(_videoSink);
    if (!gst_bin_add(GST_BIN(_pipeline), _videoSink)) {
        gst_object_unref(_videoSink);
        return false;
    }

    // PAUSED (not just READY) initializes qml6glsink's Qt GL context and starts
    // downstream caps negotiation before decodebin3 selects/configures
    // MediaCodec. This follows the current upstream QGC receiver ordering.
    const GstStateChangeReturn stateChange =
        gst_element_set_state(_videoSink, GST_STATE_PAUSED);
    if (stateChange == GST_STATE_CHANGE_FAILURE) {
        (void) gst_element_set_state(_videoSink, GST_STATE_NULL);
        (void) gst_bin_remove(GST_BIN(_pipeline), _videoSink);
        return false;
    }

    return true;
}

bool GstVideoReceiver::_addVideoSink(GstPad *pad, bool syncWithParent)
{
    GstCaps *caps = gst_pad_query_caps(pad, nullptr);

    if (!_ensureVideoSinkInPipeline()) {
        qCCritical(GstVideoReceiverLog) << "Unable to prepare video sink";
        gst_clear_caps(&caps);
        return false;
    }

    GstPad *sinkPad = gst_element_get_static_pad(_videoSink, "sink");
    const GstPadLinkReturn linkResult = sinkPad
        ? gst_pad_link(pad, sinkPad)
        : GST_PAD_LINK_WRONG_HIERARCHY;
    gst_clear_object(&sinkPad);
    if (linkResult != GST_PAD_LINK_OK) {
        qCCritical(GstVideoReceiverLog)
            << "Unable to link decoder pad to video sink"
            << "result" << static_cast<int>(linkResult)
            << _pipelineUri();
        // The sink was inserted before decoder negotiation. Detach it on a
        // link failure so a later receiver restart begins from a clean state.
        (void) gst_element_set_state(_videoSink, GST_STATE_NULL);
        GstObject *parent = gst_element_get_parent(_videoSink);
        if (parent) {
            (void) gst_bin_remove(GST_BIN(_pipeline), _videoSink);
            gst_clear_object(&parent);
        }
        gst_clear_caps(&caps);
        return false;
    }

    if (syncWithParent
        && !gst_element_sync_state_with_parent(_videoSink)) {
        qCCritical(GstVideoReceiverLog)
            << "Video sink failed to enter the pipeline state"
            << _pipelineUri();
        gst_clear_caps(&caps);
        return false;
    }

    GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-with-videosink");

    if (_decoderValve) {
        // Extracting video size from source is more guaranteed
        GstPad *valveSrcPad = gst_element_get_static_pad(_decoderValve, "src");
        GstCaps *valveSrcPadCaps = valveSrcPad
            ? gst_pad_get_current_caps(valveSrcPad) : nullptr;
        if (!valveSrcPadCaps && valveSrcPad) {
            valveSrcPadCaps = gst_pad_query_caps(valveSrcPad, nullptr);
        }
        const GstStructure *structure = valveSrcPadCaps
                && !gst_caps_is_any(valveSrcPadCaps)
                && !gst_caps_is_empty(valveSrcPadCaps)
            ? gst_caps_get_structure(valveSrcPadCaps, 0) : nullptr;
        if (structure) {
            gint width = 0;
            gint height = 0;
            if (gst_structure_get_int(structure, "width", &width)
                && gst_structure_get_int(structure, "height", &height)) {
                _dispatchSignal([this, width, height]() {
                    emit videoSizeChanged(QSize(width, height));
                });
            }
        }
        gst_clear_caps(&valveSrcPadCaps);
        gst_clear_object(&valveSrcPad);
    } else {
        _dispatchSignal([this]() { emit videoSizeChanged(QSize()); });
    }

    gst_clear_caps(&caps);
    return true;
}

void GstVideoReceiver::_noteTeeFrame(const QString &streamUri,
                                     quint64 generation,
                                     int codec)
{
    if (generation == 0
        || generation != _activePipelineGeneration.load()) {
        return;
    }

    if (!_sourceFrameReceived.exchange(true)) {
        _lastReportedRtspResourceError.store(-1);
        qCInfo(GstVideoReceiverLog)
            << "First source media frame reached the receiver"
            << "uri" << streamUri
            << "generation" << generation
            << "codec" << codec;
        _dispatchSignal([this, streamUri, generation, codec]() {
            emit sourceFrameReceived(streamUri, generation, codec);
        });
    }
    _lastSourceFrameTime = QDateTime::currentSecsSinceEpoch();
}

void GstVideoReceiver::_noteVideoSinkFrame(const QString &streamUri,
                                           quint64 generation)
{
    if (generation == 0
        || generation != _activePipelineGeneration.load()) {
        return;
    }

    const bool firstSinkFrame = !_sinkFrameReceived.exchange(true);
    _lastVideoFrameTime = QDateTime::currentSecsSinceEpoch();
    if (firstSinkFrame) {
        _dispatchSignal([this, streamUri, generation]() {
            emit sinkFrameReceived(streamUri, generation);
        });
    }
    if (!_decoding) {
        _decoding = true;
        qCInfo(GstVideoReceiverLog)
            << "First decoded video frame reached the sink"
            << "uri" << streamUri
            << "generation" << generation;
        _dispatchSignal([this]() { emit decodingChanged(_decoding); });
    }
}

void GstVideoReceiver::_noteEndOfStream()
{
    _endOfStream = true;
}

bool GstVideoReceiver::_advanceRtspOptionsCompatibility(const char *reason)
{
    const QString activeUri = _pipelineUri();
    const int currentMode = _activeRtspOptionsCompatibility.load();
    if (_sourceFrameReceived.load()
        || currentMode >= 2
        || !QUrl(activeUri).scheme().startsWith(
            QStringLiteral("rtsp"), Qt::CaseInsensitive)) {
        return false;
    }

    const int nextMode = currentMode + 1;
    int expectedMode = currentMode;
    if (!_rtspOptionsCompatibility.compare_exchange_strong(expectedMode,
                                                            nextMode)) {
        // More than one bus error can be forwarded for the same pipeline.
        // A single attempt is allowed to advance only one compatibility
        // level, so basic-header mode always gets a real connection attempt.
        return false;
    }
    if (nextMode == 1) {
        qCWarning(GstVideoReceiverLog)
            << "RTSP server closed the initial OPTIONS request; the next "
               "restart will use basic RTSP headers"
            << activeUri << "reason" << reason;
    } else {
        qCWarning(GstVideoReceiverLog)
            << "RTSP server also rejected basic OPTIONS; the next restart "
               "will skip OPTIONS and continue with DESCRIBE"
            << activeUri << "reason" << reason;
    }
    return true;
}

bool GstVideoReceiver::_unlinkBranch(GstElement *from)
{
    GstPad *src = gst_element_get_static_pad(from, "src");
    if (!src) {
        qCCritical(GstVideoReceiverLog) << "gst_element_get_static_pad() failed";
        return false;
    }

    GstPad *sink = gst_pad_get_peer(src);
    if (!sink) {
        gst_clear_object(&src);
        qCCritical(GstVideoReceiverLog) << "gst_pad_get_peer() failed";
        return false;
    }

    if (!gst_pad_unlink(src, sink)) {
        gst_clear_object(&src);
        gst_clear_object(&sink);
        qCCritical(GstVideoReceiverLog) << "gst_pad_unlink() failed";
        return false;
    }

    gst_clear_object(&src);

    // Send EOS at the beginning of the branch
    const gboolean ret = gst_pad_send_event(sink, gst_event_new_eos());

    gst_clear_object(&sink);

    if (!ret) {
        qCCritical(GstVideoReceiverLog) << "Branch EOS was NOT sent";
        return false;
    }

    qCDebug(GstVideoReceiverLog) << "Branch EOS was sent";

    return true;
}

void GstVideoReceiver::_shutdownDecodingBranch()
{
    if (_decoder) {
        GstObject *parent = gst_element_get_parent(_decoder);
        if (parent) {
            (void) gst_bin_remove(GST_BIN(_pipeline), _decoder);
            (void) gst_element_set_state(_decoder, GST_STATE_NULL);
            gst_clear_object(&parent);
        }

        gst_clear_object(&_decoder);
    }
    _clearDiagnosticDecoder();

    if (_videoSinkProbeId != 0) {
        GstPad *sinkpad = gst_element_get_static_pad(_videoSink, "sink");
        if (sinkpad) {
            gst_pad_remove_probe(sinkpad, _videoSinkProbeId);
            gst_clear_object(&sinkpad);
        }
        _videoSinkProbeId = 0;
    }

    _lastVideoFrameTime = 0;

    GstObject *parent = gst_element_get_parent(_videoSink);
    if (parent) {
        (void) gst_bin_remove(GST_BIN(_pipeline), _videoSink);
        (void) gst_element_set_state(_videoSink, GST_STATE_NULL);
        gst_clear_object(&parent);
    }

    gst_clear_object(&_videoSink);

    _removingDecoder = false;

    if (_decoding) {
        _decoding = false;
        qCDebug(GstVideoReceiverLog) << "Decoding stopped";
        _dispatchSignal([this]() { emit decodingChanged(_decoding); });
    }

    GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-decoding-stopped");
}

void GstVideoReceiver::_shutdownRecordingBranch()
{
    gst_bin_remove(GST_BIN(_pipeline), _fileSink);
    gst_element_set_state(_fileSink, GST_STATE_NULL);
    gst_clear_object(&_fileSink);

    _removingRecorder = false;

    if (_recording) {
        _recording = false;
        qCDebug(GstVideoReceiverLog) << "Recording stopped";
        _dispatchSignal([this]() { emit recordingChanged(_recording); });
    }

    GST_DEBUG_BIN_TO_DOT_FILE(GST_BIN(_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "pipeline-recording-stopped");
}

bool GstVideoReceiver::_needDispatch()
{
    return _worker->needDispatch();
}

QString GstVideoReceiver::_pipelineUri() const
{
    QMutexLocker lock(&_activePipelineUriMutex);
    return _activePipelineUri;
}

void GstVideoReceiver::_setPipelineUri(const QString &uri)
{
    QMutexLocker lock(&_activePipelineUriMutex);
    _activePipelineUri = uri;
}

void GstVideoReceiver::_resetPipelineDiagnostics()
{
    _actualVideoCodec.store(VIDEO_CODEC_UNKNOWN);
    _sourceFrameReceived.store(false);
    _clearDiagnosticDecoder();
}

void GstVideoReceiver::_setDiagnosticDecoderRoot(GstElement *decoder,
                                                 const QString &uri,
                                                 quint64 generation)
{
    GstElement *const newRoot = decoder
        ? GST_ELEMENT(gst_object_ref(decoder)) : nullptr;
    if (decoder) {
        setObjectPipelineContext(G_OBJECT(decoder), uri, generation);
    }

    GstElement *oldRoot = nullptr;
    {
        QMutexLocker lock(&_decoderDiagnosticsMutex);
        oldRoot = _diagnosticDecoderRoot;
        _diagnosticDecoderRoot = newRoot;
        _diagnosticDecoderPlugin.clear();
        _diagnosticDecoderFactory.clear();
    }

    gst_clear_object(&oldRoot);
    _decoderFrameReceived.store(false);
    _sinkFrameReceived.store(false);
}

void GstVideoReceiver::_observeExplicitDecoder(GstElement *decoder,
                                               const QString &uri,
                                               quint64 generation)
{
    if (!decoder || !isExplicitDecoder(decoder) || generation == 0
        || generation != _activePipelineGeneration.load()) {
        return;
    }

    GstElementFactory *const elementFactory =
        gst_element_get_factory(decoder);
    const gchar *const klass = elementFactory
        ? gst_element_factory_get_metadata(elementFactory,
                                           GST_ELEMENT_METADATA_KLASS)
        : nullptr;
    // The explicitly-selected root is the decoder contract even if a vendor
    // factory publishes incomplete klass metadata.
    if (!elementFactory) {
        return;
    }

    QString pluginName;
    QString factoryName;
    elementFactoryIdentity(elementFactory, pluginName, factoryName);
    {
        QMutexLocker lock(&_decoderDiagnosticsMutex);
        if (!_diagnosticDecoderRoot
            || GST_OBJECT(_diagnosticDecoderRoot)
                != GST_OBJECT(decoder)) {
            return;
        }
        _diagnosticDecoderPlugin = pluginName;
        _diagnosticDecoderFactory = factoryName;
    }

    const int codec = _actualVideoCodec.load();
    _dispatchSignal(
        [this, uri, generation, codec, pluginName, factoryName]() {
            emit videoDecoderSelected(uri,
                                      generation,
                                      codec,
                                      pluginName,
                                      factoryName);
        });

    // Selection only proves which factory was instantiated. The src-pad
    // probe below independently proves that decoded frames leave it.
    qCInfo(GstVideoReceiverLog)
        << "Decoder element instantiated"
        << "receiver" << this
        << "name" << name()
        << "uri" << uri
        << "generation" << generation
        << "codec" << codec
        << "selection" << "receiver-specific explicit factory"
        << "plugin" << pluginName
        << "factory" << factoryName
        << "class" << QString::fromUtf8(klass ? klass : "unknown")
        << "instance" << decoder;

    GstPad *const srcPad = gst_element_get_static_pad(decoder, "src");
    if (srcPad) {
        _installDecoderOutputProbe(srcPad,
                                   uri,
                                   generation,
                                   pluginName,
                                   factoryName);
        gst_object_unref(srcPad);
    }
}

void GstVideoReceiver::_installDecoderOutputProbe(GstPad *srcPad,
                                                  const QString &uri,
                                                  quint64 generation,
                                                  const QString &plugin,
                                                  const QString &factory)
{
    if (!srcPad || generation == 0
        || generation != _activePipelineGeneration.load()) {
        return;
    }

    auto *const probeContext = new DecoderOutputProbeContext;
    probeContext->receiver = this;
    probeContext->uri = uri;
    probeContext->generation = generation;
    probeContext->plugin = plugin;
    probeContext->factory = factory;
    const gulong probeId = gst_pad_add_probe(
        srcPad,
        GST_PAD_PROBE_TYPE_BUFFER,
        _onDecoderOutput,
        probeContext,
        destroyDecoderOutputProbeContext);
    if (probeId == 0) {
        delete probeContext;
        qCWarning(GstVideoReceiverLog)
            << "Unable to install decoder output diagnostics probe"
            << "receiver" << this
            << "name" << name()
            << "uri" << uri
            << "generation" << generation
            << "plugin" << plugin
            << "factory" << factory;
    }
}

void GstVideoReceiver::_clearDiagnosticDecoder()
{
    GstElement *oldRoot = nullptr;
    {
        QMutexLocker lock(&_decoderDiagnosticsMutex);
        oldRoot = _diagnosticDecoderRoot;
        _diagnosticDecoderRoot = nullptr;
        _diagnosticDecoderPlugin.clear();
        _diagnosticDecoderFactory.clear();
    }

    gst_clear_object(&oldRoot);
    _decoderFrameReceived.store(false);
    _sinkFrameReceived.store(false);
}

GstElement *GstVideoReceiver::_snapshotDiagnosticDecoder(
    quint64 generation,
    QString &plugin,
    QString &factory) const
{
    QMutexLocker lock(&_decoderDiagnosticsMutex);
    const ObjectPipelineContext *const context = _diagnosticDecoderRoot
        ? objectPipelineContext(G_OBJECT(_diagnosticDecoderRoot)) : nullptr;
    if (!context || context->generation != generation) {
        return nullptr;
    }

    plugin = _diagnosticDecoderPlugin;
    factory = _diagnosticDecoderFactory;
    return GST_ELEMENT(gst_object_ref(_diagnosticDecoderRoot));
}

void GstVideoReceiver::_dispatchSignal(Task emitter)
{
    emitter();
}

gboolean GstVideoReceiver::_onBusMessage(GstBus *bus, GstMessage *msg, gpointer data)
{
    if (!msg || !data) {
        qCCritical(GstVideoReceiverLog) << "Invalid parameters in _onBusMessage: msg=" << msg << "data=" << data;
        return TRUE;
    }

    GstVideoReceiver *pThis = static_cast<GstVideoReceiver*>(data);
    const ObjectPipelineContext *const busContext = bus
        ? objectPipelineContext(G_OBJECT(bus)) : nullptr;
    const quint64 messageGeneration = busContext
        ? busContext->generation : pThis->_activePipelineGeneration.load();
    const QString messageUri = busContext
        ? busContext->uri : pThis->_pipelineUri();

    switch (GST_MESSAGE_TYPE(msg)) {
    case GST_MESSAGE_ERROR: {
        gchar *debug = nullptr;
        GError *error = nullptr;
        gst_message_parse_error(msg, &error, &debug);

        GstObject *const messageSource = GST_MESSAGE_SRC(msg);
        const gchar *sourceName = messageSource
            ? GST_OBJECT_NAME(messageSource) : nullptr;
        GstElementFactory *const sourceFactory =
            messageSource && GST_IS_ELEMENT(messageSource)
                ? gst_element_get_factory(GST_ELEMENT(messageSource))
                : nullptr;
        const gchar *const sourceFactoryName = sourceFactory
            ? gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(sourceFactory))
            : nullptr;
        const gchar *domainName = error
            ? g_quark_to_string(error->domain) : nullptr;
        const int errorCode = error ? error->code : -1;
        const QString pipelineUri = messageUri;
        bool currentGeneration = messageGeneration != 0
            && messageGeneration
                == pThis->_activePipelineGeneration.load();
        // rtspsrc resource failures are handled by the receiver owners' bounded
        // restart paths. Keep them visible without reporting an
        // application-critical fault.
        const bool rtspSourceError = error
            && error->domain == GST_RESOURCE_ERROR
            && sourceFactoryName
            && g_strcmp0(sourceFactoryName, "rtspsrc") == 0
            && QUrl(pipelineUri).scheme().startsWith(
                QStringLiteral("rtsp"), Qt::CaseInsensitive);
        const GstRTSPMethod lastRtspMethod = static_cast<GstRTSPMethod>(
            pThis->_lastRtspMethod.load());
        const gchar *const lastRtspMethodText =
            gst_rtsp_method_as_text(lastRtspMethod);
        const bool optionsEndOfFile = error
            && error->domain == GST_RESOURCE_ERROR
            && error->code == GST_RESOURCE_ERROR_READ
            && lastRtspMethod == GST_RTSP_OPTIONS
            && currentGeneration
            && !pThis->_sourceFrameReceived.load()
            && debug
            && g_strrstr(debug, "Received end-of-file");
        QString errorPlugin;
        QString errorFactory;
        elementFactoryIdentity(sourceFactory, errorPlugin, errorFactory);
        bool sourceMediaReceived = currentGeneration
            && pThis->_sourceFrameReceived.load();
        bool decoderFrameReceived = currentGeneration
            && pThis->_decoderFrameReceived.load();
        bool sinkFrameReceived = currentGeneration
            && pThis->_sinkFrameReceived.load();
        int videoCodec = currentGeneration
            ? pThis->_actualVideoCodec.load() : VIDEO_CODEC_UNKNOWN;

        QString decoderPlugin;
        QString decoderFactory;
        GstElement *const decoderRoot = currentGeneration
            ? pThis->_snapshotDiagnosticDecoder(messageGeneration,
                                                decoderPlugin,
                                                decoderFactory)
            : nullptr;
        const bool decoderDescendantError = decoderRoot && messageSource
            && (messageSource == GST_OBJECT(decoderRoot)
                || gst_object_has_as_ancestor(
                    messageSource, GST_OBJECT(decoderRoot)));
        // A decoder can reject CAPS/CSD while the upstream parser is pushing
        // its first CAPS event. GStreamer then commonly posts
        // "reason not-negotiated" from h265parse/parsebin inside sourcebin,
        // not from the decoder element which caused negotiation to fail. Keep
        // this classification generation- and codec-scoped so ordinary RTSP,
        // RTP and unrelated source errors never advance a decoder route.
        const bool sourceBranchError = pThis->_source && messageSource
            && (messageSource == GST_OBJECT(pThis->_source)
                || gst_object_has_as_ancestor(
                    messageSource, GST_OBJECT(pThis->_source)));
        bool upstreamH265NegotiationError = decoderRoot
            && sourceBranchError && !rtspSourceError
            && error && error->domain == GST_STREAM_ERROR
            && videoCodec == VIDEO_CODEC_H265
            && !decoderFrameReceived && !sinkFrameReceived
            && debug && g_strrstr(debug, "not-negotiated");
        bool decoderBranchError = decoderDescendantError
            || upstreamH265NegotiationError;
        if (decoderRoot) {
            gst_object_unref(decoderRoot);
        }

        // stop()/start() run on the worker while this synchronous bus
        // callback can run on a streaming thread. Revalidate after the
        // distributed snapshot so facts from a newer pipeline can never be
        // labelled with this bus's immutable older generation.
        if (currentGeneration
            && messageGeneration
                != pThis->_activePipelineGeneration.load()) {
            currentGeneration = false;
            sourceMediaReceived = false;
            decoderFrameReceived = false;
            sinkFrameReceived = false;
            videoCodec = VIDEO_CODEC_UNKNOWN;
            decoderPlugin.clear();
            decoderFactory.clear();
            decoderBranchError = false;
            upstreamH265NegotiationError = false;
        }

        const int retryableErrorSignature = rtspSourceError
            ? ((errorCode & 0xffff) << 16)
                | (static_cast<int>(lastRtspMethod) & 0xffff)
            : -1;
        const bool repeatedRetryableError = currentGeneration
            && rtspSourceError
            && pThis->_lastReportedRtspResourceError.exchange(
                   retryableErrorSignature) == retryableErrorSignature;
        if (!repeatedRetryableError
            || GstVideoReceiverLog().isDebugEnabled()) {
            QMessageLogger messageLogger(__FILE__, __LINE__, Q_FUNC_INFO);
            QDebug errorLog = rtspSourceError
                ? (repeatedRetryableError
                       ? messageLogger.debug(GstVideoReceiverLog)
                       : messageLogger.warning(GstVideoReceiverLog))
                : messageLogger.critical(GstVideoReceiverLog);
            errorLog
                << "GStreamer error"
                << "uri" << pipelineUri
                << "generation" << messageGeneration
                << "source"
                << QString::fromUtf8(sourceName ? sourceName : "<unknown>")
                << "errorPlugin" << errorPlugin
                << "errorFactory" << errorFactory
                << "decoderBranchError" << decoderBranchError
                << "upstreamH265NegotiationError"
                << upstreamH265NegotiationError
                << "videoCodec" << videoCodec
                << "decoderPlugin" << decoderPlugin
                << "decoderFactory" << decoderFactory
                << "domain"
                << QString::fromUtf8(domainName ? domainName : "<unknown>")
                << "code" << errorCode
                << "lastRtspMethod"
                << QString::fromLatin1(lastRtspMethodText
                                           ? lastRtspMethodText
                                           : "<none>")
                << "message"
                << QString::fromUtf8(error && error->message
                                         ? error->message : "<none>")
                << "debug"
                << QString::fromUtf8(debug ? debug : "<none>");
        }

        g_clear_pointer(&debug, g_free);
        g_clear_error(&error);

        pThis->_worker->dispatch(
            [pThis,
             optionsEndOfFile,
             pipelineUri,
             messageGeneration,
             errorPlugin,
             errorFactory,
             rtspSourceError,
             decoderBranchError,
             videoCodec,
             decoderPlugin,
             decoderFactory,
              sourceMediaReceived,
              decoderFrameReceived,
              sinkFrameReceived]() {
                if (messageGeneration == 0
                    || messageGeneration
                        != pThis->_activePipelineGeneration.load()) {
                    qCDebug(GstVideoReceiverLog)
                        << "Ignoring stale pipeline error"
                        << pipelineUri << messageGeneration;
                    return;
                }
                pThis->_dispatchSignal(
                    [pThis,
                     pipelineUri,
                     messageGeneration,
                     errorPlugin,
                     errorFactory,
                     rtspSourceError,
                     decoderBranchError,
                     videoCodec,
                     decoderPlugin,
                     decoderFactory,
                     sourceMediaReceived,
                     decoderFrameReceived,
                     sinkFrameReceived]() {
                        emit pThis->onVideoPipelineError(
                            pipelineUri,
                            messageGeneration,
                            errorPlugin,
                            errorFactory,
                            rtspSourceError,
                            decoderBranchError,
                            videoCodec,
                            decoderPlugin,
                            decoderFactory,
                            sourceMediaReceived,
                            decoderFrameReceived,
                            sinkFrameReceived);
                    });
                qCDebug(GstVideoReceiverLog) << "Stopping because of error";
                if (optionsEndOfFile) {
                    (void) pThis->_advanceRtspOptionsCompatibility(
                        "server EOF while receiving OPTIONS response");
                }
                pThis->stop();
            });
        break;
    }
    case GST_MESSAGE_EOS:
        pThis->_worker->dispatch([pThis, messageGeneration]() {
            if (messageGeneration == 0
                || messageGeneration
                    != pThis->_activePipelineGeneration.load()) {
                return;
            }
            qCDebug(GstVideoReceiverLog) << "Received EOS";
            pThis->_handleEOS();
        });
        break;
    case GST_MESSAGE_ELEMENT: {
        const GstStructure *structure = gst_message_get_structure(msg);
        if (!gst_structure_has_name(structure, "GstBinForwarded")) {
            break;
        }

        GstMessage *forward_msg = nullptr;
        gst_structure_get(structure, "message", GST_TYPE_MESSAGE, &forward_msg, NULL);
        if (!forward_msg) {
            break;
        }

        if (GST_MESSAGE_TYPE(forward_msg) == GST_MESSAGE_EOS) {
            pThis->_worker->dispatch([pThis, messageGeneration]() {
                if (messageGeneration == 0
                    || messageGeneration
                        != pThis->_activePipelineGeneration.load()) {
                    return;
                }
                qCDebug(GstVideoReceiverLog) << "Received branch EOS";
                pThis->_handleEOS();
            });
        }

        gst_clear_message(&forward_msg);
        break;
    }
    default:
        break;
    }

    return TRUE;
}

gboolean GstVideoReceiver::_onRtspBeforeSend(GstElement * /* source */,
                                             GstRTSPMessage *message,
                                             gpointer data)
{
    auto *const receiver = static_cast<GstVideoReceiver *>(data);
    if (!receiver || !message) {
        return TRUE;
    }

    GstRTSPMethod method = GST_RTSP_INVALID;
    if (gst_rtsp_message_parse_request(message,
                                       &method,
                                       nullptr,
                                       nullptr) != GST_RTSP_OK) {
        qCWarning(GstVideoReceiverLog)
            << "Unable to parse outgoing RTSP request"
            << "receiver" << receiver
            << "name" << receiver->name()
            << "uri" << receiver->_pipelineUri();
        return TRUE;
    }

    const bool suppressPause = method == GST_RTSP_PAUSE
        && receiver->_rtspTeardownPending.load();
    const bool suppressOptions = method == GST_RTSP_OPTIONS
        && receiver->_activeRtspOptionsCompatibility.load() >= 2;

    if (suppressPause) {
        return FALSE;
    }

    if (suppressOptions) {
        // gst_rtspsrc treats a before-send FALSE result as a successful no-op.
        // Its OPTIONS parser then falls back to the mandatory
        // DESCRIBE/SETUP/PLAY method set and proceeds with DESCRIBE. This is a
        // compatibility path for servers which close the socket instead of
        // returning a valid response to OPTIONS.
        return FALSE;
    }

    receiver->_lastRtspMethod.store(static_cast<int>(method));
    return TRUE;
}

void GstVideoReceiver::_onDecoderElementAdded(GstBin *bin,
                                              GstBin * /* subBin */,
                                              GstElement *element,
                                              gpointer data)
{
    auto *const receiver = static_cast<GstVideoReceiver *>(data);
    const ObjectPipelineContext *const pipelineContext = bin
        ? objectPipelineContext(G_OBJECT(bin)) : nullptr;
    GstElementFactory *const factory = element
        ? gst_element_get_factory(element)
        : nullptr;
    const gchar *const klass = factory
        ? gst_element_factory_get_metadata(factory, GST_ELEMENT_METADATA_KLASS)
        : nullptr;
    if (!receiver || !pipelineContext
        || pipelineContext->generation == 0
        || pipelineContext->generation
            != receiver->_activePipelineGeneration.load()
        || !factory || !klass
        || !g_strrstr(klass, "Decoder") || !g_strrstr(klass, "Video")) {
        return;
    }

    QString pluginName;
    QString factoryName;
    elementFactoryIdentity(factory, pluginName, factoryName);
    {
        QMutexLocker lock(&receiver->_decoderDiagnosticsMutex);
        if (!receiver->_diagnosticDecoderRoot
            || GST_OBJECT(receiver->_diagnosticDecoderRoot)
                != GST_OBJECT(bin)) {
            return;
        }
        receiver->_diagnosticDecoderPlugin = pluginName;
        receiver->_diagnosticDecoderFactory = factoryName;
    }

    const QString streamUri = pipelineContext->uri;
    const quint64 generation = pipelineContext->generation;
    const int codec = receiver->_actualVideoCodec.load();
    receiver->_dispatchSignal(
        [receiver,
         streamUri,
         generation,
         codec,
         pluginName,
         factoryName]() {
            emit receiver->videoDecoderSelected(
                streamUri,
                generation,
                codec,
                pluginName,
                factoryName);
        });

    // This proves which decoder element decodebin instantiated for each
    // receiver. A decoded-frame log is still required to prove that the
    // element actually produced video.
    qCInfo(GstVideoReceiverLog)
        << "Decoder element instantiated"
        << "receiver" << receiver
        << "name" << receiver->name()
        << "uri" << streamUri
        << "generation" << generation
        << "codec" << codec
        << "plugin" << pluginName
        << "factory" << factoryName
        << "class" << QString::fromUtf8(klass)
        << "instance" << element;

    GstPad *const srcPad = gst_element_get_static_pad(element, "src");
    if (srcPad) {
        auto *const probeContext = new DecoderOutputProbeContext;
        probeContext->receiver = receiver;
        probeContext->uri = streamUri;
        probeContext->generation = generation;
        probeContext->plugin = pluginName;
        probeContext->factory = factoryName;
        const gulong probeId = gst_pad_add_probe(
            srcPad,
            GST_PAD_PROBE_TYPE_BUFFER,
            _onDecoderOutput,
            probeContext,
            destroyDecoderOutputProbeContext);
        if (probeId == 0) {
            delete probeContext;
            qCWarning(GstVideoReceiverLog)
                << "Unable to install decoder output diagnostics probe"
                << pluginName << factoryName;
        }
        gst_object_unref(srcPad);
    }
}

GstPadProbeReturn GstVideoReceiver::_onDecoderOutput(GstPad *pad,
                                                     GstPadProbeInfo *info,
                                                     gpointer data)
{
    auto *const context = static_cast<DecoderOutputProbeContext *>(data);
    GstVideoReceiver *const receiver = context ? context->receiver : nullptr;
    GstBuffer *const buffer = info
        ? gst_pad_probe_info_get_buffer(info) : nullptr;
    if (!receiver || !context || !buffer) {
        return GST_PAD_PROBE_OK;
    }

    if (context->generation == 0
        || context->generation
            != receiver->_activePipelineGeneration.load()) {
        return GST_PAD_PROBE_REMOVE;
    }

    if (receiver->_decoderFrameReceived.exchange(true)) {
        return GST_PAD_PROBE_REMOVE;
    }

    GstElement *const element = pad ? gst_pad_get_parent_element(pad) : nullptr;
    GstCaps *const caps = gst_pad_get_current_caps(pad);
    gchar *const capsText = caps ? gst_caps_to_string(caps) : nullptr;
    qCInfo(GstVideoReceiverLog)
        << "Decoder produced its first output frame"
        << "receiver" << receiver
        << "name" << receiver->name()
        << "uri" << context->uri
        << "generation" << context->generation
        << "plugin" << context->plugin
        << "factory" << context->factory
        << "instance" << element
        << "bytes" << gst_buffer_get_size(buffer)
        << "caps" << QString::fromUtf8(capsText ? capsText : "unknown");

    receiver->_dispatchSignal(
        [receiver,
         streamUri = context->uri,
         generation = context->generation,
         pluginName = context->plugin,
         factoryName = context->factory]() {
            emit receiver->decoderFrameReceived(streamUri,
                                                generation,
                                                pluginName,
                                                factoryName);
        });

    g_free(capsText);
    if (caps) {
        gst_caps_unref(caps);
    }
    if (element) {
        gst_object_unref(element);
    }
    return GST_PAD_PROBE_REMOVE;
}

void GstVideoReceiver::_onNewPad(GstElement *element, GstPad *pad, gpointer data)
{
    GstVideoReceiver *self = static_cast<GstVideoReceiver*>(data);

    if (element == self->_source) {
        self->_onNewSourcePad(pad);
    } else if (element == self->_decoder) {
        if (isExplicitDecoder(element)) {
            const ObjectPipelineContext *const pipelineContext =
                objectPipelineContext(G_OBJECT(element));
            QString pluginName;
            QString factoryName;
            bool currentDecoderRoot = false;
            {
                QMutexLocker lock(&self->_decoderDiagnosticsMutex);
                currentDecoderRoot = self->_diagnosticDecoderRoot
                    && GST_OBJECT(self->_diagnosticDecoderRoot)
                        == GST_OBJECT(element);
                pluginName = self->_diagnosticDecoderPlugin;
                factoryName = self->_diagnosticDecoderFactory;
            }

            if (pipelineContext && currentDecoderRoot) {
                self->_installDecoderOutputProbe(
                    pad,
                    pipelineContext->uri,
                    pipelineContext->generation,
                    pluginName,
                    factoryName);
            }
        }
        (void) self->_onNewDecoderPad(
            pad, !isExplicitDecoder(element));
    } else {
        qCDebug(GstVideoReceiverLog) << "Unexpected call!";
    }
}

void GstVideoReceiver::_wrapWithGhostPad(GstElement *element, GstPad *pad, gpointer data)
{
    Q_UNUSED(data)

    gchar *name = gst_pad_get_name(pad);
    if (!name) {
        qCCritical(GstVideoReceiverLog) << "gst_pad_get_name() failed";
        return;
    }

    GstPad *ghostpad = gst_ghost_pad_new(name, pad);
    if (!ghostpad) {
        qCCritical(GstVideoReceiverLog) << "gst_ghost_pad_new() failed";
        g_clear_pointer(&name, g_free);
        return;
    }

    g_clear_pointer(&name, g_free);

    (void) gst_pad_set_active(ghostpad, TRUE);

    if (!gst_element_add_pad(GST_ELEMENT_PARENT(element), ghostpad)) {
        qCCritical(GstVideoReceiverLog) << "gst_element_add_pad() failed";
    }
}

void GstVideoReceiver::_linkPad(GstElement *element, GstPad *pad, gpointer data)
{
    gchar *name = gst_pad_get_name(pad);
    if (!name) {
        qCCritical(GstVideoReceiverLog) << "gst_pad_get_name() failed";
        return;
    }

    if (!gst_element_link_pads(element, name, GST_ELEMENT(data), "sink")) {
        qCCritical(GstVideoReceiverLog) << "gst_element_link_pads() failed";
    }

    g_clear_pointer(&name, g_free);
}

gboolean GstVideoReceiver::_padProbe(GstElement *element, GstPad *pad, gpointer user_data)
{
    Q_UNUSED(element)

    int *probeRes = static_cast<int*>(user_data);
    *probeRes |= 1;

    GstCaps *filter = gst_caps_from_string("application/x-rtp");
    if (filter) {
        GstCaps *caps = gst_pad_query_caps(pad, nullptr);
        if (caps) {
            if (!gst_caps_is_any(caps) && gst_caps_can_intersect(caps, filter)) {
                *probeRes |= 2;
            }

            gst_clear_caps(&caps);
        }

        gst_clear_caps(&filter);
    }

    return TRUE;
}

GstPadProbeReturn GstVideoReceiver::_teeProbe(GstPad *pad, GstPadProbeInfo *info, gpointer user_data)
{
    auto *const context =
        static_cast<ReceiverPipelineProbeContext *>(user_data);
    GstVideoReceiver *const receiver = context ? context->receiver : nullptr;
    if (!receiver || !context || !info
        || context->generation == 0
        || context->generation
            != receiver->_activePipelineGeneration.load()) {
        return GST_PAD_PROBE_OK;
    }

    const GstPadProbeType probeType = GST_PAD_PROBE_INFO_TYPE(info);
    if ((probeType & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) != 0) {
        GstEvent *const event = gst_pad_probe_info_get_event(info);
        if (event && GST_EVENT_TYPE(event) == GST_EVENT_CAPS) {
            GstCaps *caps = nullptr;
            gst_event_parse_caps(event, &caps);
            receiver->_actualVideoCodec.store(videoCodecFromCaps(caps));
        }
    }

    if ((probeType & GST_PAD_PROBE_TYPE_BUFFER) != 0) {
        int codec = receiver->_actualVideoCodec.load();
        if (codec == VIDEO_CODEC_UNKNOWN && pad) {
            GstCaps *const caps = gst_pad_get_current_caps(pad);
            codec = videoCodecFromCaps(caps);
            receiver->_actualVideoCodec.store(codec);
            if (caps) {
                gst_caps_unref(caps);
            }
        }
        receiver->_noteTeeFrame(context->uri,
                                context->generation,
                                codec);
    }

    return GST_PAD_PROBE_OK;
}

GstPadProbeReturn GstVideoReceiver::_videoSinkProbe(GstPad *pad, GstPadProbeInfo *info, gpointer user_data)
{
    Q_UNUSED(pad)
    Q_UNUSED(info)

    auto *const context =
        static_cast<ReceiverPipelineProbeContext *>(user_data);
    GstVideoReceiver *const pThis = context ? context->receiver : nullptr;
    if (pThis) {

        if (pThis->_resetVideoSink) {
            pThis->_resetVideoSink = false;

#if 0 // FIXME: this makes MPEG2-TS playing smooth but breaks RTSP
           gst_pad_send_event(pad, gst_event_new_flush_start());
           gst_pad_send_event(pad, gst_event_new_flush_stop(TRUE));

           GstBuffer* buf;

           if ((buf = gst_pad_probe_info_get_buffer(info)) != nullptr) {
               GstSegment* seg;

               if ((seg = gst_segment_new()) != nullptr) {
                   gst_segment_init(seg, GST_FORMAT_TIME);

                   seg->start = buf->pts;

                   gst_pad_send_event(pad, gst_event_new_segment(seg));

                   gst_segment_free(seg);
                   seg = nullptr;
               }

               gst_pad_set_offset(pad, -static_cast<gint64>(buf->pts));
           }
#endif
        }

        pThis->_noteVideoSinkFrame(context->uri, context->generation);
    }

    return GST_PAD_PROBE_OK;
}

GstPadProbeReturn GstVideoReceiver::_eosProbe(GstPad *pad, GstPadProbeInfo *info, gpointer user_data)
{
    Q_UNUSED(pad);
    Q_ASSERT(user_data);

    if (info) {
        const GstEvent *event = gst_pad_probe_info_get_event(info);
        if (GST_EVENT_TYPE(event) == GST_EVENT_EOS) {
            GstVideoReceiver *pThis = static_cast<GstVideoReceiver*>(user_data);
            pThis->_noteEndOfStream();
        }
    }

    return GST_PAD_PROBE_OK;
}

GstPadProbeReturn GstVideoReceiver::_keyframeWatch(GstPad *pad, GstPadProbeInfo *info, gpointer user_data)
{
    if (!info || !user_data) {
        qCCritical(GstVideoReceiverLog) << "Invalid arguments";
        return GST_PAD_PROBE_DROP;
    }

    GstBuffer *buf = gst_pad_probe_info_get_buffer(info);
    if (GST_BUFFER_FLAG_IS_SET(buf, GST_BUFFER_FLAG_DELTA_UNIT)) {
        // wait for a keyframe
        return GST_PAD_PROBE_DROP;
    }

    // set media file '0' offset to current timeline position - we don't want to touch other elements in the graph, except these which are downstream!
    gst_pad_set_offset(pad, -static_cast<gint64>(buf->pts));

    qCDebug(GstVideoReceiverLog) << "Got keyframe, stop dropping buffers";

    GstVideoReceiver *pThis = static_cast<GstVideoReceiver*>(user_data);
    pThis->_dispatchSignal([pThis]() { emit pThis->recordingStarted(pThis->recordingOutput()); });

    return GST_PAD_PROBE_REMOVE;
}

GstVideoWorker::GstVideoWorker(QObject *parent)
    : QThread(parent)
{
    // qCDebug(GstVideoReceiverLog) << this;
}

GstVideoWorker::~GstVideoWorker()
{
    // qCDebug(GstVideoReceiverLog) << this;
}

bool GstVideoWorker::needDispatch() const
{
    return (QThread::currentThread() != this);
}

void GstVideoWorker::dispatch(Task task)
{
    QMutexLocker lock(&_taskQueueSync);
    _taskQueue.enqueue(task);
    _taskQueueUpdate.wakeOne();
}

void GstVideoWorker::shutdown()
{
    if (needDispatch()) {
        dispatch([this]() { _shutdown = true; });
        (void) QThread::wait(2000);
    } else {
        QThread::quit();
    }
}

void GstVideoWorker::run()
{
    while (!_shutdown) {
        _taskQueueSync.lock();

        while (_taskQueue.isEmpty()) {
            _taskQueueUpdate.wait(&_taskQueueSync);
        }

        const Task task = _taskQueue.dequeue();

        _taskQueueSync.unlock();

        task();
    }
}
