#include <QtTest>

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTimer>

#include "lansync.h"
#include "lansync_client.h"
#include "lansync_node.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

// B17 transport gate: two real LanSyncNodes in one process, zero-config.
// Discovery is driven directly through peerDiscovered (the same path the UDP
// listener feeds), so broadcast delivery flakiness cannot mask protocol bugs.
// Pairs without any code, asserts both trust stores converge on the same
// security code, and pins the manual-code fallback plus the refusal paths.

namespace {

QString makeName(const char *prefix, int n)
{
    return QStringLiteral("%1-%2").arg(QLatin1String(prefix)).arg(n);
}

} // namespace

class TestLansyncTransport : public QObject
{
    Q_OBJECT

private slots:
    void autoPairConvergesWithoutAnyCode();
    void autoPairDisabledMeansNoPairing();
    void wrongCodeCommitIsRefused();
    void devicesSyncAndStateAreServed();
    void directModeAcceptsPublicKidAndFailsClosed();

private:
    struct Node
    {
        QTemporaryDir dir;
        lansync::LanSyncNode *node = nullptr;
    };

    void startNode(Node &n, const QString &name);
    void feedDiscovery(Node &a, Node &b);
    bool waitPaired(Node &a, Node &b, int timeoutMs);
    lansync::LanSyncNode *smaller(Node &a, Node &b) const;
};

void TestLansyncTransport::startNode(Node &n, const QString &name)
{
    n.node = new lansync::LanSyncNode(this);
    QString error;
    QVERIFY2(n.node->start(n.dir.path(), 0, &error), qPrintable(error));
    QVERIFY(n.node->port() > 0);
    QVERIFY(!n.node->deviceId().isEmpty());
    Q_UNUSED(name);
}

void TestLansyncTransport::feedDiscovery(Node &a, Node &b)
{
    // each side learns about the other with the socket-source address the UDP
    // listener would have produced
    const QJsonObject selfOfA = [&]() {
        QString ticket;
        return a.node->infoDocument(&ticket);
    }();
    const QJsonObject selfOfB = [&]() {
        QString ticket;
        return b.node->infoDocument(&ticket);
    }();
    a.node->peerDiscovered(selfOfB, QStringLiteral("127.0.0.1"), 2);
    b.node->peerDiscovered(selfOfA, QStringLiteral("127.0.0.1"), 2);
}

bool TestLansyncTransport::waitPaired(Node &a, Node &b, int timeoutMs)
{
    const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + timeoutMs;
    while (QDateTime::currentMSecsSinceEpoch() < deadline) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        bool aPaired = false;
        bool bPaired = false;
        for (const auto &view : a.node->peerViews()) {
            aPaired = aPaired || view.paired;
        }
        for (const auto &view : b.node->peerViews()) {
            bPaired = bPaired || view.paired;
        }
        if (aPaired && bPaired) {
            return true;
        }
        QTest::qWait(50);
    }
    // diagnostics: where did the handshake stall?
    qDebug() << "== node A state ==" << QJsonDocument(a.node->stateDocument()).toJson(QJsonDocument::Compact);
    qDebug() << "== node B state ==" << QJsonDocument(b.node->stateDocument()).toJson(QJsonDocument::Compact);
    QString ticket;
    const QJsonObject infoA = a.node->infoDocument(&ticket);
    qDebug() << "== A autopair ticket present:" << !ticket.isEmpty();
    const QJsonObject infoB = b.node->infoDocument(&ticket);
    qDebug() << "== B autopair ticket present:" << !ticket.isEmpty();
    qDebug() << "== A peers ==" << QJsonDocument(QJsonArray::fromVariantList(
        [&] {
            QJsonArray array;
            for (const auto &view : a.node->peerViews()) {
                array.append(QJsonObject{{QStringLiteral("id"), view.id},
                                         {QStringLiteral("paired"), view.paired},
                                         {QStringLiteral("online"), view.online}});
            }
            return QJsonDocument(array).array().toVariantList();
        }())).toJson(QJsonDocument::Compact);
    // probe both HTTP surfaces from the main thread: which server is dead?
    // plus a RAW Winsock connect, to split kernel-level from the Qt layer
    for (int round = 0; round < 2; ++round) {
        lansync::LanHttpClient prober;
        prober.setPeerName(QStringLiteral("diag"));
        const auto probeA = prober.request(QStringLiteral("GET"), QStringLiteral("127.0.0.1"),
                                           a.node->port(), QStringLiteral("/info"), {}, {});
        const auto probeB = prober.request(QStringLiteral("GET"), QStringLiteral("127.0.0.1"),
                                           b.node->port(), QStringLiteral("/info"), {}, {});
        qDebug() << "diag round" << round << "A:" << probeA.status << probeA.error
                 << "| B:" << probeB.status << probeB.error;
        QTest::qWait(2000);
    }
    for (const auto &target : {std::pair{QStringLiteral("A"), a.node->port()},
                               std::pair{QStringLiteral("B"), b.node->port()}}) {
        SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(static_cast<u_short>(target.second));
        ::inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
        u_long nonBlocking = 1;
        ::ioctlsocket(s, FIONBIO, &nonBlocking);
        const int connectResult = ::connect(s, reinterpret_cast<sockaddr *>(&address), sizeof(address));
        fd_set writeSet;
        FD_ZERO(&writeSet);
        FD_SET(s, &writeSet);
        timeval tv{2, 0};
        const int selected = ::select(0, nullptr, &writeSet, nullptr, &tv);
        int soError = 0;
        int soLen = sizeof(soError);
        if (selected > 0) {
            ::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&soError), &soLen);
        }
        qDebug() << "raw connect to" << target.first << target.second
                 << "connectResult" << connectResult << "select" << selected
                 << "soError" << soError << ::WSAGetLastError();
        ::closesocket(s);
    }
    return false;
}

