// 配对会话编排（SPEC-v2 §4.1）的门：出码 → 双端 commit → 两根互信表落在同一个共享密钥上。
// 全程离屏、全程 QTemporaryDir；对端由**同一份 C++ 代码的另一侧 API** 扮演（makeCommit /
// finishCommit），只证明本端两半接得起来，不冒充与桌面/安卓的互操作——字节互操作归 `lansync` 门。
//
// 最要紧的一条不是「能配上」，而是 §4.1 的一次性边界：码一匹配就烧，**然后**才解包裹。
// 所以 `controlCommitBurnsTheCodeBeforeUnwrap` 先递一个密码文不可解的 commit，再拿同一个码
// 递正确报文，必须得到 `pair_consumed` 而不是再次解包。

#include <QtTest>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "lansync_paircodes.h"
#include "lansync_pairing.h"
#include "lansync_store.h"

using lansync::Device;
using lansync::PairBeginResult;
using lansync::PairCodeBook;
using lansync::PairCommitResult;
using lansync::PairingSession;
using lansync::PeerInfo;
using lansync::TrustStore;

class TestLanSyncPairing : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;

    QString path(const QString &tag, const QString &name) const
    {
        return m_dir.filePath(tag + QLatin1Char('/') + name);
    }

    static PeerInfo makeInfo(const QString &deviceId, const QString &name, const QString &kind)
    {
        PeerInfo info;
        info.deviceId = deviceId;
        info.name = name;
        info.kind = kind;
        info.protocol = lansync::kProtocolVersion;
        info.modes = {QStringLiteral("apkg"), QStringLiteral("hub")};
        info.port = 5600;
        info.ts = 1000;
        return info;
    }

    static QByteArray contribution(quint8 seed)
    {
        QByteArray bytes(PairCodeBook::kContributionBytes, Qt::Uninitialized);
        for (int i = 0; i < bytes.size(); ++i) {
            bytes[i] = static_cast<char>(seed + i);
        }
        return bytes;
    }

    static QJsonObject parseJson(const char *json)
    {
        return QJsonDocument::fromJson(QByteArray(json)).object();
    }

    static QVector<Device> loadDevices(const QString &filePath)
    {
        TrustStore store(filePath);
        QVector<Device> rows;
        QString error;
        if (!store.load(&rows, &error)) {
            qWarning() << "load failed:" << error;
            return {};
        }
        return rows;
    }

    static void flipCiphertext(QJsonObject *message)
    {
        QJsonObject envelope = message->value(QStringLiteral("envelope")).toObject();
        QByteArray ciphertext = QByteArray::fromBase64(envelope.value(QStringLiteral("ct")).toString().toLatin1());
        ciphertext[0] = static_cast<char>(ciphertext.at(0) ^ 0x01);
        envelope.insert(QStringLiteral("ct"), QString::fromLatin1(ciphertext.toBase64()));
        message->insert(QStringLiteral("envelope"), envelope);
    }

    static QJsonObject responseBody(const PairCommitResult &result)
    {
        QJsonObject body;
        body.insert(QStringLiteral("peer_info"), result.peerInfo);
        body.insert(QStringLiteral("envelope"), result.envelope);
        body.insert(QStringLiteral("security_code"), result.securityCode);
        return body;
    }

