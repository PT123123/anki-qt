// B8 第一刀的门：C++ 这第三份实现必须从 vectors.json 的固定输入**重算**出同样的字节
// （SPEC-v2 §4.6）。权威实现是 Python 的 lan_sync/{crypto,pairqr}.py，第二份是安卓的
// LanPairQr.kt；这里一个字节都不引用它们，只在开头把同一批固定输入读进来。
// 离屏可跑：这一层不碰网络、不碰窗口。

#include "lansync.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QFile>
#include <QString>
#include <QtTest>

class TestLanSync : public QObject
{
    Q_OBJECT

public:
    QJsonObject section(const QString &name) const { return m_doc.object().value(name).toObject(); }
    QString input(const QString &name) const { return m_inputs.value(name).toString(); }
    QByteArray inputBytes(const QString &name) const
    {
        return QByteArray::fromHex(input(name).toLatin1());
    }
    qint64 inputInt(const QString &name) const { return static_cast<qint64>(m_inputs.value(name).toDouble()); }

private slots:
    void initTestCase()
    {
        QFile file(QStringLiteral(ANKI_QT_LANSYNC_VECTORS));
        // 门不能因为权威文件缺失就"跳过然后绿"——那等于没有门。
        QVERIFY2(file.open(QIODevice::ReadOnly),
            qPrintable(QStringLiteral("cannot read vectors.json at %1").arg(
                QStringLiteral(ANKI_QT_LANSYNC_VECTORS))));
        m_doc = QJsonDocument::fromJson(file.readAll(), nullptr);
        QVERIFY(m_doc.isObject());
        m_inputs = section(QStringLiteral("inputs"));
        QVERIFY2(!m_inputs.isEmpty(), "vectors.json has no inputs section");
        QCOMPARE(m_inputs.keys().size(), 9);
    }

    // ---- §4.1 密钥协商 ----

    void sharedSecretMatchesVectors()
    {
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        QCOMPARE(QString::fromLatin1(shared.toHex()),
            section(QStringLiteral("pairing")).value(QStringLiteral("shared_secret_hex")).toString());
        QCOMPARE(shared.size(), lansync::kAesKeyBytes);
    }

