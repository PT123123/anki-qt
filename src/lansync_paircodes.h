#pragma once

#include <QByteArray>
#include <QString>

// 配对码本（docs/lan-sync/SPEC-v2.md §4.1 的**服务端半边**）：签发 / 一次性消费 / 过期清扫。
// 权威语义是 `anki-desktop/lan_sync/store.py` 的 `new_pair_code` / `take_pair_code` /
// `expire_pair_codes`：
//   - 码 = 6 位十进制（零填充），TTL 默认 300 秒；
//   - 码一匹配就烧，然后才解包裹 —— 顺序反过来等于允许同一个活码被反复拿来试不同的密文
//     （§4.1「一次性消费的准确边界」）。`take()` 只负责烧码，**调用方**必须先它再解包；
//   - 认不出的码不写盘，也报 401 `pair_invalid`，与「码错了」同一个答复（不泄露该码是否存在）；
//   - 已消费 → 409 `pair_consumed`；过期 → 410 `pair_expired`，并把该行删掉；
//   - 恰好落在 `expires_at` 上仍算有效（`now > expires_at` 才过期），清扫同理用严格小于。
//
// 与 §7 的已知偏离同互信表：这一版是独立 JSON 侧车（`pair_codes.json`），不是 `sync.db` 里的
// `pair_codes` 表。码本与互信表**分文件**，免得两条写路径踩同一份文件。

namespace lansync {

class PairCodeBook
{
public:
    // 侧车的存储格式版本；与 LAN sync 的线上协议版本无关。
    static constexpr int kSchemaVersion = 1;
    static constexpr int kCodeDigits = 6;
    static constexpr int kContributionBytes = 32;
    static constexpr qint64 kDefaultTtlSecs = 300;

    explicit PairCodeBook(const QString &filePath);

    QString filePath() const { return m_path; }

    // 6 位十进制，拒绝采样去掉取模偏置（与 Python `secrets.randbelow(10**6)` 同性质）。
    static QString generateCode();
    static QByteArray generateContribution();

    // 签发一个码并落盘，`*expiresAt = nowSecs + ttlSecs`。
    // 错误码：bad_code / bad_contribution / bad_ttl / code_exists / read_failed / corrupt /
    // bad_version / write_failed / rename_failed。
    // 同一码在表里还有行（活的、已消费或过期未清扫）就拒绝（code_exists）：覆盖会悄悄作废
    // 另一端的会话。桌面的 SQLite 主键同样拒绝重插，这条是本端照抄的行为而不是新规矩。
    bool issue(const QString &code, const QByteArray &contribution, qint64 nowSecs,
               qint64 *expiresAt, QString *error, qint64 ttlSecs = kDefaultTtlSecs);

    // 一次性消费：成功时 `*contribution` 为 32B 贡献值，且该行已标成已消费并落盘
    // （烧码没落盘就不给贡献值）。失败时先清空 `*contribution`。
    // 错误码：pair_invalid / pair_consumed / pair_expired / read_failed / corrupt / bad_version /
    // write_failed / rename_failed。
    bool take(const QString &code, qint64 nowSecs, QByteArray *contribution, QString *error);

    // 删掉 `expires_at < nowSecs` 的行，返回删掉的条数；读/写失败返回 -1 并写 *error。
    // 文件不存在返回 0 且不创建文件；表读坏了就拒绝，绝不写空表盖掉它。
    int expire(qint64 nowSecs, QString *error);

private:
    QString m_path;
};

} // namespace lansync
