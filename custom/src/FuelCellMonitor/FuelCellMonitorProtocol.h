/****************************************************************************
 * Fuel-cell monitoring EVENT contract shared with the PX4 source model.
 ****************************************************************************/
#pragma once

#include "MAVLinkLib.h"

#include <QtCore/QString>
#include <QtCore/QtEndian>

namespace FuelCellMonitorProtocol {

inline constexpr quint32 LinkEventId = 0x01F1E47B;
inline constexpr quint32 DeviceEventId = 0x01C7E8D1;

enum Domain { Link, Device };

struct Transition {
    quint64 session = 0;
    quint32 sequence = 0;
    quint32 previousEpisode = 0;
    quint32 episode = 0;
    quint8 previousState = 0;
    quint8 state = 0;
    quint8 flags = 0;
    Domain domain = Link;
};

inline bool isFuelCellEvent(quint32 id)
{
    return id == LinkEventId || id == DeviceEventId;
}

inline bool decode(const mavlink_event_t &event, Transition &transition)
{
    if (!isFuelCellEvent(event.id)) {
        return false;
    }
    const auto *arguments = event.arguments;
    transition.session = qFromLittleEndian<quint64>(arguments);
    transition.sequence = qFromLittleEndian<quint32>(arguments + 8);
    transition.previousEpisode = qFromLittleEndian<quint32>(arguments + 12);
    transition.episode = qFromLittleEndian<quint32>(arguments + 16);
    transition.previousState = arguments[20];
    transition.state = arguments[21];
    transition.flags = arguments[22];
    transition.domain = event.id == LinkEventId ? Link : Device;
    if (!transition.session || !transition.sequence || (transition.flags & ~quint8(3))
        || transition.previousEpisode > transition.sequence || transition.episode > transition.sequence) {
        return false;
    }
    if (transition.domain == Link) {
        return transition.previousState <= 2 && transition.state >= 1 && transition.state <= 2
            && transition.flags == 0;
    }
    return transition.state <= 15
        && (transition.previousState <= 15 || transition.previousState == 255)
        && bool(transition.flags & 1) == (transition.previousState == 255)
        && bool(transition.flags & 2) == (transition.state >= 14);
}

inline QString stateText(quint8 state)
{
    switch (state) {
    case 0: return QStringLiteral("上电中");
    case 1: return QStringLiteral("上电完成");
    case 2: return QStringLiteral("进入待机");
    case 3: return QStringLiteral("待机");
    case 4: return QStringLiteral("启动中");
    case 5: return QStringLiteral("启动完成");
    case 6: return QStringLiteral("运行中");
    case 7: return QStringLiteral("停机中");
    case 8: return QStringLiteral("停机完成");
    case 9: return QStringLiteral("进入故障停机");
    case 10: return QStringLiteral("故障停机完成");
    case 11: return QStringLiteral("进入紧急停机");
    case 12: return QStringLiteral("紧急停机完成");
    case 13: return QStringLiteral("输出电流受限");
    default: return QStringLiteral("未知状态（%1）").arg(state);
    }
}

inline QString transitionText(const Transition &transition)
{
    if (transition.domain == Link) {
        if (transition.state == 2) {
            return QStringLiteral("燃料电池控制器 CAN 通信断开");
        }
        return transition.previousState == 2 ? QStringLiteral("燃料电池控制器 CAN 通信已恢复")
                                              : QStringLiteral("燃料电池控制器 CAN 通信已连接");
    }
    const QString current = stateText(transition.state);
    if (transition.state >= 14) {
        return transition.episode ? QStringLiteral("燃料电池：%1，此前异常待确认").arg(current)
                                  : QStringLiteral("燃料电池：%1").arg(current);
    }
    if (transition.previousEpisode && !transition.episode) {
        return QStringLiteral("燃料电池已退出此前异常状态，当前：%1").arg(current);
    }
    return QStringLiteral("燃料电池：%1").arg(current);
}

} // namespace FuelCellMonitorProtocol
