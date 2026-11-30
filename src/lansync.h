#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

#include <cstdint>

class QJsonObject;

// Anki 局域网同步 v2 的协议核心（docs/lan-sync/SPEC-v2.md §4）。
// 这一层只碰字节，不碰网络：密钥协商、报文信封、配对二维码票据。
// 权威实现是 anki-desktop/lan_sync/{crypto,pairqr}.py，安卓是 LanPairQr.kt；
// 这里是第三份实现，双方由 tests/tst_lansync.cpp 拿 vectors.json 逐字节对账。

namespace lansync {

// §4.2 的时间戳窗口与 nonce 去重窗口（秒）
inline constexpr int kTsWindowSecs = 300;
inline constexpr int kNonceCacheSecs = kTsWindowSecs * 2;

inline constexpr int kAesKeyBytes = 32;
inline constexpr int kNonceBytes = 12;
inline constexpr int kTagBytes = 16;

// §4.7 配对二维码票据
inline constexpr char kPairQrMagic[] = "anki-lan-pair/1";
inline constexpr int kPairQrProtocol = 2;
inline constexpr int kDefaultPort = 5600;

// §4.1 / §4.2 里写死的三段 salt。故意不共用：协商输入只有 64B 熵，
// 信封输入是长期密钥，同一把 salt 会让两者在 KDF 层面可比。
QByteArray pairSalt();   // "anki-lan-sync/2/pair"
QByteArray kxSalt();     // "anki-lan-sync/2/kx"
QByteArray envelopeSalt(); // "anki-lan-sync/2"

// RFC 5869 HKDF-SHA256（Extract+Expand，salt 为空时按规范用 32 个 0 字节）
QByteArray hkdfSha256(const QByteArray &ikm, const QByteArray &salt, const QByteArray &info, int length);
QByteArray hmacSha256(const QByteArray &key, const QByteArray &data);

// 两端各贡献 32B。两半**按 device_id 字典序定序**后 HKDF —— 按"发起/响应"角色拼接
// 会让两端算出同一堆字节的不同顺序，配对当场作废。
QByteArray combineSecrets(const QByteArray &ownContribution, const QByteArray &peerContribution,
                          const QString &ownDeviceId, const QString &peerDeviceId);

// 公开侧只留两样，且都必须从共享密钥派生（不能随机）：kid = HMAC(shared,"kid") 前 8 位十六进制，
// 安全码 = sha256(shared) 前 4 位。安全码是对"配对通道被中间人接管"的唯一人工防线。
QString kidOf(const QByteArray &sharedSecret);
QString securityCodeOf(const QByteArray &sharedSecret);

// §12 LocalSend 式免配对直连：两端共用一条**公开**的共享密钥，让未配对设备
// 也能复用 v2 的 envelope / route / HKDF 格式。它只提供格式兼容与误触防护，
// **不提供机密性**——同一网段任何设备都能推导出来，不可信网络禁止开启。
// 配对模式仍用协商出的私钥，两者互不干扰；关掉直连开关后固定 kid 立即失效。
QByteArray directSecret();
QString directKid();

// 每条路由派生独立密钥，所以一份密文搬到另一条路由上必然解不开。
QByteArray deriveRouteKey(const QByteArray &sharedSecret, const QString &route);
// 配对阶段包裹贡献值的密钥（它只是 §4.2 路由派生的 ikm，还要再过一层 info="pair/wrap"）。
QByteArray pairWrapKey(const QString &pairCode);

// AES-256-GCM。密文按 GCM 惯例是 ct || 16B tag。
QByteArray aesGcmEncrypt(const QByteArray &key, const QByteArray &nonce, const QByteArray &plain,
                         const QByteArray &aad, bool *ok);
QByteArray aesGcmDecrypt(const QByteArray &key, const QByteArray &nonce, const QByteArray &cipherWithTag,
                         const QByteArray &aad, bool *ok);

struct Envelope
{
    QString kid;
    qint64 ts = 0;
    QByteArray nonce;      // 12B 随机；`nonce` 参数只为可复现的互操作向量存在
    QByteArray ciphertext; // ct || tag
};

// AAD 是 ASCII `"<kid>|<ts>"`，ts 为整秒十进制、无零填充。竖线看着无所谓，
// 它恰恰是"两端各自实现得都很合理、合起来一个字节都对不上"的地方。
QString envelopeAad(const QString &kid, qint64 ts);

// `nonce` 参数只为可复现的互操作向量存在（SPEC-v2 §4.6）；留空即 12B 随机。
// `secret` + `route` 走 §4.2 的路由派生，所以配对包裹也是同一套 seal，只是 ikm 换成 pairWrapKey。
Envelope seal(const QByteArray &plain, const QByteArray &secret, const QString &route,
              const QString &kid, qint64 nowSecs, const QByteArray &nonce = QByteArray());

// 失败时返回空 QByteArray 并把错误码写进 *error：bad_envelope / stale_ts / kid_mismatch /
// replay / decrypt_failed（与 Python 侧 LanError 的 code 同名，界面按它选文案）。
QByteArray openEnvelope(const Envelope &envelope, const QByteArray &secret, const QString &route,
                        const QString &expectedKid, qint64 nowSecs, QString *error,
                        class NonceCache *nonces = nullptr);

// 信封 JSON：紧凑、键序固定 kid,ts,nonce,ct；两处 base64 是**标准表 + 保留 = 填充**。
QString envelopeJson(const Envelope &envelope);
// 反方向：畸形（缺字段 / 类型不对 / base64 不合法 / nonce 不是 12B / ct 装不下一个 tag）
// 一律写 `bad_envelope`，不猜着往下解。`ts` 只接受 JSON 整数。
bool envelopeFromJson(const QJsonObject &object, Envelope *envelope, QString *error);
// apkg/import 的信封挪进 X-Anki-Envelope 头：整段 JSON 的 **urlsafe** base64（与信封内的标准表不同）。
QByteArray envelopeUrlSafeHeader(const Envelope &envelope);

class NonceCache
{
public:
    // true = 新鲜；false = 600s 窗口内该 (kid, nonce) 已见过。
    bool checkAndStore(const QString &kid, const QString &nonceB64, qint64 nowSecs);

private:
    struct Entry
    {
        QString kid;
        QString nonce;
        qint64 seenAt = 0;
    };
    QVector<Entry> m_entries;
};

// §4.7 配对二维码票据：`magic + 空格 + 紧凑 JSON`，键序即协议（t v id nk nm h p c）。
struct Ticket
{
    QString deviceId;
    QString name;   // 仅展示用，可空，可含非 ASCII
    QString kind;   // desktop | android
    QString host;   // site-local IPv4
    int port = 5600;
    QString pairCode; // 6 位十进制，敏感项，绝不进日志
};

QString encodeTicket(const Ticket &ticket, QString *error);

// 陌生二维码 → 错误码 not_our_qr，绝不抛异常（摄像头会扫到千奇百怪的码）。
// 未知字段忽略（前向兼容）；`v`/`p` 只接受 JSON 整数，不做强转。
bool decodeTicket(const QString &text, Ticket *ticket, QString *error);

// 只接受 site-local IPv4：10/8、172.16/12、192.168/16（SPEC-v2 §3.7）。
bool isSiteLocalIpv4(const QString &address);

// Python json.dumps(ensure_ascii=True) 的字符串转义：控制字符走短写法，
// 其余非 ASCII 一律 \uXXXX（小写十六进制，码点 > 0xFFFF 拆代理对）。
// 票据文本恒为 ASCII 就靠它。
QString asciiJsonString(const QString &text);

} // namespace lansync