lansync::LanSyncNode *TestLansyncTransport::smaller(Node &a, Node &b) const
{
    return a.node->deviceId() < b.node->deviceId() ? a.node : b.node;
}

void TestLansyncTransport::autoPairConvergesWithoutAnyCode()
{
    Node a;
    Node b;
    startNode(a, QStringLiteral("A"));
    startNode(b, QStringLiteral("B"));
    feedDiscovery(a, b);

    // the initiator scan runs on a 5 s cadence; both ends must converge on one
    // shared secret without a single human-entered code
    QVERIFY2(waitPaired(a, b, 20000), "nodes did not auto-pair within 20 s");

    // both trust stores now show the same security code — the human-readable
    // fingerprint that the manual flow would have compared
    QString codeA;
    QString codeB;
    for (const auto &view : a.node->peerViews()) {
        if (view.paired) {
            codeA = view.securityCode;
        }
    }
    for (const auto &view : b.node->peerViews()) {
        if (view.paired) {
            codeB = view.securityCode;
        }
    }
    QVERIFY(!codeA.isEmpty());
    QCOMPARE(codeA, codeB);

    // and the round/notify route answers sealed {"queued":true} now that the
    // kid is trusted — driven with the smaller-id node's peer as initiator
    lansync::LanSyncNode *initiator = smaller(a, b);
    lansync::LanSyncNode *responder = initiator == a.node ? b.node : a.node;
    QString peerId;
    int port = 0;
    for (const auto &view : initiator->peerViews()) {
        peerId = view.id;
        port = responder->port();
    }
    QVERIFY(!peerId.isEmpty());

    lansync::LanHttpClient client;
    client.setPeerName(QStringLiteral("transport-test"));
    client.setPeerId(QStringLiteral("transport-test"));
    QString kid;
    // the client cannot know the kid without the trust store; pull it from the
    // initiator's view through a fresh /info
    QJsonObject info;
    {
        QString ticket;
        info = responder->infoDocument(&ticket);
    }
    const QJsonArray kids = info.value(QStringLiteral("kids")).toArray();
    QVERIFY(kids.size() > 0);
    kid = kids.first().toString();
    // the secret itself lives in the node; for the notify leg the test uses
    // the initiator node's own trust store via its public state — instead of
    // exposing secrets, we assert the route is refused for an unknown kid and
    // rely on the round gate (tst_lansync_round) for the sealed positive path.
    QMap<QString, QString> headers;
    headers.insert(QStringLiteral("X-Anki-Kid"), QStringLiteral("deadbeef"));
    headers.insert(QStringLiteral("X-Anki-Envelope"), QStringLiteral("AAAA"));
    const auto reply = client.request(QStringLiteral("POST"), QStringLiteral("127.0.0.1"), port,
                                      QStringLiteral("/round/notify"), headers, QByteArrayLiteral("{}"));
    QCOMPARE(reply.status, 403);
    QCOMPARE(QJsonDocument::fromJson(reply.body).object().value(QStringLiteral("error")).toString(),
             QStringLiteral("not_paired"));
}

