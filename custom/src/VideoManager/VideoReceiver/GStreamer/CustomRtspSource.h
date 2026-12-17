#pragma once

#include "../../FpvRtspProfile.h"
#include "FpvStreamDiagnostics.h"

#include <gst/gst.h>

namespace CustomRtspSource {
inline void configure(GstElement *source, GstElement *tee, const QString &uri, quint64 generation)
{
    if (const auto latencyMs = FpvRtspProfile::latencyOverrideMs(uri)) {
        g_object_set(source, "latency", *latencyMs, nullptr);
    }
    FpvStreamDiagnostics::install(source, tee, uri, generation);
}
}
