#include "lansync.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMessageAuthenticationCode>

#include <algorithm>
#include <cmath>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

namespace {

constexpr int kTagBytes = lansync::kTagBytes;

QByteArray hmac(const QByteArray &key, const QByteArray &data)
{
    QMessageAuthenticationCode mac(QCryptographicHash::Sha256);
    mac.setKey(key);
    mac.addData(data);
    return mac.result();
}

// GCM 的调用形态两边都一样，只差在 tag 是产出还是校验。
// input/output 在加密时是 plain→cipher，解密时是 cipher→plain；长度都等于明文长度。
bool aesGcm(bool encrypting, const QByteArray &key, const QByteArray &nonce, const QByteArray &input,
            const QByteArray &aad, QByteArray *output, const QByteArray &expectedTag, QByteArray *tagOut)
{
    if (key.size() != lansync::kAesKeyBytes || nonce.size() != lansync::kNonceBytes) {
        return false;
    }
    if (!encrypting && expectedTag.size() != kTagBytes) {
        return false;
    }
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) {
        return false;
    }
    bool ok = false;
    BCRYPT_KEY_HANDLE symmetricKey = nullptr;
    do {
        // 属性名是 BCRYPT_CHAINING_MODE，值是 BCRYPT_CHAIN_MODE_GCM（两个名字差一个 ING，写错直接不编译）。
        static wchar_t chainingMode[] = BCRYPT_CHAIN_MODE_GCM;
        if (BCryptSetProperty(alg, BCRYPT_CHAINING_MODE,
                reinterpret_cast<PUCHAR>(chainingMode), sizeof(chainingMode), 0) != 0) {
            break;
        }
        if (BCryptGenerateSymmetricKey(alg, &symmetricKey, nullptr, 0,
                reinterpret_cast<PUCHAR>(const_cast<char *>(key.constData())), key.size(), 0) != 0) {
            break;
        }
        // 解密时这里装的是**期望值**：BCryptDecrypt 自己比，不匹配返回 STATUS_AUTH_TAG_MISMATCH，
        // 所以调用方不需要再比一次 —— 自己比会引入时序差异。
        QByteArray tag = encrypting ? QByteArray(kTagBytes, '\0') : expectedTag;
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = reinterpret_cast<PUCHAR>(const_cast<char *>(nonce.constData()));
        info.cbNonce = static_cast<ULONG>(nonce.size());
        // 空 AAD 也必须给一个非空指针：MSVC 的 constData() 对空 QByteArray 返回静态零字节，可用。
        info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char *>(aad.constData()));
        info.cbAuthData = static_cast<ULONG>(aad.size());
        info.pbTag = reinterpret_cast<PUCHAR>(tag.data());
        info.cbTag = static_cast<ULONG>(tag.size());

        ULONG written = 0;
        const NTSTATUS status = encrypting
            ? BCryptEncrypt(symmetricKey,
                  reinterpret_cast<PUCHAR>(const_cast<char *>(input.constData())), input.size(),
                  &info, nullptr, 0, reinterpret_cast<PUCHAR>(output->data()), output->size(), &written, 0)
            : BCryptDecrypt(symmetricKey,
                  reinterpret_cast<PUCHAR>(const_cast<char *>(input.constData())), input.size(),
                  &info, nullptr, 0, reinterpret_cast<PUCHAR>(output->data()), output->size(), &written, 0);
        if (status != 0 || static_cast<int>(written) != output->size()) {
            break;
        }
        if (tagOut) {
            *tagOut = tag;
        }
        ok = true;
    } while (false);
    if (symmetricKey) {
        BCryptDestroyKey(symmetricKey);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

QByteArray randomBytes(int count)
{
    QByteArray out(count, '\0');
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(out.data()), static_cast<ULONG>(count),
            BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return QByteArray();
    }
    return out;
}

} // namespace

