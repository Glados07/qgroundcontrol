/****************************************************************************
 * Observe the RTSP receiver before PLAYING, including sessions with no video.
 ****************************************************************************/

#include "FpvStreamDiagnostics.h"

#if defined(QGC_GST_STREAMING)
#include "../../FpvRtspProfile.h"
#include "FpvAccessUnitStats.h"

#include <QtCore/QDebug>
#include <QtCore/QLoggingCategory>
#include <gst/gst.h>

// Enabled by fpv-start via --logging. Normal sessions install no probes.
Q_LOGGING_CATEGORY(FpvStreamLog, "gcs.custom.video.fpvstream", QtInfoMsg)

namespace {
struct Session {
    QString uri;
    quint64 generation;
};

struct SampleClock {
    gint64 next = 0;

    bool due()
    {
        const gint64 now = g_get_monotonic_time();
        if (now < next) {
            return false;
        }
        next = now + 2 * G_USEC_PER_SEC;
        return true;
    }
};

// Each signal closure has a copy of the immutable session identity. Each pad
// owns its counters and updates them only for serialized downstream data.
void observeSignal(GstElement *element, const char *signal, GCallback callback, const Session &session)
{
    g_signal_connect_data(element, signal, callback, new Session(session),
        [](gpointer value, GClosure *) { delete static_cast<Session *>(value); }, GConnectFlags(0));
}

template<class T>
void observePad(GstPad *pad, GstPadProbeCallback callback, T *state)
{
    const auto types = static_cast<GstPadProbeType>(GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM
        | GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_BUFFER_LIST);
    if (!gst_pad_add_probe(pad, types, callback, state,
                           [](gpointer value) { delete static_cast<T *>(value); })) {
        delete state;
    }
}

const GstStructure *capsEvent(GstPadProbeInfo *info)
{
    GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
    if (GST_EVENT_TYPE(event) != GST_EVENT_CAPS) {
        return nullptr;
    }
    GstCaps *caps = nullptr;
    gst_event_parse_caps(event, &caps);
    return caps && gst_caps_get_size(caps) ? gst_caps_get_structure(caps, 0) : nullptr;
}

const char *field(const GstStructure *caps, const char *key)
{
    const char *value = gst_structure_get_string(caps, key);
    return value ? value : "unknown";
}

QString capsValue(const GstStructure *caps, const char *key)
{
    const GValue *value = gst_structure_get_value(caps, key);
    gchar *raw = value ? gst_value_serialize(value) : nullptr;
    const QString text = raw ? QString::fromUtf8(raw) : QStringLiteral("unknown");
    g_free(raw);
    return text;
}

struct RtpTrack {
    Session id;
    guint session;
    guint ssrc;
    bool jitter;
    SampleClock clock;
    quint64 packets = 0;
    quint64 controlPackets = 0;
    quint64 invalidHeaders = 0;

    void noteInput(GstBuffer *buffer)
    {
        // recv_rtp_sink can also see RTCP receiver reports. Inspect only
        // the fixed prefix; counting these as video would mask a silent feed.
        guint8 prefix[4];
        const gsize size = gst_buffer_get_size(buffer);
        if (size < sizeof(prefix) || gst_buffer_extract(buffer, 0, prefix, sizeof(prefix)) != sizeof(prefix)
            || (prefix[0] >> 6) != 2) {
            ++invalidHeaders;
        } else if (prefix[1] >= 192 && prefix[1] <= 223
                   && (GST_READ_UINT16_BE(prefix + 2) + 1u) * 4u <= size) {
            ++controlPackets;
        } else if (size < 12u + (prefix[0] & 0x0fu) * 4u) {
            ++invalidHeaders;
        } else {
            ++packets;
        }
    }

    void logInput(bool finalSample) const
    {
        qCDebug(FpvStreamLog) << "FPV_RTP_IN uri" << id.uri << "generation" << id.generation
            << "session" << session << "received" << packets << "rtcp" << controlPackets
            << "invalidHeaders" << invalidHeaders << "final" << finalSample;
    }

