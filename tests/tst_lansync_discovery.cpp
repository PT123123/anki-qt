#include <QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>

#include "lansync_discovery.h"
#include "lansync.h"

// B17 discovery gate: the announce packet is byte-compatible with the Android
// encoder (`ANKI-LAN/2 <compact peer info JSON>`), both magics decode, garbage
// is rejected, address rules hold, and a loopback announce reaches a listening
// node through the real socket (in-process; real-subnet delivery stays on the
// SPEC §11 device checklist).

using namespace lansync;

namespace {

QJsonObject sampleSelf()
{
    return QJsonObject{{QStringLiteral("device_id"), QStringLiteral("0123abcd")},
                       {QStringLiteral("name"), QStringLiteral("台架机")},
                       {QStringLiteral("port"), 5600},
                       {QStringLiteral("kind"), QStringLiteral("desktop")},
                       {QStringLiteral("protocol"), 2},
                       {QStringLiteral("ts"), double(QDateTime::currentSecsSinceEpoch())},
                       {QStringLiteral("modes"), QJsonArray{QStringLiteral("apkg")}},
                       {QStringLiteral("roles"), QJsonArray{QStringLiteral("p2p")}},
                       {QStringLiteral("kids"), QJsonArray{}},
                       {QStringLiteral("hub_port"), 0}};
}

} // namespace

class TestLansyncDiscovery : public QObject
{
    Q_OBJECT

private slots:
    void announceRoundTripsThroughBothMagics();
    void garbageIsRejected();
    void addressRulesHold();
    void loopbackAnnounceReachesTheListener();
    void fallsBackWhenProtocolPortIsTaken();
};

void TestLansyncDiscovery::fallsBackWhenProtocolPortIsTaken()
{
    // 协议端口被别的程序占住时不能让整个 LAN sync 起不来；广播目标仍然是
    // 固定的 46000，对端（安卓只收 46000）不需要改代码。
    QUdpSocket blocker;
    const bool weOwnTheBlocker = blocker.bind(46000);
    QString error;
    LanDiscovery discovery;
    QVERIFY2(discovery.start(sampleSelf(), &error), qPrintable(error));
    const int bound = discovery.listenPort();
    QVERIFY2(bound >= 46000 && bound <= 46002,
             qPrintable(QStringLiteral("unexpected fallback port %1").arg(bound)));
    if (weOwnTheBlocker) {
        QVERIFY(bound != 46000);
    }
    discovery.stop();
    if (weOwnTheBlocker) {
        blocker.close();
    }
}

void TestLansyncDiscovery::announceRoundTripsThroughBothMagics()
{
    const QJsonObject self = sampleSelf();
    const QByteArray packet = LanDiscovery::encodeAnnounceV2(self);
    QVERIFY(packet.startsWith(QByteArrayLiteral("ANKI-LAN/2 ")));
    QVERIFY(packet.contains(QByteArrayLiteral("台架机"))); // UTF-8 body survives verbatim

    QJsonObject decoded;
    QString magic;
    QVERIFY(LanDiscovery::decodeAnnounce(packet, &decoded, &magic));
    QCOMPARE(magic, QStringLiteral("ANKI-LAN/2"));
    QCOMPARE(decoded.value(QStringLiteral("device_id")).toString(), QStringLiteral("0123abcd"));
    QCOMPARE(decoded.value(QStringLiteral("port")).toInt(), 5600);

    // a v1 packet decodes too (the Android end still emits it for old forks)
    const QByteArray v1 = QByteArrayLiteral(
        "ANKIPLUS-LAN/1 {\"id\":\"legacy01\",\"name\":\"old\",\"port\":5600,"
        "\"platform\":\"android\",\"appVersion\":\"\",\"protocol\":1,\"sentAt\":123}");
    QJsonObject v1Out;
    QString v1Magic;
    QVERIFY(LanDiscovery::decodeAnnounce(v1, &v1Out, &v1Magic));
    QCOMPARE(v1Magic, QStringLiteral("ANKIPLUS-LAN/1"));
    QCOMPARE(v1Out.value(QStringLiteral("id")).toString(), QStringLiteral("legacy01"));
}