    // 定序是必须的：按"发起/响应"角色拼接，两端会算出同一堆字节的不同顺序，配对当场作废。
    void sharedSecretIgnoresRoleOrder()
    {
        const QByteArray forward = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        const QByteArray reversed = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_b_hex")), inputBytes(QStringLiteral("contribution_a_hex")),
            input(QStringLiteral("device_id_b")), input(QStringLiteral("device_id_a")));
        QCOMPARE(reversed, forward);
    }

    void controlOrderingIsNotCosmetic()
    {
        // 把两半按调用顺序硬拼（不排序）应当算出**另一个**密钥。红了就说明这条向量根本没约束住定序。
        const QByteArray unsorted = lansync::hkdfSha256(
            inputBytes(QStringLiteral("contribution_b_hex")) + inputBytes(QStringLiteral("contribution_a_hex")),
            lansync::kxSalt(), QByteArrayLiteral("pair"), lansync::kAesKeyBytes);
        QVERIFY(unsorted != lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b"))));
    }

    void kidAndSecurityCodeMatchVectors()
    {
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        const QJsonObject pairing = section(QStringLiteral("pairing"));
        QCOMPARE(lansync::kidOf(shared), pairing.value(QStringLiteral("kid")).toString());
        QCOMPARE(lansync::securityCodeOf(shared), pairing.value(QStringLiteral("security_code")).toString());
        // 两者都必须是 8/4 位十六进制：界面按这个长度排版，短了就是派生写错。
        QCOMPARE(lansync::kidOf(shared).size(), 8);
        QCOMPARE(lansync::securityCodeOf(shared).size(), 4);
    }

    // §12 免配对直连：公开常量必须和 gpui / Android 逐字节一致，否则三端
    // 虽然都"开启了直连"却互相解不开信封。改动任何一个字符串都会让这里变红。
    void directSecretMatchesGpuiAndAndroid()
    {
        QCOMPARE(QString::fromLatin1(lansync::directSecret().toHex()),
                 QStringLiteral("db8936f83d33495688f53788531ab78b86d04466a9be9f181cf32733c7c3d398"));
        QCOMPARE(lansync::directKid(), QStringLiteral("b2e4e219"));
        QCOMPARE(lansync::directSecret().size(), lansync::kAesKeyBytes);
    }

    void pairWrapKeyMatchesVectors()
    {
        const QByteArray key = lansync::pairWrapKey(input(QStringLiteral("pair_code")));
        QCOMPARE(QString::fromLatin1(key.toHex()),
            section(QStringLiteral("pairing")).value(QStringLiteral("pair_wrap_key_hex")).toString());
    }

    // ---- §4.2 信封 ----

    void routeKeyAndAadMatchVectors()
    {
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        const QJsonObject envelope = section(QStringLiteral("envelope"));
        const QString kid = section(QStringLiteral("pairing")).value(QStringLiteral("kid")).toString();
        QCOMPARE(QString::fromLatin1(lansync::deriveRouteKey(shared, input(QStringLiteral("route"))).toHex()),
            envelope.value(QStringLiteral("route_key_hex")).toString());
        // AAD 从向量里的 kid 与 ts 现拼，不从 aad 自己反推。
        QCOMPARE(lansync::envelopeAad(kid, inputInt(QStringLiteral("ts"))),
            envelope.value(QStringLiteral("aad")).toString());
    }

    void sealedEnvelopeMatchesVectors()
    {
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        const QJsonObject expected = section(QStringLiteral("envelope")).value(QStringLiteral("json")).toObject();
        const lansync::Envelope sealed = lansync::seal(input(QStringLiteral("plaintext_utf8")).toUtf8(), shared,
            input(QStringLiteral("route")), expected.value(QStringLiteral("kid")).toString(),
            inputInt(QStringLiteral("ts")), inputBytes(QStringLiteral("nonce_hex")));

        QCOMPARE(sealed.kid, expected.value(QStringLiteral("kid")).toString());
        QCOMPARE(sealed.ts, inputInt(QStringLiteral("ts")));
        QCOMPARE(QString::fromLatin1(sealed.nonce.toBase64()), expected.value(QStringLiteral("nonce")).toString());
        QCOMPARE(QString::fromLatin1(sealed.ciphertext.toBase64()), expected.value(QStringLiteral("ct")).toString());

        // 信封放请求体时是这段 JSON；放 X-Anki-Envelope 头时是它的 urlsafe base64。两处都对齐才算同一种线格式。
        const QByteArray header = lansync::envelopeUrlSafeHeader(sealed);
        QCOMPARE(QString::fromLatin1(header),
            section(QStringLiteral("envelope")).value(QStringLiteral("header_urlsafe_b64")).toString());

        // 打开自己封的，明文逐字节回来。
        QString error;
        const QByteArray plain = lansync::openEnvelope(sealed, shared, input(QStringLiteral("route")),
            sealed.kid, inputInt(QStringLiteral("ts")), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(plain, input(QStringLiteral("plaintext_utf8")).toUtf8());
    }

    void pairWrappedContributionMatchesVectors()
    {
        // 包裹用的密钥只是 ikm，真正做 AES-GCM 的密钥还要再过一层 info="pair/wrap"；
        // 少派生这一层的实现能自解自包（单测全绿），一到对端就 decrypt_failed。
        const QJsonObject expected =
            section(QStringLiteral("pairing")).value(QStringLiteral("pair_wrapped_contribution_a")).toObject();
        const lansync::Envelope sealed = lansync::seal(inputBytes(QStringLiteral("contribution_a_hex")),
            lansync::pairWrapKey(input(QStringLiteral("pair_code"))), QStringLiteral("pair/wrap"),
            QStringLiteral("pair"), inputInt(QStringLiteral("ts")), inputBytes(QStringLiteral("nonce_hex")));
        QCOMPARE(QString::fromLatin1(sealed.ciphertext.toBase64()), expected.value(QStringLiteral("ct")).toString());
        QCOMPARE(sealed.kid, expected.value(QStringLiteral("kid")).toString());

        QString error;
        const QByteArray unwrapped = lansync::openEnvelope(sealed,
            lansync::pairWrapKey(input(QStringLiteral("pair_code"))), QStringLiteral("pair/wrap"),
            QStringLiteral("pair"), inputInt(QStringLiteral("ts")), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(unwrapped, inputBytes(QStringLiteral("contribution_a_hex")));
    }

    void randomNonceIsActuallyRandom()
    {
        // 向量把 nonce 钉死是为了可比；线上必须每次随机，否则同 key 下两次请求会撞出相同前缀。
        const QByteArray key = lansync::pairWrapKey(input(QStringLiteral("pair_code")));
        const QByteArray plain = input(QStringLiteral("plaintext_utf8")).toUtf8();
        const lansync::Envelope a = lansync::seal(plain, key, QStringLiteral("pair/wrap"),
            QStringLiteral("pair"), inputInt(QStringLiteral("ts")));
        const lansync::Envelope b = lansync::seal(plain, key, QStringLiteral("pair/wrap"),
            QStringLiteral("pair"), inputInt(QStringLiteral("ts")));
        QCOMPARE(a.nonce.size(), lansync::kNonceBytes);
        QVERIFY(a.nonce != b.nonce);
        QVERIFY(a.ciphertext != b.ciphertext);
    }

    // ---- 门的 control：这些都必须红 ----

    void controlAadSeparatorParticipates()
    {
        const QByteArray key = lansync::pairWrapKey(input(QStringLiteral("pair_code")));
        const QByteArray nonce = inputBytes(QStringLiteral("nonce_hex"));
        const QByteArray plain = input(QStringLiteral("plaintext_utf8")).toUtf8();
        const QByteArray goodAad = QByteArrayLiteral("pair|1700000000");
        const QByteArray badAad = QByteArrayLiteral("pair_1700000000");
        bool ok = false;
        const QByteArray ct = lansync::aesGcmEncrypt(key, nonce, plain, badAad, &ok);
        QVERIFY(ok);
        // 用规范的分隔符去打开它：必须失败。竖线换成下划线是本类里最容易各写各的一处。
        QVERIFY(lansync::aesGcmDecrypt(key, nonce, ct, goodAad, &ok).isEmpty());
        QVERIFY(!ok);
        // 对照腿：同一侧同一 AAD 必须打得开，否则上面的"失败"什么都没证明。
        QCOMPARE(lansync::aesGcmDecrypt(key, nonce, ct, badAad, &ok), plain);
        QVERIFY(ok);
    }

    void controlCiphertextCannotMoveBetweenRoutes()
    {
        // 台架 E2::ciphertext-cannot-move-between-routes 的同一条断言。
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        const lansync::Envelope sealed = lansync::seal(input(QStringLiteral("plaintext_utf8")).toUtf8(), shared,
            QStringLiteral("devices/sync"), QStringLiteral("6d77a43d"), inputInt(QStringLiteral("ts")),
            inputBytes(QStringLiteral("nonce_hex")));
        QString error;
        QVERIFY(lansync::openEnvelope(sealed, shared, QStringLiteral("round/notify"), sealed.kid,
            inputInt(QStringLiteral("ts")), &error).isEmpty());
        QCOMPARE(error, QStringLiteral("decrypt_failed"));
    }

    void controlTamperDetection()
    {
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        lansync::Envelope sealed = lansync::seal(input(QStringLiteral("plaintext_utf8")).toUtf8(), shared,
            QStringLiteral("devices/sync"), QStringLiteral("6d77a43d"), inputInt(QStringLiteral("ts")),
            inputBytes(QStringLiteral("nonce_hex")));
        sealed.ciphertext[3] = static_cast<char>(sealed.ciphertext.at(3) ^ 0x01);
        QString error;
        QVERIFY(lansync::openEnvelope(sealed, shared, QStringLiteral("devices/sync"), sealed.kid,
            inputInt(QStringLiteral("ts")), &error).isEmpty());
        QCOMPARE(error, QStringLiteral("decrypt_failed"));
    }

    void controlTimestampWindow()
    {
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        const lansync::Envelope sealed = lansync::seal(input(QStringLiteral("plaintext_utf8")).toUtf8(), shared,
            QStringLiteral("devices/sync"), QStringLiteral("6d77a43d"), inputInt(QStringLiteral("ts")),
            inputBytes(QStringLiteral("nonce_hex")));
        QString error;
        QVERIFY(lansync::openEnvelope(sealed, shared, QStringLiteral("devices/sync"), sealed.kid,
            inputInt(QStringLiteral("ts")) + lansync::kTsWindowSecs + 1, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("stale_ts"));
        // 窗内（差 1 秒）必须放行，否则这条 control 什么都没钉住。
        error.clear();
        QVERIFY(!lansync::openEnvelope(sealed, shared, QStringLiteral("devices/sync"), sealed.kid,
            inputInt(QStringLiteral("ts")) + lansync::kTsWindowSecs - 1, &error).isEmpty());
    }

    void controlReplayRejectedOnce()
    {
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        const QString route = QStringLiteral("devices/sync");
        const qint64 ts = inputInt(QStringLiteral("ts"));
        const QByteArray plain = input(QStringLiteral("plaintext_utf8")).toUtf8();
        const lansync::Envelope sealed =
            lansync::seal(plain, shared, route, QStringLiteral("6d77a43d"), ts, inputBytes(QStringLiteral("nonce_hex")));
        lansync::NonceCache cache;
        QString error;
        QVERIFY(!lansync::openEnvelope(sealed, shared, route, sealed.kid, ts, &error, &cache).isEmpty());
        error.clear();
        QVERIFY(lansync::openEnvelope(sealed, shared, route, sealed.kid, ts + 1, &error, &cache).isEmpty());
        QCOMPARE(error, QStringLiteral("replay"));

        // 去重表的三条边界，直接按 (kid, nonce, now) 问，绕开 ts 窗口：
        // 别的 kid 用同一个 nonce 不算重放；窗口过期后允许重用；窗口内换 nonce 放行。
        QVERIFY(!cache.checkAndStore(sealed.kid, QString::fromLatin1(sealed.nonce.toBase64()), ts + 2));
        QVERIFY(cache.checkAndStore(QStringLiteral("otherkid"),
            QString::fromLatin1(sealed.nonce.toBase64()), ts + 2));
        QVERIFY(cache.checkAndStore(QStringLiteral("deadbeef"), QStringLiteral("sAECwQFBgcICQo="), ts + 2));
        QVERIFY(cache.checkAndStore(sealed.kid, QStringLiteral("differentNonce"), ts + 2));
        QVERIFY(cache.checkAndStore(sealed.kid, QString::fromLatin1(sealed.nonce.toBase64()),
            ts + lansync::kNonceCacheSecs + 1));
    }

    void controlKidMismatch()
    {
        const QByteArray shared = lansync::combineSecrets(
            inputBytes(QStringLiteral("contribution_a_hex")), inputBytes(QStringLiteral("contribution_b_hex")),
            input(QStringLiteral("device_id_a")), input(QStringLiteral("device_id_b")));
        const lansync::Envelope sealed = lansync::seal(input(QStringLiteral("plaintext_utf8")).toUtf8(), shared,
            QStringLiteral("devices/sync"), QStringLiteral("6d77a43d"), inputInt(QStringLiteral("ts")),
            inputBytes(QStringLiteral("nonce_hex")));
        QString error;
        QVERIFY(lansync::openEnvelope(sealed, shared, QStringLiteral("devices/sync"), QStringLiteral("deadbeef"),
            inputInt(QStringLiteral("ts")), &error).isEmpty());
        QCOMPARE(error, QStringLiteral("kid_mismatch"));
    }

    // ---- §4.7 配对二维码票据 ----

    void ticketTextMatchesVectors()
    {
        for (const QString &who : { QStringLiteral("desktop"), QStringLiteral("android") }) {
            const QJsonObject entry = section(QStringLiteral("pair_qr")).value(who).toObject();
            const QJsonObject inputs = entry.value(QStringLiteral("inputs")).toObject();
            const lansync::Ticket ticket { inputs.value(QStringLiteral("device_id")).toString(),
                inputs.value(QStringLiteral("name")).toString(), inputs.value(QStringLiteral("kind")).toString(),
                inputs.value(QStringLiteral("host")).toString(), inputs.value(QStringLiteral("port")).toInt(),
                inputs.value(QStringLiteral("pair_code")).toString() };
            QString error;
            // 安卓那条的名字是 手机-π"：非 ASCII + 双引号同时出现，专治两端的转义分歧。
            QCOMPARE(lansync::encodeTicket(ticket, &error), entry.value(QStringLiteral("text")).toString());
            QVERIFY(error.isEmpty());

            lansync::Ticket decoded;
            QVERIFY(lansync::decodeTicket(entry.value(QStringLiteral("text")).toString(), &decoded, &error));
            QCOMPARE(decoded.deviceId, ticket.deviceId);
            QCOMPARE(decoded.name, ticket.name);
            QCOMPARE(decoded.kind, ticket.kind);
            QCOMPARE(decoded.host, ticket.host);
            QCOMPARE(decoded.port, ticket.port);
            QCOMPARE(decoded.pairCode, ticket.pairCode);
        }
    }

    void ticketRejectsForeignAndMalformed()
    {
        struct Case
        {
            const char *text;
            const char *code;
        };
        const Case cases[] = {
            { "https://ankiweb.net", "not_our_qr" },
            { "", "not_our_qr" },
            { "anki-lan-pair/1 not-json", "bad_format" },
            // v / p 只接受 JSON 整数：不强转字符串与小数，否则畸形票据会被静默收下。
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":"2","id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600,"c":"123456"})",
                "bad_format" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":true,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600,"c":"123456"})",
                "bad_format" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":2,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":"5600","c":"123456"})",
                "bad_port" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":2,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600.5,"c":"123456"})",
                "bad_port" },
            // `p` 缺失回退默认端口，仍然放行（这是唯一允许缺的字段）。
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":2,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","c":"123456"})",
                nullptr },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/2","v":2,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600,"c":"123456"})",
                "bad_format" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600,"c":"123456"})",
                "old_protocol" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":1,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600,"c":"123456"})",
                "old_protocol" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":2,"id":"","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600,"c":"123456"})",
                "bad_id" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":2,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"8.8.8.8","p":5600,"c":"123456"})",
                "bad_address" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":2,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":70000,"c":"123456"})",
                "bad_port" },
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":2,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600,"c":"12345"})",
                "bad_code" },
            // 未知字段必须被忽略（前向兼容 §9），不能让新对端多带一个键就把我们判死。
            { R"(anki-lan-pair/1 {"t":"anki-lan-pair/1","v":2,"id":"a","nk":"desktop",)"
              R"("nm":"","h":"192.168.1.5","p":5600,"c":"123456","future":42})",
                nullptr },
        };
        for (const Case &one : cases) {
            lansync::Ticket ticket;
            QString error;
            const bool decoded = lansync::decodeTicket(QString::fromLatin1(one.text), &ticket, &error);
            if (one.code == nullptr) {
                QVERIFY2(decoded, one.text);
                QVERIFY(error.isEmpty());
                // 两条放行用例的端口都应是 5600：一条写死了它，另一条缺 `p` 走默认。
                QCOMPARE(ticket.port, 5600);
                QCOMPARE(ticket.pairCode, QStringLiteral("123456"));
            } else {
                QVERIFY2(!decoded, one.text);
                QCOMPARE(error, QString::fromLatin1(one.code));
            }
        }
    }

    void asciiEscapingMatchesPython()
    {
        QCOMPARE(lansync::asciiJsonString(QStringLiteral("Desk-A")), QStringLiteral("\"Desk-A\""));
        QCOMPARE(lansync::asciiJsonString(QStringLiteral("手机-π\"")),
            QStringLiteral("\"\\u624b\\u673a-\\u03c0\\\"\""));
        // 0x0B 没有短写法（Python 也写 \u000b），0x0A 有。反斜杠要成对。
        QCOMPARE(lansync::asciiJsonString(QString::fromLatin1("\x0a\x0b\\")),
            QStringLiteral("\"\\n\\u000b\\\\\""));
        // 增补平面：QString 里已经是代理对，两个 \u 各自出，和 Python 一致。
        QCOMPARE(lansync::asciiJsonString(QStringLiteral("\U0001F600")),
            QStringLiteral("\"\\ud83d\\ude00\""));
    }

    void siteLocalAddressRule()
    {
        for (const char *ok : { "10.0.0.7", "172.16.0.1", "172.31.255.255", "192.168.1.20" }) {
            QVERIFY2(lansync::isSiteLocalIpv4(QString::fromLatin1(ok)), ok);
        }
        for (const char *bad : { "8.8.8.8", "127.0.0.1", "169.254.1.1", "172.15.0.1", "172.32.0.1",
                                 "192.167.1.1", "255.255.255.255", "10.0.0", "10.0.0.256", "010.0.0.7",
                                 "10.0.0.7.1", "", "not-an-ip" }) {
            QVERIFY2(!lansync::isSiteLocalIpv4(QString::fromLatin1(bad)), bad);
        }
    }

private:
    QJsonDocument m_doc;
    QJsonObject m_inputs;
};

QTEST_MAIN(TestLanSync)
#include "tst_lansync.moc"