    ~RtpTrack()
    {
        if (!jitter && (packets || controlPackets || invalidHeaders)) {
            logInput(true);
        }
    }
};

void logJitter(GstPad *pad, const RtpTrack &track)
{
    GstElement *element = gst_pad_get_parent_element(pad);
    if (!element) {
        return;
    }
    GstStructure *stats = nullptr;
    guint latency = 0;
    g_object_get(element, "stats", &stats, "latency", &latency, nullptr);
    gst_object_unref(element);
    if (!stats) {
        return;
    }
    guint64 pushed, lost, late, duplicates, jitter;
    if (gst_structure_get_uint64(stats, "num-pushed", &pushed)
        && gst_structure_get_uint64(stats, "num-lost", &lost)
        && gst_structure_get_uint64(stats, "num-late", &late)
        && gst_structure_get_uint64(stats, "num-duplicates", &duplicates)
        && gst_structure_get_uint64(stats, "avg-jitter", &jitter)) {
        qCDebug(FpvStreamLog) << "FPV_JITTER uri" << track.id.uri << "generation" << track.id.generation
            << "session" << track.session << "ssrc" << track.ssrc << "latencyMs" << latency
            << "received" << track.packets << "pushed" << pushed << "lost" << lost
            << "late" << late << "duplicates" << duplicates << "avgJitterNs" << jitter;
    }
    gst_structure_free(stats);
}

GstPadProbeReturn observeRtp(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    auto &track = *static_cast<RtpTrack *>(data);
    if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
        if (const GstStructure *caps = capsEvent(info)) {
            qCDebug(FpvStreamLog) << "FPV_RTP_CAPS uri" << track.id.uri << "generation" << track.id.generation
                << "session" << track.session << "ssrc" << track.ssrc
                << "stage" << (track.jitter ? "jitter" : "input")
                << "media" << field(caps, "media") << "encoding" << field(caps, "encoding-name");
        }
        return GST_PAD_PROBE_OK;
    }
    const bool waitingForFirst = !track.packets;
    const bool isList = GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_BUFFER_LIST;
    if (track.jitter) {
        track.packets += isList ? gst_buffer_list_length(GST_PAD_PROBE_INFO_BUFFER_LIST(info)) : 1;
    } else if (isList) {
        GstBufferList *list = GST_PAD_PROBE_INFO_BUFFER_LIST(info);
        for (guint i = 0; i < gst_buffer_list_length(list); ++i) {
            track.noteInput(gst_buffer_list_get(list, i));
        }
    } else {
        track.noteInput(GST_PAD_PROBE_INFO_BUFFER(info));
    }
    if (track.clock.due() || (waitingForFirst && track.packets)) {
        if (track.jitter) {
            logJitter(pad, track);
        } else {
            track.logInput(false);
        }
    }
    return GST_PAD_PROBE_OK;
}

void managerPadAdded(GstElement *, GstPad *pad, gpointer data)
{
    constexpr char prefix[] = "recv_rtp_sink_";
    if (!g_str_has_prefix(GST_PAD_NAME(pad), prefix)) {
        return;
    }
    const auto index = static_cast<guint>(g_ascii_strtoull(GST_PAD_NAME(pad) + sizeof(prefix) - 1, nullptr, 10));
    observePad(pad, observeRtp, new RtpTrack{*static_cast<Session *>(data), index, 0, false, {}});
}

void newJitterBuffer(GstElement *, GstElement *jitter, guint session, guint ssrc, gpointer data)
{
    if (GstPad *pad = gst_element_get_static_pad(jitter, "sink")) {
        observePad(pad, observeRtp, new RtpTrack{*static_cast<Session *>(data), session, ssrc, true, {}});
        gst_object_unref(pad);
    }
}

void newManager(GstElement *, GstElement *manager, gpointer data)
{
    const auto &id = *static_cast<Session *>(data);
    observeSignal(manager, "pad-added", G_CALLBACK(managerPadAdded), id);
    if (g_signal_lookup("new-jitterbuffer", G_OBJECT_TYPE(manager))) {
        observeSignal(manager, "new-jitterbuffer", G_CALLBACK(newJitterBuffer), id);
    }
}

void receivedSdp(GstElement *, gpointer, gpointer data)
{
    const auto &id = *static_cast<Session *>(data);
    qCDebug(FpvStreamLog) << "FPV_SDP uri" << id.uri << "generation" << id.generation;
}

struct VideoTrack {
    Session id;
    SampleClock clock;
    FpvAccessUnitStats stats;
    bool ready = false;
    quint64 seen = 0;
    quint64 unmapped = 0;
    quint64 corrupt = 0;
    quint64 discontinuities = 0;

    void logFrames(bool finalSample) const
    {
        qCDebug(FpvStreamLog) << "FPV_AU uri" << id.uri << "generation" << id.generation
            << "seen" << seen << "inspected" << stats.units << "keyframes" << stats.keyframes
            << "vps" << stats.vps << "sps" << stats.sps << "pps" << stats.pps
            << "malformed" << stats.malformed << "unmapped" << unmapped
            << "corrupt" << corrupt << "discont" << discontinuities << "final" << finalSample;
    }

