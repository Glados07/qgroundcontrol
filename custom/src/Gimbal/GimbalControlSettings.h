/****************************************************************************
 *
 * 思翼云台控制设置组。
 * 与 QGC 原生 GimbalControllerSettings 分离，避免影响 MAVLink 云台控制。
 *
 ****************************************************************************/

#pragma once

#include "SettingsGroup.h"

class GimbalControlSettings : public SettingsGroup
{
    Q_OBJECT

public:
    explicit GimbalControlSettings(QObject* parent = nullptr);

    DEFINE_SETTING_NAME_GROUP()

    DEFINE_SETTINGFACT(enabled)
    DEFINE_SETTINGFACT(localMediaStorageEnabled)
    DEFINE_SETTINGFACT(sdkHost)
    DEFINE_SETTINGFACT(sdkPort)
    DEFINE_SETTINGFACT(zoomStep)
    DEFINE_SETTINGFACT(uniRcZoomDirectionReversed)
    DEFINE_SETTINGFACT(roukeEnabled)
    DEFINE_SETTINGFACT(roukePayloadAddress)
    DEFINE_SETTINGFACT(roukeUdpHost)
    DEFINE_SETTINGFACT(roukeUdpPort)
    DEFINE_SETTINGFACT(roukeLocalPort)
    DEFINE_SETTINGFACT(roukeYawSpeedLimit)
    DEFINE_SETTINGFACT(roukePitchSpeedLimit)
    DEFINE_SETTINGFACT(roukeRollSpeedLimit)
    DEFINE_SETTINGFACT(roukeYawReversed)
    DEFINE_SETTINGFACT(roukePitchReversed)
    DEFINE_SETTINGFACT(mt11Enabled)
    DEFINE_SETTINGFACT(mt11SdkHost)
    DEFINE_SETTINGFACT(mt11SdkPort)
    DEFINE_SETTINGFACT(mt11ZoomStep)
    DEFINE_SETTINGFACT(mavlinkAutoVideoStream)
    DEFINE_SETTINGFACT(forceAndroidH265HardwareDecoder)
    DEFINE_SETTINGFACT(uniRcChannelControlEnabled)
    DEFINE_SETTINGFACT(uniRcSdkInterface)
    DEFINE_SETTINGFACT(uniRcSdkBluetoothAddress)
};
