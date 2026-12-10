#pragma once

#include "MAVLinkLib.h"
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QVariant>
#include <QtNetwork/QHostAddress>
#include <memory>

class Fact : public QObject {
    Q_OBJECT
public:
    explicit Fact(const QVariant& value = {}) : _value(value) {}
    QVariant rawValue() const { return _value; }
    void setRawValue(const QVariant& value) {
        if (_value != value) { _value = value; emit rawValueChanged(value); }
    }
signals:
    void rawValueChanged(const QVariant& value);
private:
    QVariant _value;
};

class VideoSettings {
public:
    Fact* rtspUrl() { return &_url; }
    Fact* videoSource() { return &_source; }
    Fact* streamEnabled() { return &_enabled; }
    static constexpr const char* videoSourceRTSP = "RTSP Video Stream";
private:
    Fact _url{QStringLiteral("rtsp://192.168.144.25:8554/main.264")};
    Fact _source{QStringLiteral("No Video")};
    Fact _enabled{false};
};

class AutoConnectSettings {
public:
    Fact* autoConnectUDP() { return &_enabled; }
    Fact* udpListenPort() { return &_port; }
    Fact* udpTargetHostIP() { return &_host; }
    Fact* udpTargetHostPort() { return &_targetPort; }
private:
    Fact _enabled{false};
    Fact _port{14550};
    Fact _host{QString()};
    Fact _targetPort{14550};
};

class SettingsManager {
public:
    static SettingsManager* instance() { static SettingsManager manager; return &manager; }
    VideoSettings* videoSettings() { return &_video; }
    AutoConnectSettings* autoConnectSettings() { return &_auto; }
private:
    VideoSettings _video;
    AutoConnectSettings _auto;
};

class LinkInterface;
using SharedLinkInterfacePtr = std::shared_ptr<LinkInterface>;
class LinkConfiguration : public QObject {
    Q_OBJECT
public:
    explicit LinkConfiguration(const QString& name) : _name(name) {}
    QString name() const { return _name; }
    bool isForwarding() const { return false; }
    void setDynamic(bool) {}
    LinkInterface* link() const { return active.lock().get(); }
    std::weak_ptr<LinkInterface> active;
private:
    QString _name;
};
using SharedLinkConfigurationPtr = std::shared_ptr<LinkConfiguration>;
struct UDPClient { QHostAddress address; quint16 port; };
class UDPConfiguration : public LinkConfiguration {
    Q_OBJECT
public:
    explicit UDPConfiguration(const QString& name) : LinkConfiguration(name) {}
    void setLocalPort(quint16 port) { _port = port; }
    quint16 localPort() const { return _port; }
    void addHost(const QString& host, quint16 port) { _targets.append(std::make_shared<UDPClient>(UDPClient{QHostAddress(host), port})); }
    const QList<std::shared_ptr<UDPClient>>& targetHosts() const { return _targets; }
private:
    quint16 _port = 0;
    QList<std::shared_ptr<UDPClient>> _targets;
};
class LinkInterface : public QObject {
    Q_OBJECT
public:
    explicit LinkInterface(const SharedLinkConfigurationPtr& config) : _config(config) {}
    SharedLinkConfigurationPtr linkConfiguration() const { return _config; }
    bool isConnected() const { return open; }
    bool mavlinkChannelIsSet() const { return channelSet; }
    uint8_t mavlinkChannel() const { return channel; }
    void writeBytesThreadSafe(const char* bytes, int length) { writes.append(QByteArray(bytes, length)); }
    void disconnect() { ++disconnectCalls; }
    void finishConnecting() { open = true; emit connected(); }
    void finishDisconnecting() { open = false; emit disconnected(); }
    bool open = false;
    bool channelSet = true;
    uint8_t channel = 0;
    QList<QByteArray> writes;
    int disconnectCalls = 0;
signals:
    void connected();
    void disconnected();
    void communicationError(const QString& title, const QString& error);
private:
    SharedLinkConfigurationPtr _config;
};
class LinkManager : public QObject {
    Q_OBJECT
public:
    static LinkManager* instance() { static LinkManager manager; return &manager; }
    QList<SharedLinkInterfacePtr> links() const { return _links; }
    bool containsLink(const LinkInterface* link) const { for (auto p : _links) { if (p.get() == link) return true; } return false; }
    SharedLinkInterfacePtr sharedLinkInterfacePointerForLink(const LinkInterface* link) {
        for (auto p : _links) { if (p.get() == link) return p; } return {};
    }
    bool createConnectedLink(SharedLinkConfigurationPtr& config) {
        ++createCalls;
        if (failCreate) return false;
        const auto link = std::make_shared<LinkInterface>(config);
        config->active = link;
        _links.append(link);
        connect(link.get(), &LinkInterface::disconnected, this, [this, raw = link.get()]() {
            for (int i = _links.size() - 1; i >= 0; --i) { if (_links[i].get() == raw) _links.removeAt(i); }
        });
        return true;
    }
    void reset() { _links.clear(); createCalls = 0; failCreate = false; }
    int createCalls = 0;
    bool failCreate = false;
private:
    QList<SharedLinkInterfacePtr> _links;
};