    ~VideoTrack()
    {
        if (seen) {
            logFrames(true);
        }
    }
};

void configureVideo(VideoTrack &video, const GstStructure *caps)
{
    const bool h264 = gst_structure_has_name(caps, "video/x-h264");
    const bool h265 = gst_structure_has_name(caps, "video/x-h265");
    const char *format = field(caps, "stream-format");
    const bool annexB = g_str_equal(format, "byte-stream");
    const GValue *value = gst_structure_get_value(caps, "codec_data");
    GstBuffer *config = value && GST_VALUE_HOLDS_BUFFER(value) ? gst_value_get_buffer(value) : nullptr;
    GstMapInfo map = GST_MAP_INFO_INIT;
    const bool mapped = config && gst_buffer_map(config, &map, GST_MAP_READ);
    using Codec = FpvAccessUnitStats::Codec;
    const bool supported = (h264 || h265) && (!config || mapped)
        && g_str_equal(field(caps, "alignment"), "au");
    // Reset the configuration even when renegotiation removes AU alignment.
    video.ready = video.stats.setCaps(h264 ? Codec::H264 : Codec::H265, supported && annexB,
                                     map.data, supported ? map.size : 0);
    if (mapped) {
        gst_buffer_unmap(config, &map);
    }
    qCDebug(FpvStreamLog) << "FPV_CONFIG uri" << video.id.uri << "generation" << video.id.generation
        << "codec" << gst_structure_get_name(caps) << "format" << format << "alignment" << field(caps, "alignment")
        << "profile" << field(caps, "profile") << "level" << field(caps, "level")
        << "width" << capsValue(caps, "width") << "height" << capsValue(caps, "height")
        << "fps" << capsValue(caps, "framerate") << "bitDepth" << capsValue(caps, "bit-depth-luma")
        << "chroma" << field(caps, "chroma-format")
        << "scanReady" << video.ready << "lengthSize" << int(video.stats.lengthSize)
        << "configVPS" << video.stats.configVps << "configSPS" << video.stats.configSps
        << "configPPS" << video.stats.configPps;
}

void inspectFrame(VideoTrack &video, GstBuffer *buffer)
{
    ++video.seen;
    video.corrupt += GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_CORRUPTED);
    video.discontinuities += GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DISCONT);
    auto &stats = video.stats;
    const auto previousKeys = stats.keyframes;
    if (video.ready) {
        GstMapInfo map = GST_MAP_INFO_INIT;
        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            stats.addAccessUnit(map.data, map.size);
            gst_buffer_unmap(buffer, &map);
        } else {
            ++video.unmapped;
        }
    }
    if (video.clock.due() || (!previousKeys && stats.keyframes)) {
        video.logFrames(false);
    }
}

GstPadProbeReturn observeVideo(GstPad *, GstPadProbeInfo *info, gpointer data)
{
    auto &video = *static_cast<VideoTrack *>(data);
    if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
        if (const GstStructure *caps = capsEvent(info)) {
            configureVideo(video, caps);
        }
    } else if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_BUFFER_LIST) {
        GstBufferList *list = GST_PAD_PROBE_INFO_BUFFER_LIST(info);
        for (guint i = 0; i < gst_buffer_list_length(list); ++i) {
            inspectFrame(video, gst_buffer_list_get(list, i));
        }
    } else {
        inspectFrame(video, GST_PAD_PROBE_INFO_BUFFER(info));
    }
    return GST_PAD_PROBE_OK;
}
} // namespace

void FpvStreamDiagnostics::logActivation()
{
    qCDebug(FpvStreamLog) << "FPV_DIAGNOSTICS schema=2";
}

void FpvStreamDiagnostics::install(GstElement *source, GstElement *tee, const QString &uri, quint64 generation)
{
    if (!FpvStreamLog().isDebugEnabled()
        || (uri != FpvRtspProfile::kCellularVideo && uri != FpvRtspProfile::kLocalVideo)) {
        return;
    }
    const Session id{uri, generation};
    guint latency = 0;
    g_object_get(source, "latency", &latency, nullptr);
    qCDebug(FpvStreamLog) << "FPV_SOURCE uri" << uri << "generation" << generation << "latencyMs" << latency;
    observeSignal(source, "on-sdp", G_CALLBACK(receivedSdp), id);
    observeSignal(source, "new-manager", G_CALLBACK(newManager), id);
    if (GstPad *pad = gst_element_get_static_pad(tee, "sink")) {
        observePad(pad, observeVideo, new VideoTrack{id, {}, {}});
        gst_object_unref(pad);
    }
}
#endif
