#pragma once

#include <QtNetwork/QNetworkRequest>

namespace CustomFileDownloadPolicy {

// Optional whole-request deadline, including redirects. Firmware downloads
// keep only the inactivity limit; vehicle metadata also has a total deadline.
constexpr QNetworkRequest::Attribute totalTimeoutAttribute =
    static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 1);
constexpr int networkIdleTimeoutMs = 30000;
constexpr int componentDownloadTimeoutMs = 15000;
constexpr int maximumRedirects = 10;

} // namespace CustomFileDownloadPolicy
