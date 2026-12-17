#pragma once

#include <QtCore/QString>

#include <optional>

namespace FpvRtspProfile {
inline const QString kLocalVideo = QStringLiteral("rtsp://192.168.144.25:8554/main.264");
inline const QString kCellularVideo = QStringLiteral("rtsp://119.45.168.211:52154/main.264");

// Resolve the immutable URI of this pipeline, including reconnects and
// manually selected sources, independently of the flight-control transport.
inline std::optional<unsigned> latencyOverrideMs(const QString &uri)
{
    if (uri == kCellularVideo) {
        return 200u;
    }
    return std::nullopt;
}
}
