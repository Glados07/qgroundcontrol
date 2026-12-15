#include "UDPLink.h"

#include <QtNetwork/QNetworkDatagram>
#include <QtNetwork/QUdpSocket>
#include <QtTest/QtTest>

class TestUDPLink : public UDPLink
{
public:
    using UDPLink::UDPLink;
    bool start() { return _connect(); }
};

class UDPFixedPeerTest : public QObject
{
    Q_OBJECT
private slots:
    void fixedPeerRejectsOtherSourcesAndDoesNotFanOut();
    void ordinaryUdpStillLearnsPeers();
    void failedBindCanCompleteDisconnectOnce();
    void queuedWritePrecedesDisconnect();
};

void UDPFixedPeerTest::fixedPeerRejectsOtherSourcesAndDoesNotFanOut()
{
    QUdpSocket peer, stranger;
    QVERIFY(peer.bind(QHostAddress(QHostAddress::LocalHost), 0));
    QVERIFY(stranger.bind(QHostAddress(QHostAddress::LocalHost), 0));
    UDPConfiguration config(QStringLiteral("fixed-peer-test"));
    config.setLocalPort(0);
    config.addHost(QStringLiteral("127.0.0.1"), peer.localPort());
    config.setProperty("customFixedPeer", true);
    UDPWorker worker(&config);
    QSignalSpy received(&worker, &UDPWorker::dataReceived);
    worker.setupSocket();
    worker.connectLink();
    QVERIFY(worker.isConnected());
    const auto receiver = worker.findChild<QUdpSocket*>();
    QVERIFY(receiver);
    QVERIFY(receiver->localPort());
    QCOMPARE(stranger.writeDatagram("wrong-peer", QHostAddress::LocalHost, receiver->localPort()), qint64(10));
    QTest::qWait(30);
    QVERIFY(received.isEmpty());
    QCOMPARE(peer.writeDatagram("accepted", QHostAddress::LocalHost, receiver->localPort()), qint64(8));
    QTRY_COMPARE(received.size(), 1);
    QCOMPARE(received.first().first().toByteArray(), QByteArray("accepted"));
    worker.writeData("one-reply");
    QTRY_VERIFY(peer.hasPendingDatagrams());
    QCOMPARE(peer.receiveDatagram().data(), QByteArray("one-reply"));
    QTest::qWait(30);
    QVERIFY(!stranger.hasPendingDatagrams());
    QVERIFY(!peer.hasPendingDatagrams());
    worker.disconnectLink();
}

void UDPFixedPeerTest::ordinaryUdpStillLearnsPeers()
{
    QUdpSocket peer;
    QVERIFY(peer.bind(QHostAddress(QHostAddress::LocalHost), 0));
    UDPConfiguration config(QStringLiteral("ordinary-udp-test"));
    config.setLocalPort(0);
    UDPWorker worker(&config);
    QSignalSpy received(&worker, &UDPWorker::dataReceived);
    worker.setupSocket(); worker.connectLink();
    const auto receiver = worker.findChild<QUdpSocket*>();
    QVERIFY(receiver && worker.isConnected());
    QCOMPARE(peer.writeDatagram("discover", QHostAddress::LocalHost, receiver->localPort()), qint64(8));
    QTRY_COMPARE(received.size(), 1);
    worker.writeData("reply");
    QTRY_VERIFY(peer.hasPendingDatagrams());
    QCOMPARE(peer.receiveDatagram().data(), QByteArray("reply"));
    worker.disconnectLink();
}

void UDPFixedPeerTest::failedBindCanCompleteDisconnectOnce()
{
    QUdpSocket occupied;
    QVERIFY(occupied.bind(QHostAddress::AnyIPv4, 0, QUdpSocket::DontShareAddress));
    UDPConfiguration config(QStringLiteral("occupied-port-test"));
    config.setLocalPort(occupied.localPort());
    config.setProperty("customFixedPeer", true);
    UDPWorker worker(&config);
    QSignalSpy errors(&worker, &UDPWorker::errorOccurred);
    QSignalSpy disconnected(&worker, &UDPWorker::disconnected);
    worker.setupSocket(); worker.connectLink();
    QVERIFY(!worker.isConnected());
    QVERIFY(!errors.isEmpty());
    worker.disconnectLink();
    QCOMPARE(disconnected.size(), 1);
    worker.disconnectLink();
    QCOMPARE(disconnected.size(), 1);
}

void UDPFixedPeerTest::queuedWritePrecedesDisconnect()
{
    QUdpSocket peer;
    QVERIFY(peer.bind(QHostAddress(QHostAddress::LocalHost), 0));
    auto udp = std::make_shared<UDPConfiguration>(QStringLiteral("write-order-test"));
    udp->addHost(QStringLiteral("127.0.0.1"), peer.localPort());
    udp->setProperty("customFixedPeer", true);
    SharedLinkConfigurationPtr config = udp;
    TestUDPLink link(config);
    QSignalSpy connected(&link, &LinkInterface::connected);
    QSignalSpy disconnected(&link, &LinkInterface::disconnected);
    QVERIFY(link.start());
    QTRY_COMPARE(connected.size(), 1);
    QVERIFY(!link.property("customDisconnectRequested").toBool());
    link.writeBytesThreadSafe("release", 7);
    link.disconnect();
    QVERIFY(link.property("customDisconnectRequested").toBool());
    QTRY_VERIFY(peer.hasPendingDatagrams());
    QCOMPARE(peer.receiveDatagram().data(), QByteArray("release"));
    QTRY_VERIFY(!disconnected.isEmpty());
}

QTEST_GUILESS_MAIN(UDPFixedPeerTest)
#include "UDPFixedPeerTest.moc"
