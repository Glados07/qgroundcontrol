#pragma once
#include <QtCore/QVariant>

class UDPTestFact
{
public:
    explicit UDPTestFact(QVariant value) : _value(value) {}
    QVariant rawValue() const { return _value; }
private:
    QVariant _value;
};

class AutoConnectSettings
{
public:
    UDPTestFact *udpTargetHostIP() { return &_host; }
    UDPTestFact *udpTargetHostPort() { return &_port; }
    UDPTestFact *udpListenPort() { return &_port; }
private:
    UDPTestFact _host{QString()};
    UDPTestFact _port{14550};
};
