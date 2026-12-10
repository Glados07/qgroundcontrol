// Lightweight definitions of the native base classes. The UDP configuration,
// sockets, worker thread, fixed-peer filter and write queue are production code.
#include "LinkConfiguration.h"
#include "LinkInterface.h"

LinkConfiguration::LinkConfiguration(const QString &name, QObject *parent) : QObject(parent), _name(name) {}
LinkConfiguration::LinkConfiguration(const LinkConfiguration *source, QObject *parent) : QObject(parent)
{
    _name = source->_name;
    _autoConnect = source->_autoConnect;
}
LinkConfiguration::~LinkConfiguration() = default;
void LinkConfiguration::copyFrom(const LinkConfiguration *source)
{
    _name = source->_name;
    _autoConnect = source->_autoConnect;
}
void LinkConfiguration::setName(const QString &name) { _name = name; emit nameChanged(name); }
void LinkConfiguration::setDynamic(bool value) { _dynamic = value; emit dynamicChanged(); }
void LinkConfiguration::setAutoConnect(bool value) { _autoConnect = value; emit autoConnectChanged(); }
void LinkConfiguration::setHighLatency(bool value) { _highLatency = value; emit highLatencyChanged(); }
void LinkConfiguration::setLink(const std::shared_ptr<LinkInterface> link) { _link = link; emit linkChanged(); }

LinkInterface::LinkInterface(SharedLinkConfigurationPtr &config, QObject *parent) : QObject(parent), _config(config) {}
LinkInterface::~LinkInterface() = default;
bool LinkInterface::_allocateMavlinkChannel() { return true; }
void LinkInterface::_freeMavlinkChannel() {}
void LinkInterface::writeBytesThreadSafe(const char *bytes, int length)
{
    // Same auto-connection dispatch as native LinkInterface::writeBytesThreadSafe.
    QMetaObject::invokeMethod(this, "_writeBytes", Qt::AutoConnection, Q_ARG(QByteArray, QByteArray(bytes, length)));
}