class VehicleLinkManager {
public:
    bool containsLink(LinkInterface* link) const { return links.contains(link); }
    QList<LinkInterface*> links;
};
class FirmwarePlugin {
public:
    bool setFlightMode(const QString& mode, uint8_t* baseMode, uint32_t* customMode) {
        if (!modeAvailable || (mode != QStringLiteral("Hold") && mode != QStringLiteral("Return"))) return false;
        *baseMode = MAV_MODE_FLAG_CUSTOM_MODE_ENABLED;
        *customMode = mode == QStringLiteral("Hold") ? 0x03040000 : 0x05040000;
        return true;
    }
    bool modeAvailable = true;
};
class Vehicle : public QObject {
public:
    explicit Vehicle(int id = 1, int component = 1) : _id(id), _component(component) {}
    int id() const { return _id; }
    int defaultComponentId() const { return _component; }
    VehicleLinkManager* vehicleLinkManager() { return &_links; }
    MAV_AUTOPILOT firmwareType() const { return firmware; }
    QString pauseFlightMode() const { return QStringLiteral("Hold"); }
    QString rtlFlightMode() const { return QStringLiteral("Return"); }
    FirmwarePlugin* firmwarePlugin() { return &_firmware; }
    bool sendMessageOnLinkThreadSafe(LinkInterface* link, mavlink_message_t message) {
        if (failSend || !link || !link->isConnected()) return false;
        uint8_t bytes[MAVLINK_MAX_PACKET_LEN];
        const auto size = mavlink_msg_to_send_buffer(bytes, &message);
        link->writeBytesThreadSafe(reinterpret_cast<const char*>(bytes), size);
        return true;
    }
    MAV_AUTOPILOT firmware = MAV_AUTOPILOT_PX4;
    bool failSend = false;
private:
    int _id;
    int _component;
    FirmwarePlugin _firmware;
    VehicleLinkManager _links;
};
class MultiVehicleManager : public QObject {
    Q_OBJECT
public:
    static MultiVehicleManager* instance() { static MultiVehicleManager manager; return &manager; }
    Vehicle* activeVehicle() const { return _active; }
    void setActiveVehicle(Vehicle* vehicle) { _active = vehicle; emit activeVehicleChanged(vehicle); }
signals:
    void activeVehicleChanged(Vehicle* vehicle);
private:
    QPointer<Vehicle> _active;
};
class MAVLinkProtocol : public QObject {
    Q_OBJECT
public:
    static MAVLinkProtocol* instance() { static MAVLinkProtocol protocol; return &protocol; }
    int getSystemId() const { return 243; }
    static int getComponentId() { return 190; }
signals:
    void messageReceived(LinkInterface* link, const mavlink_message_t& message);
};