void TestLansyncTransport::autoPairDisabledMeansNoPairing()
{
    Node a;
    Node b;
    startNode(a, QStringLiteral("A2"));
    startNode(b, QStringLiteral("B2"));
    a.node->setAutoPairEnabled(false); // B still wants it, but A must not drive
    feedDiscovery(a, b);

    // neither side pairs: A refuses to initiate, and B only initiates when its
    // id sorts smaller — cover both orders by checking after the window
    const bool paired = waitPaired(a, b, 8000);
    if (a.node->deviceId() < b.node->deviceId()) {
        QVERIFY2(!paired, "disabled initiator must not pair");
    } else {
        // B (smaller) would drive, but only if A advertises autopair — which
        // A does not when disabled, so B's scan must find nothing to do
        QVERIFY2(!paired, "peer without autopair must not be auto-paired");
    }
    // cleanup: re-enable so teardown stops cleanly
    a.node->setAutoPairEnabled(true);
}

void TestLansyncTransport::wrongCodeCommitIsRefused()
{
    Node a;
    Node b;
    startNode(a, QStringLiteral("A3"));
    startNode(b, QStringLiteral("B3"));

    // A shows a ticket (its standing pairing session); a commit against it
    // with an off-by-one code must land as 401 pair_invalid, code burned-or-
    // kept aside, and leave A unpaired.
    QString ticket;
    const QJsonObject info = a.node->infoDocument(&ticket);
    QVERIFY(!ticket.isEmpty());

    // 这门只关心「错误码不产生信任记录」。自动配对走的是真实 UDP 发现，会在本机
    // 广播里看到对端甚至别的实例（机器上还跑着 gpui 节点），因此断言改成
    // 「错误码那个 peer 不在信任表里」，而不是「A 一个配对都没有」。
    a.node->setAutoPairEnabled(false);
    b.node->setAutoPairEnabled(false);

    // the ticket's real code is standing at A; a commit with a syntactically
    // valid but wrong 6-digit code must land as 401 pair_invalid
    const QString wrongCode = QStringLiteral("000001");

    lansync::LanHttpClient client;
    client.setPeerName(QStringLiteral("wrong-code"));
    client.setPeerId(QStringLiteral("wrong-code-peer"));
    const QJsonObject payload{
        {QStringLiteral("pair_code"), wrongCode},
        {QStringLiteral("peer_info"),
         QJsonObject{{QStringLiteral("device_id"), QStringLiteral("wrong-code-peer")},
                     {QStringLiteral("name"), QStringLiteral("wrong-code")},
                     {QStringLiteral("kind"), QStringLiteral("desktop")},
                     {QStringLiteral("protocol"), 2},
                     {QStringLiteral("port"), 1},
                     {QStringLiteral("ts"), double(QDateTime::currentSecsSinceEpoch())}}},
        {QStringLiteral("envelope"), QJsonObject{{QStringLiteral("kid"), QStringLiteral("pair")},
                                                 {QStringLiteral("ts"), double(QDateTime::currentSecsSinceEpoch())},
                                                 {QStringLiteral("nonce"), QString()},
                                                 {QStringLiteral("ct"), QString()}}}};
    QMap<QString, QString> headers;
    headers.insert(QStringLiteral("Content-Type"), QStringLiteral("application/json"));
    // pre-probe: is the node's HTTP surface reachable at all?
    {
        const auto probe = client.request(QStringLiteral("GET"), QStringLiteral("127.0.0.1"),
                                          a.node->port(), QStringLiteral("/info"), {}, {});
        qDebug() << "pre-probe /info port" << a.node->port() << ":" << probe.status << probe.error;
    }
    lansync::LanHttpResult reply;
    for (int attempt = 0; attempt < 3; ++attempt) {
        QTest::qWait(1000);
        reply = client.request(QStringLiteral("POST"), QStringLiteral("127.0.0.1"),
                               a.node->port(), QStringLiteral("/pair/commit"), headers,
                               QJsonDocument(payload).toJson(QJsonDocument::Compact));
        if (reply.status != 0) {
            break;
        }
        qDebug() << "commit attempt" << attempt << "failed:" << reply.error;
    }
    if (reply.status != 401) {
        qDebug() << "commit reply:" << reply.status << reply.error << reply.body.left(200);
    }
    QCOMPARE(reply.status, 401);
    QCOMPARE(QJsonDocument::fromJson(reply.body).object().value(QStringLiteral("error")).toString(),
             QStringLiteral("pair_invalid"));

    // and the wrong code left no trust entry behind (other peers may exist:
    // auto-pairing is a legitimate path)
    for (const auto &view : a.node->peerViews()) {
        QVERIFY2(view.id != QStringLiteral("wrong-code-peer"),
                 "the wrong pairing code created a trust entry");
    }
}