namespace lansync {

QByteArray pairSalt()
{
    return QByteArrayLiteral("anki-lan-sync/2/pair");
}

QByteArray kxSalt()
{
    return QByteArrayLiteral("anki-lan-sync/2/kx");
}

QByteArray envelopeSalt()
{
    return QByteArrayLiteral("anki-lan-sync/2");
}

QByteArray hmacSha256(const QByteArray &key, const QByteArray &data)
{
    return hmac(key, data);
}

QByteArray hkdfSha256(const QByteArray &ikm, const QByteArray &salt, const QByteArray &info, int length)
{
    // RFC 5869：salt 为空时按规范换成 32 个 0 字节，本项目的 salt 都非空。
    const QByteArray effectiveSalt = salt.isEmpty() ? QByteArray(32, '\0') : salt;
    const QByteArray prk = hmac(effectiveSalt, ikm);

    QByteArray okm;
    QByteArray block;
    for (quint8 counter = 1; okm.size() < length; ++counter) {
        QByteArray input = block;
        input.append(info);
        input.append(static_cast<char>(counter));
        block = hmac(prk, input);
        okm.append(block);
    }
    return okm.left(length);
}

QByteArray combineSecrets(const QByteArray &ownContribution, const QByteArray &peerContribution,
                          const QString &ownDeviceId, const QString &peerDeviceId)
{
    const bool ownFirst = ownDeviceId <= peerDeviceId;
    const QByteArray first = ownFirst ? ownContribution : peerContribution;
    const QByteArray second = ownFirst ? peerContribution : ownContribution;
    return hkdfSha256(first + second, kxSalt(), QByteArrayLiteral("pair"), kAesKeyBytes);
}

QString kidOf(const QByteArray &sharedSecret)
{
    return QString::fromLatin1(hmac(sharedSecret, QByteArrayLiteral("kid")).toHex().left(8));
}

QString securityCodeOf(const QByteArray &sharedSecret)
{
    return QString::fromLatin1(QCryptographicHash::hash(sharedSecret, QCryptographicHash::Sha256).toHex().left(4));
}

QByteArray directSecret()
{
    return hkdfSha256(QByteArrayLiteral("anki-lan-sync/direct/open-trust/v1"),
                      envelopeSalt(), QByteArrayLiteral("direct-shared"), kAesKeyBytes);
}

QString directKid()
{
    return kidOf(directSecret());
}

QByteArray deriveRouteKey(const QByteArray &sharedSecret, const QString &route)
{
    return hkdfSha256(sharedSecret, envelopeSalt(), route.toUtf8(), kAesKeyBytes);
}

QByteArray pairWrapKey(const QString &pairCode)
{
    return hkdfSha256(pairCode.toUtf8(), pairSalt(), QByteArrayLiteral("wrap"), kAesKeyBytes);
}

QByteArray aesGcmEncrypt(const QByteArray &key, const QByteArray &nonce, const QByteArray &plain,
                         const QByteArray &aad, bool *ok)
{
    QByteArray cipher(plain.size(), '\0');
    QByteArray tag;
    const bool success = aesGcm(true, key, nonce, plain, aad, &cipher, QByteArray(), &tag);
    if (ok) {
        *ok = success;
    }
    if (!success) {
        return QByteArray();
    }
    // GCM 的线格式：密文紧跟 tag，Python 的 AESGCM 也是这个顺序。
    cipher.append(tag);
    return cipher;
}

QByteArray aesGcmDecrypt(const QByteArray &key, const QByteArray &nonce, const QByteArray &cipherWithTag,
                         const QByteArray &aad, bool *ok)
{
    if (cipherWithTag.size() < kTagBytes) {
        if (ok) {
            *ok = false;
        }
        return QByteArray();
    }
    const int plainSize = cipherWithTag.size() - kTagBytes;
    const QByteArray cipher = cipherWithTag.left(plainSize);
    const QByteArray expectedTag = cipherWithTag.right(kTagBytes);
    QByteArray plain(plainSize, '\0');
    const bool success = aesGcm(false, key, nonce, cipher, aad, &plain, expectedTag, nullptr);
    if (ok) {
        *ok = success;
    }
    return success ? plain : QByteArray();
}

QString envelopeAad(const QString &kid, qint64 ts)
{
    return QStringLiteral("%1|%2").arg(kid).arg(ts);
}

Envelope seal(const QByteArray &plain, const QByteArray &secret, const QString &route, const QString &kid,
              qint64 nowSecs, const QByteArray &nonce)
{
    Envelope envelope;
    envelope.kid = kid;
    envelope.ts = nowSecs;
    envelope.nonce = nonce.isEmpty() ? randomBytes(kNonceBytes) : nonce;
    const QByteArray aad = envelopeAad(kid, nowSecs).toLatin1();
    bool ok = false;
    envelope.ciphertext = aesGcmEncrypt(deriveRouteKey(secret, route), envelope.nonce, plain, aad, &ok);
    if (!ok) {
        return Envelope();
    }
    return envelope;
}

QByteArray openEnvelope(const Envelope &envelope, const QByteArray &secret, const QString &route,
                        const QString &expectedKid, qint64 nowSecs, QString *error, NonceCache *nonces)
{
    auto fail = [error](const char *code) {
        if (error) {
            *error = QString::fromLatin1(code);
        }
        return QByteArray();
    };
    if (envelope.kid.isEmpty() || envelope.nonce.size() != kNonceBytes || envelope.ciphertext.isEmpty()) {
        return fail("bad_envelope");
    }
    if (qAbs(nowSecs - envelope.ts) > kTsWindowSecs) {
        return fail("stale_ts");
    }
    if (envelope.kid != expectedKid) {
        return fail("kid_mismatch");
    }
    const QString nonceB64 = QString::fromLatin1(envelope.nonce.toBase64());
    if (nonces && !nonces->checkAndStore(envelope.kid, nonceB64, nowSecs)) {
        return fail("replay");
    }
    bool ok = false;
    QByteArray plain = aesGcmDecrypt(deriveRouteKey(secret, route), envelope.nonce, envelope.ciphertext,
        envelopeAad(envelope.kid, envelope.ts).toLatin1(), &ok);
    if (!ok) {
        return fail("decrypt_failed");
    }
    if (error) {
        error->clear();
    }
    return plain;
}

QString envelopeJson(const Envelope &envelope)
{
    // 键序即线格式：Python 侧 seal() 返回的 dict 就是这个顺序，json.dumps 按插入序输出。
    QString json;
    json.reserve(128);
    json += QLatin1String("{\"kid\":");
    json += asciiJsonString(envelope.kid);
    json += QLatin1String(",\"ts\":");
    json += QString::number(envelope.ts);
    json += QLatin1String(",\"nonce\":");
    json += asciiJsonString(QString::fromLatin1(envelope.nonce.toBase64()));
    json += QLatin1String(",\"ct\":");
    json += asciiJsonString(QString::fromLatin1(envelope.ciphertext.toBase64()));
    json += QLatin1Char('}');
    return json;
}

QByteArray envelopeUrlSafeHeader(const Envelope &envelope)
{
    return envelopeJson(envelope).toUtf8().toBase64(QByteArray::Base64UrlEncoding);
}

bool envelopeFromJson(const QJsonObject &object, Envelope *envelope, QString *error)
{
    auto fail = [error]() {
        if (error != nullptr) {
            *error = QStringLiteral("bad_envelope");
        }
        return false;
    };
    if (envelope == nullptr) {
        return fail();
    }
    const QJsonValue kid = object.value(QLatin1String("kid"));
    const QJsonValue ts = object.value(QLatin1String("ts"));
    const QJsonValue nonce = object.value(QLatin1String("nonce"));
    const QJsonValue ct = object.value(QLatin1String("ct"));
    if (!kid.isString() || !ts.isDouble() || !nonce.isString() || !ct.isString()) {
        return fail();
    }
    const double tsValue = ts.toDouble();
    // JSON 数字都能表示成 double；时间戳只接受落在 qint64 范围内且没有小数部分的整数。
    if (!(tsValue >= -9.2e18 && tsValue <= 9.2e18)
        || tsValue != static_cast<double>(static_cast<qint64>(tsValue))) {
        return fail();
    }
    // 严格解码：`fromBase64` 默认会静默吞掉非法字符，畸形信封会变成一串看着合法的短字节。
    const QByteArray::FromBase64Result nonceBytes = QByteArray::fromBase64Encoding(
        nonce.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    const QByteArray::FromBase64Result ctBytes = QByteArray::fromBase64Encoding(
        ct.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!nonceBytes || nonceBytes.decoded.size() != kNonceBytes) {
        return fail();
    }
    if (!ctBytes || ctBytes.decoded.size() < kTagBytes) {
        return fail();
    }
    envelope->kid = kid.toString();
    envelope->ts = static_cast<qint64>(tsValue);
    envelope->nonce = nonceBytes.decoded;
    envelope->ciphertext = ctBytes.decoded;
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool NonceCache::checkAndStore(const QString &kid, const QString &nonce, qint64 nowSecs)
{
    const qint64 cutoff = nowSecs - kNonceCacheSecs;
    m_entries.erase(std::remove_if(m_entries.begin(), m_entries.end(),
                         [cutoff](const Entry &entry) { return entry.seenAt < cutoff; }),
        m_entries.end());
    for (const Entry &entry : std::as_const(m_entries)) {
        if (entry.kid == kid && entry.nonce == nonce) {
            return false;
        }
    }
    m_entries.append(Entry { kid, nonce, nowSecs });
    return true;
}

QString asciiJsonString(const QString &text)
{
    // 复刻 Python json.dumps(ensure_ascii=True)：短写法只有 \b \t \n \f \r \" \\（0x0B 竖制表符
    // 没有短写法，Python 也走 \u000b），其余控制字符与所有非 ASCII 走 \uXXXX 小写十六进制。
    // QString 里本来就存 UTF-16，增补平面字符的两个代理项各自转义，和 Python 的输出一致。
    static const char *const kShort[6] = { "\\b", "\\t", "\\n", "\\v", "\\f", "\\r" };
    QString out;
    out.reserve(text.size() + 16);
    out += QLatin1Char('"');
    for (const QChar ch : text) {
        const ushort u = ch.unicode();
        if (u == 0x22) {
            out += QLatin1String("\\\"");
        } else if (u == 0x5C) {
            out += QLatin1String("\\\\");
        } else if (u >= 0x08 && u <= 0x0D && u != 0x0B) {
            out += QLatin1String(kShort[u - 0x08]);
        } else if (u < 0x20 || u > 0x7E) {
            out += QString::asprintf("\\u%04x", u);
        } else {
            out += QChar(u);
        }
    }
    out += QLatin1Char('"');
    return out;
}

bool isSiteLocalIpv4(const QString &address)
{
    // SPEC-v2 §3.7：只接受 10/8、172.16/12、192.168/16；回环、链路本地、公网一律拒。
    const QStringList parts = address.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    if (parts.size() != 4) {
        return false;
    }
    int octet[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 4; ++i) {
        const QString &part = parts.at(i);
        if (part.size() > 3 || (part.size() > 1 && part.at(0) == QLatin1Char('0'))) {
            return false; // 前导零不是合法点分十进制，别猜它想表达什么
        }
        for (const QChar ch : part) {
            if (!ch.isDigit() || ch.unicode() > u'9') {
                return false;
            }
        }
        octet[i] = part.toInt();
        if (octet[i] > 255) {
            return false;
        }
    }
    if (octet[0] == 10) {
        return true;
    }
    if (octet[0] == 172 && octet[1] >= 16 && octet[1] <= 31) {
        return true;
    }
    return octet[0] == 192 && octet[1] == 168;
}

QString encodeTicket(const Ticket &ticket, QString *error)
{
    auto fail = [error](const char *code) -> QString {
        if (error) {
            *error = QString::fromLatin1(code);
        }
        return QString();
    };
    if (ticket.deviceId.isEmpty()) {
        return fail("bad_id");
    }
    if (ticket.pairCode.size() != 6) {
        return fail("bad_code");
    }
    for (const QChar ch : ticket.pairCode) {
        if (!ch.isDigit() || ch.unicode() > u'9') {
            return fail("bad_code");
        }
    }
    if (!isSiteLocalIpv4(ticket.host)) {
        return fail("bad_address");
    }
    if (ticket.kind != QLatin1String("desktop") && ticket.kind != QLatin1String("android")) {
        return fail("bad_kind");
    }
    int port = ticket.port == 0 ? kDefaultPort : ticket.port;
    if (port < 1 || port > 65535) {
        return fail("bad_port");
    }
    // 键序 t v id nk nm h p c 参与字节对齐，紧凑分隔符 + ensure_ascii 同理。
    QString json;
    json.reserve(256);
    json += QLatin1String("{\"t\":");
    json += asciiJsonString(QString::fromLatin1(kPairQrMagic));
    json += QLatin1String(",\"v\":2");
    json += QLatin1String(",\"id\":");
    json += asciiJsonString(ticket.deviceId);
    json += QLatin1String(",\"nk\":");
    json += asciiJsonString(ticket.kind);
    json += QLatin1String(",\"nm\":");
    json += asciiJsonString(ticket.name);
    json += QLatin1String(",\"h\":");
    json += asciiJsonString(ticket.host);
    json += QLatin1String(",\"p\":");
    json += QString::number(port);
    json += QLatin1String(",\"c\":");
    json += asciiJsonString(ticket.pairCode);
    json += QLatin1Char('}');
    if (error) {
        error->clear();
    }
    return QString::fromLatin1(kPairQrMagic) + QLatin1Char(' ') + json;
}

bool decodeTicket(const QString &text, Ticket *ticket, QString *error)
{
    auto fail = [error, ticket](const char *code) {
        if (error) {
            *error = QString::fromLatin1(code);
        }
        if (ticket) {
            *ticket = Ticket();
        }
        return false;
    };
    const QString prefix = QString::fromLatin1(kPairQrMagic) + QLatin1Char(' ');
    if (!text.startsWith(prefix)) {
        return fail("not_our_qr"); // 任意陌生二维码走这条，绝不往下解析
    }
    const QJsonDocument document = QJsonDocument::fromJson(text.mid(prefix.size()).toUtf8());
    if (!document.isObject()) {
        return fail("bad_format");
    }
    const QJsonObject object = document.object();
    if (object.value(QLatin1String("t")).toString() != QString::fromLatin1(kPairQrMagic)) {
        return fail("bad_format");
    }
    // v 与 p 只接受 JSON 整数：QJsonValue 把 2 和 2.0 都存成 double，所以小数按整数值判；
    // 布尔/字符串会被类型直接挡掉，不强转。`v` 缺失与 Python 的 data.get("v", 0) 一样落到
    // old_protocol（错误码要和另两端对齐，界面按 code 选文案）。Infinity 在本机解析器里根本不成形 → bad_format。
    if (!object.contains(QLatin1String("v"))) {
        return fail("old_protocol");
    }
    const QJsonValue version = object.value(QLatin1String("v"));
    if (!version.isDouble() || version.toDouble() != std::floor(version.toDouble())) {
        return fail("bad_format");
    }
    if (version.toInt() < kPairQrProtocol) {
        return fail("old_protocol");
    }
    const QString deviceId = object.value(QLatin1String("id")).toString();
    if (deviceId.isEmpty()) {
        return fail("bad_id");
    }
    const QString pairCode = object.value(QLatin1String("c")).toString();
    if (pairCode.size() != 6) {
        return fail("bad_code");
    }
    for (const QChar ch : pairCode) {
        if (!ch.isDigit() || ch.unicode() > u'9') {
            return fail("bad_code");
        }
    }
    const QString host = object.value(QLatin1String("h")).toString();
    if (!isSiteLocalIpv4(host)) {
        return fail("bad_address");
    }
    int port = kDefaultPort;
    if (object.contains(QLatin1String("p"))) {
        const QJsonValue rawPort = object.value(QLatin1String("p"));
        if (!rawPort.isDouble() || rawPort.toDouble() != std::floor(rawPort.toDouble())) {
            return fail("bad_port");
        }
        port = rawPort.toInt();
    }
    if (port < 1 || port > 65535) {
        return fail("bad_port");
    }
    if (ticket) {
        ticket->deviceId = deviceId;
        ticket->name = object.value(QLatin1String("nm")).toString();
        ticket->kind = object.value(QLatin1String("nk")).toString(QStringLiteral("desktop"));
        ticket->host = host;
        ticket->port = port;
        ticket->pairCode = pairCode;
    }
    if (error) {
        error->clear();
    }
    return true;
}

} // namespace lansync
