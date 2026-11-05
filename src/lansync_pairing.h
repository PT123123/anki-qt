#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "lansync.h"

// 配对会话编排（docs/lan-sync/SPEC-v2.md §4.1）：把「出码」「先烧码再解包裹」「组合共享密钥」
// 「写进互信表」串成两端都能调用的一层。它仍然**不碰网络**：请求/响应就是 §4.1 钉死的那两个
// JSON 形状，传输层（§5）负责把它们搬上 HTTP。
//
// 响应里的 `security_code` **不采信**，两端各自从共享密钥重算（`securityCodeOf`）再人工核对——
// 安全码是对中间人的唯一防线，采信对端发来的值等于把防线交给中间人。

namespace lansync {

class PairCodeBook;
class TrustStore;

// SPEC §9 的协议版本（`/info` 的 `protocol`）。
inline constexpr int kProtocolVersion = 2;

// `GET /info` 的响应体，也是配对 commit 里的 `peer_info`。不含任何密钥。
struct PeerInfo
{
    QString deviceId;
    QString name;
    QString kind;                       // desktop | android
    int protocol = kProtocolVersion;
    QStringList modes;                  // apkg | hub
    QStringList roles;
    int port = 0;                       // 自己的控制面端口
    QStringList kids;                   // 已配对设备的 kid（查表索引，不是密钥）
    qint64 ts = 0;
    int hubPort = 0;
};

// 紧凑 JSON，字段名与桌面 `PeerInfo.to_json()` 一致；键序不是线上契约（对端按名解析）。
QJsonObject peerInfoObject(const PeerInfo &info);
QString peerInfoJson(const PeerInfo &info);

// 容忍未知字段；吃 v1 的字段别名（`id` / `platform` / `sentAt`）。`protocol < 2` 的端
// 只实现了 apkg 累积合并，所以 modes 收成 `["apkg"]`、roles/kids 清空（与桌面 `from_json` 一致）。
// 缺 `device_id`、字段类型不对 → `bad_peer_info`。
bool parsePeerInfo(const QJsonObject &object, PeerInfo *out, QString *error);

struct PairBeginResult
{
    QString pairCode;
    qint64 expiresAt = 0;
    qint64 ttlSecs = 0;
};

struct PairCommitResult
{
    QJsonObject peerInfo; // 本机 /info（对方的响应里要拿它）
    QJsonObject envelope; // 用码派生的临时密钥包裹本机 32B 贡献值
    QString securityCode;
    QString peerId;
};

class PairingSession
{
public:
    // `trust` / `codes` 不归本对象所有，生命周期由调用方保证。
    PairingSession(const PeerInfo &ownInfo, TrustStore *trust, PairCodeBook *codes);

    // 展示端：签发一个 6 位码 + 32B 贡献值（贡献值只进码本，不上网）。
    bool begin(qint64 nowSecs, PairBeginResult *out, QString *error);

    // 展示端：处理 `POST /pair/commit` 的请求体。
    // 顺序是硬规矩（§4.1）：**先 take 烧码，再解包裹**；解包失败也照样烧掉。
    // `pair_code` 认不出 → pair_invalid；已消费 → pair_consumed；过期 → pair_expired；
    // 信封畸形 → bad_envelope；解不开 → decrypt_failed；`peer_info` 缺 device_id → bad_peer_info。
    bool handleCommit(const QJsonObject &request, qint64 nowSecs, PairCommitResult *out, QString *error);

    // 输入端：生成 commit 请求体。`ownContribution` 必须是本机新生成的 32B。
    bool makeCommit(const QString &pairCode, const QByteArray &ownContribution, qint64 nowSecs,
                    QJsonObject *out, QString *error) const;

    // 输入端：解析响应、算出同一个共享密钥、写进互信表。`added_via` 记 `manual`
    // （与桌面 `pair_with` 的 `VIA_MANUAL` 一致；展示端记 `pair`）。
    bool finishCommit(const QString &pairCode, const QByteArray &ownContribution,
                      const QJsonObject &response, qint64 nowSecs, PeerInfo *peerInfo,
                      QString *securityCode, QString *error);

private:
    bool rememberPeer(const PeerInfo &peer, const QByteArray &shared, const QString &kid,
                      const QString &securityCode, const QString &addedVia, qint64 nowSecs,
                      QString *error);

    PeerInfo m_ownInfo;
    TrustStore *m_trust = nullptr;
    PairCodeBook *m_codes = nullptr;
};

} // namespace lansync