private slots:
    void initTestCase()
    {
        QVERIFY2(m_dir.isValid(), qPrintable(m_dir.errorString()));
    }

    void peerInfoRoundTripsAndAcceptsV1Aliases()
    {
        QString error;
        const PeerInfo info = makeInfo(QStringLiteral("dev-a"), QStringLiteral("手机-π"), QStringLiteral("android"));
        const QString json = lansync::peerInfoJson(info);
        QVERIFY(json.contains(QStringLiteral("\"device_id\":\"dev-a\"")));
        QVERIFY2(json.contains(QStringLiteral("手机-π")), "中文设备名被转义了");

        PeerInfo back;
        QVERIFY2(lansync::parsePeerInfo(parseJson(json.toUtf8().constData()), &back, &error),
                 qPrintable(error));
        QCOMPARE(back.deviceId, info.deviceId);
        QCOMPARE(back.name, info.name);
        QCOMPARE(back.kind, info.kind);
        QCOMPARE(back.protocol, lansync::kProtocolVersion);
        QCOMPARE(back.modes, info.modes);
        QCOMPARE(back.port, 5600);
        QCOMPARE(back.ts, static_cast<qint64>(1000));

        // v1 的字段别名：`id` / `platform` / `sentAt`。
        QVERIFY2(lansync::parsePeerInfo(
                     parseJson(R"({"id":"old","platform":"android","sentAt":7,"appVersion":"x"})"),
                     &back, &error),
                 qPrintable(error));
        QCOMPARE(back.deviceId, QStringLiteral("old"));
        QCOMPARE(back.kind, QStringLiteral("android"));
        QCOMPARE(back.ts, static_cast<qint64>(7));

        // protocol < 2 的端只认 apkg：modes 收窄、roles/kids 清空。
        QVERIFY2(lansync::parsePeerInfo(
                     parseJson(R"({"device_id":"v1","protocol":1,"modes":["apkg","hub"],)"
                               R"("roles":["x"],"kids":["y"]})"),
                     &back, &error),
                 qPrintable(error));
        QCOMPARE(back.modes, QStringList { QStringLiteral("apkg") });
        QVERIFY(back.roles.isEmpty());
        QVERIFY(back.kids.isEmpty());

        const char *bad[] = {
            R"({"device_id":5})",
            R"({"device_id":"x","ts":"1000"})",
            R"({"device_id":"x","modes":"apkg"})",
            R"({"device_id":"x","protocol":2.5})",
            R"({"name":"noname"})",
            R"({"device_id":""})",
        };
        for (const char *payload : bad) {
            error.clear();
            QVERIFY2(!lansync::parsePeerInfo(parseJson(payload), &back, &error), payload);
            QCOMPARE(error, QStringLiteral("bad_peer_info"));
        }
    }

    void beginMintsAUsableCode()
    {
        const QString tag = QStringLiteral("begin");
        TrustStore trust(path(tag, QStringLiteral("trust.json")));
        PairCodeBook book(path(tag, QStringLiteral("pair_codes.json")));
        PairingSession session(makeInfo(QStringLiteral("dev-a"), QStringLiteral("电脑"), QStringLiteral("desktop")),
            &trust, &book);

        PairBeginResult result;
        QString error;
        QVERIFY2(session.begin(1000, &result, &error), qPrintable(error));
        QCOMPARE(result.pairCode.size(), PairCodeBook::kCodeDigits);
        for (const QChar ch : result.pairCode) {
            QVERIFY(ch >= QLatin1Char('0') && ch <= QLatin1Char('9'));
        }
        QCOMPARE(result.ttlSecs, PairCodeBook::kDefaultTtlSecs);
        QCOMPARE(result.expiresAt, static_cast<qint64>(1300));

        // 贡献值真的进了码本（32B），而不是只留在内存里。
        QByteArray stored;
        QVERIFY2(book.take(result.pairCode, 1000, &stored, &error), qPrintable(error));
        QCOMPARE(stored.size(), PairCodeBook::kContributionBytes);
    }

    void roundTripPairsBothSidesOnTheSameSecret()
    {
        const QString tagA = QStringLiteral("rt-a");
        const QString tagB = QStringLiteral("rt-b");
        TrustStore trustA(path(tagA, QStringLiteral("trust.json")));
        TrustStore trustB(path(tagB, QStringLiteral("trust.json")));
        PairCodeBook bookA(path(tagA, QStringLiteral("pair_codes.json")));
        PairCodeBook bookB(path(tagB, QStringLiteral("pair_codes.json")));
        PairingSession responder(
            makeInfo(QStringLiteral("dev-a"), QStringLiteral("电脑"), QStringLiteral("desktop")), &trustA, &bookA);
        PairingSession initiator(
            makeInfo(QStringLiteral("dev-b"), QStringLiteral("手机-π"), QStringLiteral("android")), &trustB, &bookB);

        QString error;
        PairBeginResult begin;
        QVERIFY2(responder.begin(1000, &begin, &error), qPrintable(error));

        const QByteArray mine = contribution(0x11);
        QJsonObject request;
        QVERIFY2(initiator.makeCommit(begin.pairCode, mine, 1000, &request, &error), qPrintable(error));
        QCOMPARE(request.value(QStringLiteral("pair_code")).toString(), begin.pairCode);
        QVERIFY(request.value(QStringLiteral("peer_info")).isObject());
        QVERIFY(request.value(QStringLiteral("envelope")).isObject());

        PairCommitResult response;
        QVERIFY2(responder.handleCommit(request, 1000, &response, &error), qPrintable(error));
        QCOMPARE(response.peerId, QStringLiteral("dev-b"));
        QCOMPARE(response.securityCode.size(), 4);

        PeerInfo peerSeen;
        QString securityA;
        QVERIFY2(initiator.finishCommit(begin.pairCode, mine, responseBody(response), 1000, &peerSeen,
                     &securityA, &error),
                 qPrintable(error));
        QCOMPARE(peerSeen.deviceId, QStringLiteral("dev-a"));
        // 两端各自算出的安全码必须相同——这是对中间人的唯一人工防线。
        QCOMPARE(securityA, response.securityCode);

        const QVector<Device> rowsA = loadDevices(path(tagA, QStringLiteral("trust.json")));
        const QVector<Device> rowsB = loadDevices(path(tagB, QStringLiteral("trust.json")));
        QCOMPARE(rowsA.size(), 1);
        QCOMPARE(rowsB.size(), 1);
        QCOMPARE(rowsA.first().peerId, QStringLiteral("dev-b"));
        QCOMPARE(rowsB.first().peerId, QStringLiteral("dev-a"));
        QVERIFY(rowsA.first().paired);
        QVERIFY(rowsB.first().paired);
        QCOMPARE(rowsA.first().kid, rowsB.first().kid);
        QCOMPARE(rowsA.first().securityCode, response.securityCode);
        QCOMPARE(rowsB.first().securityCode, response.securityCode);
        // 两根表落的是**同一个**共享密钥（不是各自随机的装饰值）。
        QCOMPARE(rowsA.first().secretHex, rowsB.first().secretHex);
        QCOMPARE(rowsA.first().secretHex.size(), 64);
        QCOMPARE(rowsA.first().addedVia, QStringLiteral("pair"));
        QCOMPARE(rowsB.first().addedVia, QStringLiteral("manual"));
        QCOMPARE(rowsA.first().endpoints.size(), 0); // 传输层才知道对端地址
    }

    // control：§4.1「码一匹配就烧，然后再解包裹」。解包失败之后，同一个码必须已经作废。
    void controlCommitBurnsTheCodeBeforeUnwrap()
    {
        const QString tag = QStringLiteral("burn");
        TrustStore trust(path(tag, QStringLiteral("trust.json")));
        PairCodeBook book(path(tag, QStringLiteral("pair_codes.json")));
        TrustStore unusedTrust(path(QStringLiteral("burn-b"), QStringLiteral("trust.json")));
        PairCodeBook unusedBook(path(QStringLiteral("burn-b"), QStringLiteral("pair_codes.json")));
        PairingSession responder(
            makeInfo(QStringLiteral("dev-a"), QStringLiteral("电脑"), QStringLiteral("desktop")), &trust, &book);
        PairingSession initiator(
            makeInfo(QStringLiteral("dev-b"), QStringLiteral("手机"), QStringLiteral("android")), &unusedTrust,
            &unusedBook);

        QString error;
        PairBeginResult begin;
        QVERIFY2(responder.begin(1000, &begin, &error), qPrintable(error));

        QJsonObject tampered;
        QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x11), 1000, &tampered, &error),
                 qPrintable(error));
        flipCiphertext(&tampered);
        PairCommitResult response;
        QVERIFY(!responder.handleCommit(tampered, 1000, &response, &error));
        QCOMPARE(error, QStringLiteral("decrypt_failed"));

        // 码已烧：同一个码再来一个**正确**报文，答案是 409 而不是再解一次包裹。
        QJsonObject good;
        QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x22), 1000, &good, &error),
                 qPrintable(error));
        error.clear();
        QVERIFY(!responder.handleCommit(good, 1000, &response, &error));
        QCOMPARE(error, QStringLiteral("pair_consumed"));
        QCOMPARE(loadDevices(path(tag, QStringLiteral("trust.json"))).size(), 0);

        // 正腿：另一条新码能走通，证明上面的 pair_consumed 不是「配对通道根本不通」。
        PairBeginResult fresh;
        QVERIFY2(responder.begin(1000, &fresh, &error), qPrintable(error));
        QVERIFY2(initiator.makeCommit(fresh.pairCode, contribution(0x33), 1000, &good, &error),
                 qPrintable(error));
        QVERIFY2(responder.handleCommit(good, 1000, &response, &error), qPrintable(error));
        QCOMPARE(loadDevices(path(tag, QStringLiteral("trust.json"))).size(), 1);
    }

    void expiredCodeIsReportedAndNeverPaired()
    {
        const QString tag = QStringLiteral("expired");
        TrustStore trust(path(tag, QStringLiteral("trust.json")));
        PairCodeBook book(path(tag, QStringLiteral("pair_codes.json")));
        TrustStore unusedTrust(path(QStringLiteral("expired-b"), QStringLiteral("trust.json")));
        PairCodeBook unusedBook(path(QStringLiteral("expired-b"), QStringLiteral("pair_codes.json")));
        PairingSession responder(makeInfo(QStringLiteral("dev-a"), QStringLiteral("电脑"), QStringLiteral("desktop")),
            &trust, &book);
        PairingSession initiator(
            makeInfo(QStringLiteral("dev-b"), QStringLiteral("手机"), QStringLiteral("android")), &unusedTrust,
            &unusedBook);

        QString error;
        PairBeginResult begin;
        QVERIFY2(responder.begin(1000, &begin, &error), qPrintable(error));
        QJsonObject request;
        QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x11), 1301, &request, &error),
                 qPrintable(error));
        PairCommitResult response;
        QVERIFY(!responder.handleCommit(request, 1301, &response, &error));
        QCOMPARE(error, QStringLiteral("pair_expired"));
        QCOMPARE(loadDevices(path(tag, QStringLiteral("trust.json"))).size(), 0);

        // 过期行被删，再试同一个码改口 pair_invalid。
        QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x11), 1301, &request, &error),
                 qPrintable(error));
        error.clear();
        QVERIFY(!responder.handleCommit(request, 1301, &response, &error));
        QCOMPARE(error, QStringLiteral("pair_invalid"));
    }

    void peerInfoWithoutDeviceIdBurnsTheCode()
    {
        const QString tag = QStringLiteral("no-device-id");
        TrustStore trust(path(tag, QStringLiteral("trust.json")));
        PairCodeBook book(path(tag, QStringLiteral("pair_codes.json")));
        TrustStore unusedTrust(path(QStringLiteral("no-device-id-b"), QStringLiteral("trust.json")));
        PairCodeBook unusedBook(path(QStringLiteral("no-device-id-b"), QStringLiteral("pair_codes.json")));
        PairingSession responder(makeInfo(QStringLiteral("dev-a"), QStringLiteral("电脑"), QStringLiteral("desktop")),
            &trust, &book);
        PairingSession initiator(
            makeInfo(QStringLiteral("dev-b"), QStringLiteral("手机"), QStringLiteral("android")), &unusedTrust,
            &unusedBook);

        QString error;
        PairBeginResult begin;
        QVERIFY2(responder.begin(1000, &begin, &error), qPrintable(error));
        QJsonObject request;
        QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x11), 1000, &request, &error),
                 qPrintable(error));
        request.insert(QStringLiteral("peer_info"), parseJson(R"({"name":"x"})"));

        PairCommitResult response;
        QVERIFY(!responder.handleCommit(request, 1000, &response, &error));
        QCOMPARE(error, QStringLiteral("bad_peer_info"));
        QCOMPARE(loadDevices(path(tag, QStringLiteral("trust.json"))).size(), 0);

        // 顺序与桌面一致：take → unwrap → peer_info，所以坏 peer_info 也会把码烧掉。
        QJsonObject good;
        QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x22), 1000, &good, &error),
                 qPrintable(error));
        error.clear();
        QVERIFY(!responder.handleCommit(good, 1000, &response, &error));
        QCOMPARE(error, QStringLiteral("pair_consumed"));
    }

    void unknownCodeDoesNotBurnTheLiveOne()
    {
        const QString tag = QStringLiteral("unknown");
        TrustStore trust(path(tag, QStringLiteral("trust.json")));
        PairCodeBook book(path(tag, QStringLiteral("pair_codes.json")));
        TrustStore unusedTrust(path(QStringLiteral("unknown-b"), QStringLiteral("trust.json")));
        PairCodeBook unusedBook(path(QStringLiteral("unknown-b"), QStringLiteral("pair_codes.json")));
        PairingSession responder(makeInfo(QStringLiteral("dev-a"), QStringLiteral("电脑"), QStringLiteral("desktop")),
            &trust, &book);
        PairingSession initiator(
            makeInfo(QStringLiteral("dev-b"), QStringLiteral("手机"), QStringLiteral("android")), &unusedTrust,
            &unusedBook);

        QString error;
        PairBeginResult begin;
        QVERIFY2(responder.begin(1000, &begin, &error), qPrintable(error));

        QJsonObject wrong;
        QVERIFY2(initiator.makeCommit(QStringLiteral("000000"), contribution(0x11), 1000, &wrong, &error),
                 qPrintable(error));
        PairCommitResult response;
        QVERIFY(!responder.handleCommit(wrong, 1000, &response, &error));
        QCOMPARE(error, QStringLiteral("pair_invalid"));

        // 正腿：真码还活着，配对照样能成。
        QJsonObject good;
        QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x22), 1000, &good, &error),
                 qPrintable(error));
        QVERIFY2(responder.handleCommit(good, 1000, &response, &error), qPrintable(error));
        QCOMPARE(loadDevices(path(tag, QStringLiteral("trust.json"))).size(), 1);
    }

    void malformedEnvelopeIsBadEnvelopeAndBurnsTheCode()
    {
        const QString tag = QStringLiteral("malformed");
        TrustStore trust(path(tag, QStringLiteral("trust.json")));
        PairCodeBook book(path(tag, QStringLiteral("pair_codes.json")));
        TrustStore unusedTrust(path(QStringLiteral("malformed-b"), QStringLiteral("trust.json")));
        PairCodeBook unusedBook(path(QStringLiteral("malformed-b"), QStringLiteral("pair_codes.json")));
        PairingSession responder(makeInfo(QStringLiteral("dev-a"), QStringLiteral("电脑"), QStringLiteral("desktop")),
            &trust, &book);
        PairingSession initiator(
            makeInfo(QStringLiteral("dev-b"), QStringLiteral("手机"), QStringLiteral("android")), &unusedTrust,
            &unusedBook);

        const QString shortCt = QString::fromLatin1(QByteArray(8, 'x').toBase64());
        struct Case
        {
            const char *name;
            QJsonObject envelope;
        };
        QVector<Case> cases;
        cases.append({"missing envelope", QJsonObject()});
        {
            QJsonObject base;
            base.insert(QStringLiteral("kid"), QStringLiteral("pair"));
            base.insert(QStringLiteral("ts"), 1000.0);
            base.insert(QStringLiteral("nonce"), QStringLiteral("AAAAAAAAAAAAAAAA"));
            base.insert(QStringLiteral("ct"), shortCt);
            cases.append({"ciphertext shorter than a tag", base});
            QJsonObject noNonce = base;
            noNonce.remove(QStringLiteral("nonce"));
            cases.append({"no nonce", noNonce});
            QJsonObject badNonce = base;
            badNonce.insert(QStringLiteral("nonce"), QStringLiteral("!!!"));
            cases.append({"nonce is not base64", badNonce});
            QJsonObject stringTs = base;
            stringTs.insert(QStringLiteral("ts"), QStringLiteral("1000"));
            cases.append({"ts as string", stringTs});
            QJsonObject numericKid = base;
            numericKid.insert(QStringLiteral("kid"), 5);
            cases.append({"kid as number", numericKid});
        }

        QString error;
        for (const Case &c : cases) {
            PairBeginResult begin;
            QVERIFY2(responder.begin(1000, &begin, &error), qPrintable(error));
            QJsonObject request;
            QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x11), 1000, &request, &error),
                     qPrintable(error));
            request.insert(QStringLiteral("envelope"), c.envelope);
            PairCommitResult response;
            error.clear();
            QVERIFY2(!responder.handleCommit(request, 1000, &response, &error), c.name);
            QCOMPARE(error, QStringLiteral("bad_envelope"));
            QCOMPARE(loadDevices(path(tag, QStringLiteral("trust.json"))).size(), 0);

            // 码先被烧掉：同一个码再来正确报文答案也是 pair_consumed。
            QJsonObject good;
            QVERIFY2(initiator.makeCommit(begin.pairCode, contribution(0x22), 1000, &good, &error),
                     qPrintable(error));
            error.clear();
            QVERIFY2(!responder.handleCommit(good, 1000, &response, &error), c.name);
            QCOMPARE(error, QStringLiteral("pair_consumed"));
        }
    }

    void tamperedResponseIsRejectedAndSecurityCodeIsRecomputed()
    {
        const QString tagA = QStringLiteral("tamper-a");
        const QString tagB = QStringLiteral("tamper-b");
        TrustStore trustA(path(tagA, QStringLiteral("trust.json")));
        TrustStore trustB(path(tagB, QStringLiteral("trust.json")));
        PairCodeBook bookA(path(tagA, QStringLiteral("pair_codes.json")));
        PairCodeBook bookB(path(tagB, QStringLiteral("pair_codes.json")));
        PairingSession responder(
            makeInfo(QStringLiteral("dev-a"), QStringLiteral("电脑"), QStringLiteral("desktop")), &trustA, &bookA);
        PairingSession initiator(
            makeInfo(QStringLiteral("dev-b"), QStringLiteral("手机"), QStringLiteral("android")), &trustB, &bookB);

        QString error;
        PairBeginResult begin;
        QVERIFY2(responder.begin(1000, &begin, &error), qPrintable(error));
        const QByteArray mine = contribution(0x11);
        QJsonObject request;
        QVERIFY2(initiator.makeCommit(begin.pairCode, mine, 1000, &request, &error), qPrintable(error));
        PairCommitResult response;
        QVERIFY2(responder.handleCommit(request, 1000, &response, &error), qPrintable(error));

        QJsonObject tampered = responseBody(response);
        flipCiphertext(&tampered);
        PeerInfo peer;
        QString security;
        QVERIFY(!initiator.finishCommit(begin.pairCode, mine, tampered, 1000, &peer, &security, &error));
        QCOMPARE(error, QStringLiteral("decrypt_failed"));
        QCOMPARE(loadDevices(path(tagB, QStringLiteral("trust.json"))).size(), 0);

        // 正腿 + 「安全码不是回显」：响应里的 security_code 被改成 dead，仍以自己重算的为准。
        QJsonObject body = responseBody(response);
        body.insert(QStringLiteral("security_code"), QStringLiteral("dead"));
        QVERIFY2(initiator.finishCommit(begin.pairCode, mine, body, 1000, &peer, &security, &error),
                 qPrintable(error));
        QCOMPARE(security, response.securityCode);
        QVERIFY(security != QStringLiteral("dead"));
        QCOMPARE(loadDevices(path(tagB, QStringLiteral("trust.json"))).size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestLanSyncPairing)

#include "tst_lansync_pairing.moc"
