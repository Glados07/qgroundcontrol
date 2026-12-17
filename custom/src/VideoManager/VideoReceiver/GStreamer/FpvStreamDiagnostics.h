/****************************************************************************
 * Per-session diagnostics for the two A8 Mini RTSP profiles.
 ****************************************************************************/

#pragma once

#if defined(QGC_GST_STREAMING)
#include <QtCore/QString>

typedef struct _GstElement GstElement;

namespace FpvStreamDiagnostics {
void logActivation();
void install(GstElement *source, GstElement *tee, const QString &uri, quint64 generation);
}
#endif
