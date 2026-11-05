#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

#include "lansync.h"

// 局域网同步的互信表（docs/lan-sync/SPEC-v2.md §4.5）。
//
// 权威实现是 `anki-desktop/lan_sync/store.py`：`<profile>/lansync/sync.db`（SQLite，SPEC §7），
// 设备在 `devices`、密钥在**单独的** `device_secrets` 表。这里**故意不落进 `collection.anki21b`**：
// 库的 schema、apkg 格式与官方 sync 协议都是本项目的禁区，而且这张表是**本机私有状态**（密钥、
// 地址历史），不该跟着牌库同步走。
//
// 与 §7 的**已知偏离**：这一版存的是独立 JSON 侧车而不是 SQLite。这张表不参与任何跨端字节对账
// （互操作由 `vectors.json` 管），所以偏离不影响协议；要改成 SQLite（`Qt6::Sql` + 出包多带
// `qsqlite.dll`）请先定口径，别在竖切里悄悄换介质。**但 §7 的设计意图照抄了**：密钥不进设备行，
// 单独放一段，界面上的「设备列表」拿不到它（桌面的理由是任何 `/devices` 响应都不带密钥）。
//
// 共享密钥以十六进制明文存在这个文件里。这一点与桌面端一致（sqlite 那一列同样是明文），
// 保护的边界是「文件系统的用户隔离」，不是「加密自己」——密钥一旦进密码学存储就需要一个
// 本机解得开的钥匙，而局域网配对的威胁模型（SPEC §4.1）里，偷走这台机器的磁盘已经算彻底沦陷。

namespace lansync {

// 一条已配对/已见过的设备。字段名与 SPEC §4.5 的列名一一对应。
struct Device
{
    QString peerId;          // 对端的 device_id（= 表主键）
    QString name;            // 仅展示
    QString kind;            // desktop | android
    int protocol = 0;        // 对端报告的协议版本（SPEC §9 的 `v`）
    QStringList endpoints;   // "host:port"，**新的在前**，最多 kMaxEndpoints 个
    QString kid;             // §4.1 的配对标识
    QString securityCode;    // §4.1 的人工核对码
    bool paired = false;     // 只有走完配对流程才是 true
    QString addedVia;        // pair_qr | manual | mdns | announce
    qint64 firstSeen = 0;    // 整秒；一旦写下不再重置
    qint64 lastSeen = 0;
    qint64 mdnsSeenAt = 0;   // 0 = 从没被 mDNS 宣告过
    QString supersededBy;    // 重装换了 device_id 时指向新 id；**不自动折叠**
    QString machineUid;      // 归并提示用（桌面=机器 uid，安卓=安装标识）
    QString secretHex;       // §4.1 协商出的共享密钥（64 位十六进制）；落盘走独立段，不进设备行
};

class TrustStore
{
public:
    // 所有 `*error` 出参写的是**错误码**（read_failed / corrupt / bad_version / write_failed /
    // rename_failed / not_found / bad_peer_id），与 `lansync::openEnvelope` 同风格：界面按码选文案。
    // 侧车的存储格式版本；与 LAN sync 的**线上协议**版本无关，别混用。
    static constexpr int kSchemaVersion = 1;
    // SPEC §4.5：换 IP 保留历史行，endpoints 最多留 8 个，新地址在前。
    static constexpr int kMaxEndpoints = 8;

    explicit TrustStore(const QString &filePath);

    QString filePath() const { return m_path; }

    /// 整表读入。文件不存在 → 返回 true 且 *out 为空（真的没配对过）。
    /// JSON 坏了 / 版本不认识 / 顶层形状不对 → 返回 false 并写 *error，**绝不**给出空表。
    bool load(QVector<Device> *out, QString *error) const;

    /// 整表写出：临时文件 + 原子改名。失败返回 false。
    bool save(const QVector<Device> &devices, QString *error);

    /// 按 §4.5 的合并规则插入或更新一条设备，然后落盘。
    ///  - 已有同 `peerId`：`paired` 与 `firstSeen` **不重置**（除非这次真的是配对成功）；
    ///  - `endpoints` 去重后新地址在前，超出 8 个丢最旧的；
    ///  - `addedVia`：`manual` 粘住，不被自动发现（`mdns` / `announce` / `pair_qr` 之外的来源）覆盖。
    /// 返回合并后的那一条。
    bool upsert(const Device &device, qint64 nowSecs, Device *merged, QString *error);

    /// 只更新「见过」：地址、lastSeen（可选 mdnsSeenAt），不动 paired / firstSeen / addedVia。
    /// 找不到该 peerId 时返回 false（不新建一条未配对记录）。
    bool touch(const QString &peerId, const QString &endpoint, qint64 nowSecs, bool viaMdns, QString *error);

    bool find(const QString &peerId, Device *out) const;

    /// 已配对设备（界面列表用：未配对的候选行不该出现在「我的设备」里）。
    bool pairedDevices(QVector<Device> *out) const;

    bool removePeer(const QString &peerId, QString *error);

    /// 重装导致 device_id 变化：旧行的 `superseded_by` 指向新 id 并落盘。
    /// **不做任何自动归并**——归并要人确认（SPEC §4.5）。
    bool markSuperseded(const QString &oldPeerId, const QString &newPeerId, QString *error);

private:
    QString m_path;
};

} // namespace lansync
