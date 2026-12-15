#pragma once
#include "AutoConnectSettings.h"
class SettingsManager
{
public:
    static SettingsManager *instance() { static SettingsManager settings; return &settings; }
    AutoConnectSettings *autoConnectSettings() { return &_autoConnect; }
private:
    AutoConnectSettings _autoConnect;
};
