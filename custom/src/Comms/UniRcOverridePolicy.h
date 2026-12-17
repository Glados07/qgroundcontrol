#pragma once

#include "MAVLinkLib.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

// Raw SDK PWM channels keep their original order and values. Flight-controller
// calibration and channel mapping remain in the flight controller.
class UniRcOverridePolicy
{
public:
    static constexpr int ChannelCount = 16;
    static constexpr int DefaultFrameRateHz = 20;
    static constexpr int FreshnessMs = 350;
    using Input = std::array<int, ChannelCount>;
    using Channels = std::array<uint16_t, ChannelCount>;
    enum class Action { None, Channels, Release };

    static constexpr bool supportsFrameRate(int hz)
    {
        return hz == 5 || hz == 10 || hz == 20 || hz == 50;
    }

    bool setFrameRateHz(int hz)
    {
        if (!supportsFrameRate(hz)) return false;
        const int periodMs = 1000 / hz;
        if (periodMs == _periodMs) return false;
        _periodMs = periodMs;
        return true;
    }

    int periodMs() const { return _periodMs; }

    void setEnabled(bool enabled)
    {
        if (_enabled != enabled) invalidate();
        _enabled = enabled;
    }

    bool update(const Input &input, int64_t nowMs)
    {
        if (!_enabled) return false;
        for (int value : input) {
            if (value < 900 || value > 2100) {
                invalidate();
                return false;
            }
        }
        for (int i = 0; i < ChannelCount; ++i) _channels[i] = uint16_t(input[i]);
        _sampleTime = nowMs;
        _sampleValid = true;
        return true;
    }

    void invalidate() { _sampleValid = false; }
    bool active() const { return _active; }
    Action poll(int64_t nowMs)
    {
        if (!_enabled || !_sampleValid || nowMs < _sampleTime || nowMs - _sampleTime >= FreshnessMs) {
            _sampleValid = false;
            if (!_active) return Action::None;
            _active = false;
            return Action::Release;
        }
        if (_active && nowMs - _lastSendTime < _periodMs) return Action::None;
        _active = true;
        _lastSendTime = nowMs;
        return Action::Channels;
    }

    // Schedule from the last output, never from the time of an intervening SDK sample.
    int nextWakeupMs(int64_t nowMs) const
    {
        if (!_active) return 0;
        const auto deadline = std::min(_lastSendTime + _periodMs, _sampleTime + FreshnessMs);
        return int(std::max<int64_t>(1, deadline - nowMs));
    }

    mavlink_rc_channels_override_t packet(uint8_t targetSystem, uint8_t targetComponent, bool release) const
    {
        mavlink_rc_channels_override_t packet{};
        packet.target_system = targetSystem;
        packet.target_component = targetComponent;
        std::array<uint16_t, 18> values{};
        for (int i = 0; i < ChannelCount; ++i)
            values[i] = release ? (i < 8 ? uint16_t(0) : uint16_t(65534)) : _channels[i];
        // Channels 17 and 18 are never overridden by the 16-channel SDK.
        values[16] = values[17] = std::numeric_limits<uint16_t>::max();
        packet.chan1_raw = values[0]; packet.chan2_raw = values[1];
        packet.chan3_raw = values[2]; packet.chan4_raw = values[3];
        packet.chan5_raw = values[4]; packet.chan6_raw = values[5];
        packet.chan7_raw = values[6]; packet.chan8_raw = values[7];
        packet.chan9_raw = values[8]; packet.chan10_raw = values[9];
        packet.chan11_raw = values[10]; packet.chan12_raw = values[11];
        packet.chan13_raw = values[12]; packet.chan14_raw = values[13];
        packet.chan15_raw = values[14]; packet.chan16_raw = values[15];
        packet.chan17_raw = values[16]; packet.chan18_raw = values[17];
        return packet;
    }

private:
    Channels _channels{};
    bool _enabled = false;
    bool _sampleValid = false;
    bool _active = false;
    int _periodMs = 1000 / DefaultFrameRateHz;
    int64_t _sampleTime = 0;
    int64_t _lastSendTime = 0;
};
