#pragma once

#include <QtCore/QtGlobal>

// One UDP camera session. Times are monotonic milliseconds from the manager.
class A8MiniSdkPollPolicy
{
public:
    static constexpr int DiscoveryMs = 2000;
    static constexpr int ModePollMs = 4000;
    static constexpr int ModeTimeoutMs = 6000;
    static constexpr int StatusPollMs = 5000;
    static constexpr int RetryMs = 1500;
    static constexpr int OfflineMs = 8000;
    static constexpr int SlowRetryMs = 30000;

    struct Requests {
        bool status = false;
        bool recording = false;
        bool maximum = false;
        bool zoom = false;
        int nextDelayMs = DiscoveryMs;
    };

    void reset() { *this = {}; }
    bool online() const { return _lastStatus >= 0; }
    bool expired(qint64 now) const { return online() && now - _lastStatus >= OfflineMs; }

    // Only a decoded 0x0A reply renews the session, never an outgoing command.
    void statusReceived(qint64 now)
    {
        _lastStatus = now;
        _nextStatus = now + StatusPollMs;
    }

    Requests poll(qint64 now, bool haveRecording, bool haveMaximum, bool needZoom)
    {
        Requests requests;
        if (now >= _nextStatus) {
            requests.status = true;
            _nextStatus = now + (online() ? RetryMs : DiscoveryMs);
        }
        qint64 next = _nextStatus;
        if (online()) {
            next = qMin(next, _lastStatus + OfflineMs);
            requests.recording = _recording.due(now, !haveRecording, next);
            requests.maximum = _maximum.due(now, !haveMaximum, next);
            requests.zoom = _zoom.due(now, needZoom, next);
        }
        requests.nextDelayMs = int(qMax<qint64>(1, next - now));
        return requests;
    }

private:
    struct MissingValue {
        qint64 nextAttempt = 0;
        int attempts = 0;

        bool due(qint64 now, bool missing, qint64& next)
        {
            if (!missing) {
                *this = {};
                return false;
            }
            const bool send = now >= nextAttempt;
            if (send) {
                // Back off independently when firmware omits a capability.
                if (attempts < 3) ++attempts;
                nextAttempt = now + (attempts < 3 ? DiscoveryMs : SlowRetryMs);
            }
            next = qMin(next, nextAttempt);
            return send;
        }
    };

    qint64 _lastStatus = -1;
    qint64 _nextStatus = 0;
    MissingValue _recording;
    MissingValue _maximum;
    MissingValue _zoom;
};
