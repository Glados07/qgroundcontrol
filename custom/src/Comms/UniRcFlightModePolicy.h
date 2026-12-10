#pragma once

#include "UniRcOverridePolicy.h"

// CH15 is a latching button. A fresh input session starts by learning its
// position; only subsequent transitions request a flight mode.
class UniRcFlightModePolicy
{
public:
    static constexpr int ChannelIndex = 14;
    static constexpr int Threshold = 1500;
    enum class Action { None, Hold, Return };

    void invalidate()
    {
        _position = Action::None;
        _sampleValid = false;
    }

    Action update(int value, int64_t nowMs)
    {
        if (value < 900 || value > 2100) {
            invalidate();
            return Action::None;
        }
        if (!_sampleValid || nowMs < _sampleTime
            || nowMs - _sampleTime >= UniRcOverridePolicy::FreshnessMs) {
            _position = Action::None;
        }
        _sampleTime = nowMs;
        _sampleValid = true;
        if (value == Threshold) return Action::None;
        const auto position = value < Threshold ? Action::Return : Action::Hold;
        const bool changed = _position != Action::None && _position != position;
        _position = position;
        return changed ? position : Action::None;
    }

private:
    Action _position = Action::None;
    bool _sampleValid = false;
    int64_t _sampleTime = 0;
};