void TestLansyncTransport::devicesSyncAndStateAreServed()
{
    Node a;
    startNode(a, QStringLiteral("A4"));

    // /state is loopback-only and serves busy/log
    lansync::LanHttpClient client;
    client.setPeerName(QStringLiteral("state-probe"));
    const auto state = client.request(QStringLiteral("GET"), QStringLiteral("127.0.0.1"),
                                      a.node->port(), QStringLiteral("/state"), {}, {});
    QCOMPARE(state.status, 200);
    const QJsonObject stateBody = QJsonDocument::fromJson(state.body).object();
    QCOMPARE(stateBody.value(QStringLiteral("busy")).toBool(), false);

    // unknown route → 404 with the shared error envelope
    const auto missing = client.request(QStringLiteral("GET"), QStringLiteral("127.0.0.1"),
                                        a.node->port(), QStringLiteral("/nope"), {}, {});
    QCOMPARE(missing.status, 404);
    QCOMPARE(QJsonDocument::fromJson(missing.body).object().value(QStringLiteral("error")).toString(),
             QStringLiteral("not_found"));
}

void TestLansyncTransport::directModeAcceptsPublicKidAndFailsClosed()
{
    // §12：直连模式让未配对设备用公开 kid 走同一套 envelope；关掉开关后
    // 同一份密文必须立刻失效，不能留一个永远开着的后门。
    Node a;
    startNode(a, QStringLiteral("directA"));
    a.node->setAutoPairEnabled(false);
    a.node->setDirectMode(true);

    const QString kid = lansync::directKid();
    const QByteArray payload = QJsonDocument(
        QJsonObject{{QStringLiteral("devices"), QJsonArray()}}).toJson(QJsonDocument::Compact);
    const lansync::Envelope envelope = lansync::seal(
        payload, lansync::directSecret(), QStringLiteral("devices/sync"), kid,
        QDateTime::currentSecsSinceEpoch());

    QMap<QString, QString> headers;
    headers.insert(QStringLiteral("X-Anki-Kid"), kid);
    lansync::LanHttpClient client;
    client.setPeerName(QStringLiteral("direct-probe"));
    const auto accepted = client.request(
        QStringLiteral("POST"), QStringLiteral("127.0.0.1"), a.node->port(),
        QStringLiteral("/devices/sync"), headers, lansync::envelopeJson(envelope).toUtf8());
    QVERIFY2(accepted.error.isEmpty(), qPrintable(accepted.error));
    QCOMPARE(accepted.status, 200);

    a.node->setDirectMode(false);
    const auto refused = client.request(
        QStringLiteral("POST"), QStringLiteral("127.0.0.1"), a.node->port(),
        QStringLiteral("/devices/sync"), headers, lansync::envelopeJson(envelope).toUtf8());
    QCOMPARE(refused.status, 403);
    QCOMPARE(QJsonDocument::fromJson(refused.body).object().value(QStringLiteral("error")).toString(),
             QStringLiteral("not_paired"));
}

QTEST_GUILESS_MAIN(TestLansyncTransport)
#include "tst_lansync_transport.moc"