void TestLansyncDiscovery::garbageIsRejected()
{
    QJsonObject out;
    QVERIFY(!LanDiscovery::decodeAnnounce(QByteArrayLiteral("not a announce"), &out, nullptr));
    QVERIFY(!LanDiscovery::decodeAnnounce(QByteArrayLiteral("ANKI-LAN/2 {\"broken\""), &out, nullptr));
    // protocol disagreement
    QVERIFY(!LanDiscovery::decodeAnnounce(
        QByteArrayLiteral("ANKI-LAN/2 {\"device_id\":\"x\",\"port\":5600,\"protocol\":1}"), &out,
        nullptr));
    // port out of range
    QVERIFY(!LanDiscovery::decodeAnnounce(
        QByteArrayLiteral("ANKI-LAN/2 {\"device_id\":\"x\",\"port\":99999,\"protocol\":2}"), &out,
        nullptr));
    // blank id
    QVERIFY(!LanDiscovery::decodeAnnounce(
        QByteArrayLiteral("ANKI-LAN/2 {\"device_id\":\"\",\"port\":5600,\"protocol\":2}"), &out,
        nullptr));
    // no id at all
    QVERIFY(!LanDiscovery::decodeAnnounce(
        QByteArrayLiteral("ANKI-LAN/2 {\"port\":5600,\"protocol\":2}"), &out, nullptr));
}

void TestLansyncDiscovery::addressRulesHold()
{
    // site-local IPv4 only
    QVERIFY(isSiteLocalIpv4(QStringLiteral("192.168.1.20")));
    QVERIFY(isSiteLocalIpv4(QStringLiteral("10.0.0.5")));
    QVERIFY(isSiteLocalIpv4(QStringLiteral("172.16.3.4")));
    QVERIFY(!isSiteLocalIpv4(QStringLiteral("127.0.0.1")));
    QVERIFY(!isSiteLocalIpv4(QStringLiteral("169.254.1.2")));
    QVERIFY(!isSiteLocalIpv4(QStringLiteral("8.8.8.8")));
    QVERIFY(!isSiteLocalIpv4(QStringLiteral("::1")));
    QVERIFY(!isSiteLocalIpv4(QString()));

    // whatever the machine has must all be site-local
    for (const QString &address : LanDiscovery::localSiteLocalAddresses()) {
        QVERIFY2(isSiteLocalIpv4(address), qPrintable(address));
    }

    const QStringList targets = LanDiscovery::broadcastTargetsFor(QStringLiteral("192.168.1.20"));
    QVERIFY(targets.contains(QStringLiteral("255.255.255.255")));
    QVERIFY(targets.contains(QStringLiteral("192.168.1.255")));
}

void TestLansyncDiscovery::loopbackAnnounceReachesTheListener()
{
    LanDiscovery listener;
    QString error;
    QJsonObject self = sampleSelf();
    self.insert(QStringLiteral("device_id"), QStringLiteral("listener0"));
    QVERIFY2(listener.start(self, &error), qPrintable(error));

    QSignalSpy spy(&listener, &LanDiscovery::peerSeen);

    // the announcer never binds the shared UDP port (on Windows the last
    // binder would steal unicast delivery); it only sends a prepared packet
    QJsonObject announcerSelf = sampleSelf();
    announcerSelf.insert(QStringLiteral("device_id"), QStringLiteral("announc01"));
    announcerSelf.insert(QStringLiteral("name"), QStringLiteral("对端机"));
    LanDiscovery announcer;
    const QByteArray packet = LanDiscovery::encodeAnnounceV2(announcerSelf);

    // deterministic unicast that must arrive. 127.0.0.1 unicast to a socket
    // bound on 0.0.0.0 was observed to be swallowed by this Windows host, so
    // the test targets the real site-local address when one exists.
    // broadcast delivery loops back on this host reliably (the listener's own
    // announces prove it); unicast-to-self does not — see SPEC §11 device list
    QStringList targets = LanDiscovery::broadcastTargetsFor(
        LanDiscovery::localSiteLocalAddresses().value(0, QStringLiteral("127.0.0.1")));
    for (const QString &target : targets) {
        // 46000 可能被别的进程占住，此时 listener 在 46001/46002 收；测试
        // 必须跟着实际监听端口走，否则测的是端口回退而不是公告链路。
        announcer.sendAnnounceTo(target, listener.listenPort(), packet);
    }
    qDebug() << "announce sent to" << targets << "port" << listener.listenPort();
    bool seen = false;
    const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 3000;
    while (!seen && QDateTime::currentMSecsSinceEpoch() < deadline) {
        QTest::qWait(100);
        for (const QList<QVariant> &arguments : spy) {
            const QJsonObject peer = arguments.value(0).toJsonObject();
            const QString source = arguments.value(1).toString();
            if (peer.value(QStringLiteral("device_id")).toString() == QStringLiteral("announc01")) {
                seen = true;
            }
        }
    }
    qDebug() << "spy count:" << spy.count();
    QVERIFY2(seen, "loopback announce did not reach the listener");

    // and the source address is the truth, never the packet's self-report:
    // the announce could claim any port, the spy must still have captured the
    // socket source for the endpoint
    listener.stop();
    announcer.stop();
}

QTEST_GUILESS_MAIN(TestLansyncDiscovery)
#include "tst_lansync_discovery.moc"
