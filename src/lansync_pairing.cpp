#include "lansync_pairing.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>

#include "lansync_paircodes.h"
#include "lansync_store.h"

#include <utility>

namespace lansync {

namespace {

void setErr(QString *error, const QString &code)
{
    if (error != nullptr) {
        *error = code;
    }
}

bool isWholeNumber(const QJsonValue &value)
{
    if (!value.isDouble()) {
        return false;
    }
    const double number = value.toDouble();
    // JSON 数字都是 double；整数时间戳/端口必须落在 qint64 范围内且没有小数部分。
    return number >= -9.2e18 && number <= 9.2e18
        && number == static_cast<double>(static_cast<qint64>(number));
}

QJsonObject envelopeObject(const Envelope &envelope)
{
    QJsonObject object;
    object.insert(QStringLiteral("kid"), envelope.kid);
    object.insert(QStringLiteral("ts"), static_cast<double>(envelope.ts));
    object.insert(QStringLiteral("nonce"), QString::fromLatin1(envelope.nonce.toBase64()));
    object.insert(QStringLiteral("ct"), QString::fromLatin1(envelope.ciphertext.toBase64()));
    return object;
}

} // namespace

QJsonObject peerInfoObject(const PeerInfo &info)
{
    QJsonObject object;
    object.insert(QStringLiteral("device_id"), info.deviceId);
    object.insert(QStringLiteral("name"), info.name);
    object.insert(QStringLiteral("kind"), info.kind);
    object.insert(QStringLiteral("protocol"), info.protocol);
    object.insert(QStringLiteral("modes"), QJsonArray::fromStringList(info.modes));
    object.insert(QStringLiteral("roles"), QJsonArray::fromStringList(info.roles));
    object.insert(QStringLiteral("port"), info.port);
    object.insert(QStringLiteral("kids"), QJsonArray::fromStringList(info.kids));
    object.insert(QStringLiteral("ts"), static_cast<double>(info.ts));
    object.insert(QStringLiteral("hub_port"), info.hubPort);
    return object;
}

QString peerInfoJson(const PeerInfo &info)
{
    // ensure_ascii=False 的口径：QJsonDocument 原样输出 UTF-8，设备名里的中文不会被转义。
    return QString::fromUtf8(QJsonDocument(peerInfoObject(info)).toJson(QJsonDocument::Compact));
}

bool parsePeerInfo(const QJsonObject &object, PeerInfo *out, QString *error)
{
    if (out == nullptr) {
        setErr(error, QStringLiteral("bad_peer_info"));
        return false;
    }

    auto stringField = [&object](const char *key, const char *alias, QString *target) {
        QJsonValue value = object.value(QLatin1String(key));
        if (value.isUndefined() && alias != nullptr) {
            value = object.value(QLatin1String(alias));
        }
        if (value.isUndefined()) {
            target->clear();
            return true;
        }
        if (!value.isString()) {
            return false;
        }
        *target = value.toString();
        return true;
    };
    auto intField = [&object](const char *key, const char *alias, qint64 fallback, qint64 *target) {
        QJsonValue value = object.value(QLatin1String(key));
        if (value.isUndefined() && alias != nullptr) {
            value = object.value(QLatin1String(alias));
        }
        if (value.isUndefined()) {
            *target = fallback;
            return true;
        }
        if (!isWholeNumber(value)) {
            return false;
        }
        *target = static_cast<qint64>(value.toDouble());
        return true;
    };
    auto stringListField = [&object](const char *key, QStringList *target) {
        const QJsonValue value = object.value(QLatin1String(key));
        if (value.isUndefined()) {
            target->clear();
            return true;
        }
        if (!value.isArray()) {
            return false;
        }
        QStringList list;
        for (const QJsonValue &item : value.toArray()) {
            if (!item.isString()) {
                return false;
            }
            list << item.toString();
        }
        *target = list;
        return true;
    };

    PeerInfo info;
    qint64 protocol = kProtocolVersion;
    qint64 port = 0;
    qint64 ts = 0;
    qint64 hubPort = 0;
    if (!stringField("device_id", "id", &info.deviceId) || !stringField("name", nullptr, &info.name)
        || !stringField("kind", "platform", &info.kind) || !intField("protocol", nullptr, kProtocolVersion, &protocol)
        || !stringListField("modes", &info.modes) || !stringListField("roles", &info.roles)
        || !intField("port", nullptr, 0, &port) || !stringListField("kids", &info.kids)
        || !intField("ts", "sentAt", 0, &ts) || !intField("hub_port", nullptr, 0, &hubPort)) {
        setErr(error, QStringLiteral("bad_peer_info"));
        return false;
    }
    if (info.deviceId.isEmpty()) {
        setErr(error, QStringLiteral("bad_peer_info"));
        return false;
    }
    info.protocol = static_cast<int>(protocol);
    info.port = static_cast<int>(port);
    info.ts = ts;
    info.hubPort = static_cast<int>(hubPort);
    if (info.protocol < kProtocolVersion) {
        // v1 只实现了 apkg 累积合并；别让它冒充支持 hub/配对（同桌面 PeerInfo.from_json）。
        info.modes = QStringList { QStringLiteral("apkg") };
        info.roles.clear();
        info.kids.clear();
    }
    *out = info;
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

PairingSession::PairingSession(const PeerInfo &ownInfo, TrustStore *trust, PairCodeBook *codes)
    : m_ownInfo(ownInfo)
    , m_trust(trust)
    , m_codes(codes)
{
}

bool PairingSession::rememberPeer(const PeerInfo &peer, const QByteArray &shared, const QString &kid,
                                  const QString &securityCode, const QString &addedVia, qint64 nowSecs,
                                  QString *error)
{
    Device device;
    device.peerId = peer.deviceId;
    device.name = peer.name;
    device.kind = peer.kind;
    device.protocol = peer.protocol;
    device.kid = kid;
    device.securityCode = securityCode;
    device.paired = true;
    device.addedVia = addedVia;
    device.secretHex = QString::fromLatin1(shared.toHex());
    // endpoints 留给传输层补：配对这一层只见过报文，没见过 socket 的对端地址。
    return m_trust->upsert(device, nowSecs, nullptr, error);
}

bool PairingSession::begin(qint64 nowSecs, PairBeginResult *out, QString *error)
{
    if (m_codes == nullptr) {
        setErr(error, QStringLiteral("bad_path"));
        return false;
    }
    const QString code = PairCodeBook::generateCode();
    const QByteArray contribution = PairCodeBook::generateContribution();
    qint64 expiresAt = 0;
    if (!m_codes->issue(code, contribution, nowSecs, &expiresAt, error)) {
        return false;
    }
    if (out != nullptr) {
        out->pairCode = code;
        out->expiresAt = expiresAt;
        out->ttlSecs = expiresAt - nowSecs;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool PairingSession::handleCommit(const QJsonObject &request, qint64 nowSecs, PairCommitResult *out,
                                  QString *error)
{
    if (m_codes == nullptr || m_trust == nullptr) {
        setErr(error, QStringLiteral("bad_path"));
        return false;
    }
    const QString code = request.value(QStringLiteral("pair_code")).toString();
    QByteArray mine;
    // §4.1：码一匹配就烧，**然后**才解包裹。反过来写等于允许同一个 20-bit 的活码被反复试密文。
    // 认不出的码不写盘（码本自己保证），所以这里不会「烧掉一个不存在的会话」。
    if (!m_codes->take(code, nowSecs, &mine, error)) {
        return false;
    }

    Envelope wrapped;
    if (!envelopeFromJson(request.value(QStringLiteral("envelope")).toObject(), &wrapped, error)) {
        return false;
    }
    const QByteArray theirs = openEnvelope(wrapped, pairWrapKey(code), QStringLiteral("pair/wrap"),
        QStringLiteral("pair"), nowSecs, error, nullptr);
    if (theirs.isEmpty()) {
        return false; // 码已经被上面烧掉：解不开就是一次作废，与桌面 handle_pair_commit 一致
    }

    PeerInfo peer;
    if (!parsePeerInfo(request.value(QStringLiteral("peer_info")).toObject(), &peer, error)) {
        return false;
    }

    const QByteArray shared = combineSecrets(mine, theirs, m_ownInfo.deviceId, peer.deviceId);
    const QString kid = kidOf(shared);
    const QString security = securityCodeOf(shared);
    if (!rememberPeer(peer, shared, kid, security, QStringLiteral("pair"), nowSecs, error)) {
        return false;
    }

    if (out != nullptr) {
        out->peerInfo = peerInfoObject(m_ownInfo);
        out->envelope = envelopeObject(
            seal(mine, pairWrapKey(code), QStringLiteral("pair/wrap"), QStringLiteral("pair"), nowSecs));
        out->securityCode = security;
        out->peerId = peer.deviceId;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool PairingSession::makeCommit(const QString &pairCode, const QByteArray &ownContribution,
                                qint64 nowSecs, QJsonObject *out, QString *error) const
{
    if (ownContribution.size() != PairCodeBook::kContributionBytes) {
        setErr(error, QStringLiteral("bad_contribution"));
        return false;
    }
    const Envelope wrapped = seal(ownContribution, pairWrapKey(pairCode), QStringLiteral("pair/wrap"),
        QStringLiteral("pair"), nowSecs);
    if (wrapped.ciphertext.isEmpty()) {
        setErr(error, QStringLiteral("encrypt_failed"));
        return false;
    }
    if (out != nullptr) {
        out->insert(QStringLiteral("pair_code"), pairCode);
        out->insert(QStringLiteral("peer_info"), peerInfoObject(m_ownInfo));
        out->insert(QStringLiteral("envelope"), envelopeObject(wrapped));
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool PairingSession::finishCommit(const QString &pairCode, const QByteArray &ownContribution,
                                  const QJsonObject &response, qint64 nowSecs, PeerInfo *peerInfo,
                                  QString *securityCode, QString *error)
{
    if (m_trust == nullptr) {
        setErr(error, QStringLiteral("bad_path"));
        return false;
    }
    if (ownContribution.size() != PairCodeBook::kContributionBytes) {
        setErr(error, QStringLiteral("bad_contribution"));
        return false;
    }
    Envelope wrapped;
    if (!envelopeFromJson(response.value(QStringLiteral("envelope")).toObject(), &wrapped, error)) {
        return false;
    }
    const QByteArray theirs = openEnvelope(wrapped, pairWrapKey(pairCode), QStringLiteral("pair/wrap"),
        QStringLiteral("pair"), nowSecs, error, nullptr);
    if (theirs.isEmpty()) {
        return false;
    }
    PeerInfo peer;
    if (!parsePeerInfo(response.value(QStringLiteral("peer_info")).toObject(), &peer, error)) {
        return false;
    }

    const QByteArray shared = combineSecrets(ownContribution, theirs, m_ownInfo.deviceId, peer.deviceId);
    const QString kid = kidOf(shared);
    // 响应里的 security_code **不采信**：自己重算，两端显示的数才有可比性。
    const QString security = securityCodeOf(shared);
    // 输入端在桌面记 `manual`（pair_with → VIA_MANUAL），展示端在 handleCommit 里记 `pair`。
    if (!rememberPeer(peer, shared, kid, security, QStringLiteral("manual"), nowSecs, error)) {
        return false;
    }
    if (peerInfo != nullptr) {
        *peerInfo = peer;
    }
    if (securityCode != nullptr) {
        *securityCode = security;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

} // namespace lansync
