#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QVector>
#include <cstdint>
#include <memory>

// An in-memory transport: these tests never open a socket.
class LinkInterface : public QObject
{
    Q_OBJECT
public:
    bool isConnected() const { return connected; }
    bool isLogReplay() const { return logReplay; }
    bool mavlinkChannelIsSet() const { return channelSet; }
    uint8_t mavlinkChannel() const { return channel; }
    void writeBytesThreadSafe(const char *bytes, int length) { writes.append(QByteArray(bytes, length)); }
    void drop() { connected = false; emit disconnected(); }

    bool connected = true;
    bool logReplay = false;
    bool channelSet = true;
    uint8_t channel = 0;
    QVector<QByteArray> writes;
signals:
    void disconnected();
};

using SharedLinkInterfacePtr = std::shared_ptr<LinkInterface>;
