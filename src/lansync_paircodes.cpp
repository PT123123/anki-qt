#include "lansync_paircodes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QVector>

namespace lansync {

namespace {

void setErr(QString *error, const QString &code)
{
    if (error != nullptr) {
        *error = code;
    }
}

struct Entry
{
    QString code;
    QByteArray contribution;
    qint64 createdAt = 0;
    qint64 expiresAt = 0;
    bool consumed = false;
};

bool isSixDigits(const QString &code)
{
    if (code.size() != PairCodeBook::kCodeDigits) {
        return false;
    }
    for (const QChar ch : code) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            return false;
        }
    }
    return true;
}

QJsonObject entryJson(const Entry &entry)
{
    QJsonObject o;
    o.insert(QStringLiteral("code"), entry.code);
    o.insert(QStringLiteral("contribution"), QString::fromLatin1(entry.contribution.toBase64()));
    o.insert(QStringLiteral("created_at"), static_cast<double>(entry.createdAt));
    o.insert(QStringLiteral("expires_at"), static_cast<double>(entry.expiresAt));
    o.insert(QStringLiteral("consumed"), entry.consumed);
    return o;
}

qint64 intField(const QJsonObject &o, const char *key)
{
    const QJsonValue value = o.value(QLatin1String(key));
    // 只认 JSON 数字：字符串时间戳是写坏了的行，不是能强转的输入（同互信表）。
    if (value.type() != QJsonValue::Double) {
        return 0;
    }
    return static_cast<qint64>(value.toDouble());
}

bool entryFromJson(const QJsonObject &o, Entry *entry)
{
    const QString code = o.value(QStringLiteral("code")).toString();
    if (!isSixDigits(code)) {
        return false;
    }
    const QJsonValue contribution = o.value(QStringLiteral("contribution"));
    if (!contribution.isString()) {
        return false;
    }
    // 严格解码：`fromBase64` 默认会静默吞掉非法字符，坏行会变成一串看着合法的短字节。
    const QByteArray::FromBase64Result decoded = QByteArray::fromBase64Encoding(
        contribution.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.size() != PairCodeBook::kContributionBytes) {
        return false;
    }
    if (o.value(QStringLiteral("created_at")).type() != QJsonValue::Double
        || o.value(QStringLiteral("expires_at")).type() != QJsonValue::Double
        || !o.value(QStringLiteral("consumed")).isBool()) {
        return false;
    }
    entry->code = code;
    entry->contribution = decoded.decoded;
    entry->createdAt = intField(o, "created_at");
    entry->expiresAt = intField(o, "expires_at");
    entry->consumed = o.value(QStringLiteral("consumed")).toBool();
    return true;
}

// 文件不存在是真的「还没签发过」；读坏了 / 版本不认识一律报错，绝不给出空表。
bool loadEntries(const QString &path, QVector<Entry> *out, QString *error)
{
    out->clear();
    QFile file(path);
    if (!file.exists()) {
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("read_failed"));
        return false;
    }
    const QByteArray raw = file.readAll();
    if (raw.isEmpty()) {
        setErr(error, QStringLiteral("corrupt"));
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        setErr(error, QStringLiteral("corrupt"));
        return false;
    }
    const QJsonObject root = doc.object();
    if (root.value(QLatin1String("v")).type() != QJsonValue::Double
        || intField(root, "v") != PairCodeBook::kSchemaVersion) {
        setErr(error, QStringLiteral("bad_version"));
        return false;
    }
    if (root.value(QLatin1String("codes")).type() != QJsonValue::Array) {
        setErr(error, QStringLiteral("corrupt"));
        return false;
    }
    for (const QJsonValue &value : root.value(QStringLiteral("codes")).toArray()) {
        if (!value.isObject()) {
            setErr(error, QStringLiteral("corrupt"));
            return false;
        }
        Entry entry;
        // 一条坏行就整表判坏：跳过它等于悄悄少一个活码，配对会凭空 `pair_invalid`。
        if (!entryFromJson(value.toObject(), &entry)) {
            setErr(error, QStringLiteral("corrupt"));
            return false;
        }
        for (const Entry &existing : *out) {
            if (existing.code == entry.code) {
                setErr(error, QStringLiteral("corrupt")); // 同一个码两行，消费哪一行都说不清
                return false;
            }
        }
        out->append(entry);
    }
    return true;
}

bool saveEntries(const QString &path, const QVector<Entry> &entries, QString *error)
{
    QJsonArray array;
    for (const Entry &entry : entries) {
        array.append(entryJson(entry));
    }
    QJsonObject root;
    root.insert(QStringLiteral("v"), static_cast<double>(PairCodeBook::kSchemaVersion));
    root.insert(QStringLiteral("codes"), array);
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);

    const QString dir = QFileInfo(path).absolutePath();
    if (!dir.isEmpty() && !QDir().mkpath(dir)) {
        setErr(error, QStringLiteral("write_failed"));
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        setErr(error, QStringLiteral("write_failed"));
        return false;
    }
    if (file.write(payload) != payload.size()) {
        file.cancelWriting();
        setErr(error, QStringLiteral("write_failed"));
        return false;
    }
    if (!file.commit()) {
        setErr(error, QStringLiteral("rename_failed"));
        return false;
    }
    return true;
}

} // namespace

PairCodeBook::PairCodeBook(const QString &filePath)
    : m_path(filePath)
{
}

QString PairCodeBook::generateCode()
{
    // 2^32 不是 10^6 的整数倍，直接取模会让低号段略占便宜；丢掉尾部余数再取模。
    constexpr quint32 kLimit = 4'294'000'000u; // 4294 * 10^6 <= 2^32
    quint32 value = 0;
    do {
        value = QRandomGenerator::system()->generate();
    } while (value >= kLimit);
    return QStringLiteral("%1").arg(value % 1'000'000u, kCodeDigits, 10, QLatin1Char('0'));
}

QByteArray PairCodeBook::generateContribution()
{
    QByteArray bytes(kContributionBytes, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(bytes.data()),
                                          kContributionBytes / 4);
    return bytes;
}

bool PairCodeBook::issue(const QString &code, const QByteArray &contribution, qint64 nowSecs,
                         qint64 *expiresAt, QString *error, qint64 ttlSecs)
{
    if (!isSixDigits(code)) {
        setErr(error, QStringLiteral("bad_code"));
        return false;
    }
    if (contribution.size() != kContributionBytes) {
        setErr(error, QStringLiteral("bad_contribution"));
        return false;
    }
    if (ttlSecs <= 0) {
        setErr(error, QStringLiteral("bad_ttl"));
        return false;
    }
    QVector<Entry> entries;
    if (!loadEntries(m_path, &entries, error)) {
        return false;
    }
    for (const Entry &entry : entries) {
        if (entry.code == code) {
            setErr(error, QStringLiteral("code_exists"));
            return false;
        }
    }
    Entry entry;
    entry.code = code;
    entry.contribution = contribution;
    entry.createdAt = nowSecs;
    entry.expiresAt = nowSecs + ttlSecs;
    entries.append(entry);
    if (!saveEntries(m_path, entries, error)) {
        return false;
    }
    if (expiresAt != nullptr) {
        *expiresAt = entry.expiresAt;
    }
    return true;
}

bool PairCodeBook::take(const QString &code, qint64 nowSecs, QByteArray *contribution, QString *error)
{
    if (contribution != nullptr) {
        contribution->clear();
    }
    // 形状不对的码不可能匹配上任何会话：不读盘、不写盘，照样报 pair_invalid。
    if (!isSixDigits(code)) {
        setErr(error, QStringLiteral("pair_invalid"));
        return false;
    }
    QVector<Entry> entries;
    if (!loadEntries(m_path, &entries, error)) {
        return false;
    }
    for (int i = 0; i < entries.size(); ++i) {
        const Entry &entry = entries.at(i);
        if (entry.code != code) {
            continue;
        }
        // 检查顺序与桌面一致：已消费先于过期（回收站里的码永远答 pair_consumed）。
        if (entry.consumed) {
            setErr(error, QStringLiteral("pair_consumed"));
            return false;
        }
        if (nowSecs > entry.expiresAt) {
            entries.removeAt(i);
            if (!saveEntries(m_path, entries, error)) {
                return false;
            }
            setErr(error, QStringLiteral("pair_expired"));
            return false;
        }
        // 先落盘烧掉，再把贡献值交出去：写盘失败就当没消费成功，调用方也不会去解包裹。
        entries[i].consumed = true;
        if (!saveEntries(m_path, entries, error)) {
            return false;
        }
        if (contribution != nullptr) {
            *contribution = entry.contribution;
        }
        return true;
    }
    setErr(error, QStringLiteral("pair_invalid"));
    return false;
}

int PairCodeBook::expire(qint64 nowSecs, QString *error)
{
    QVector<Entry> entries;
    if (!loadEntries(m_path, &entries, error)) {
        return -1;
    }
    QVector<Entry> kept;
    kept.reserve(entries.size());
    for (const Entry &entry : entries) {
        if (entry.expiresAt < nowSecs) {
            continue;
        }
        kept.append(entry);
    }
    const int removed = entries.size() - kept.size();
    if (removed == 0) {
        // 没有可删的就不碰文件：别让一次定时清扫在用户目录里刷新 mtime、更别凭空建文件。
        return 0;
    }
    if (!saveEntries(m_path, kept, error)) {
        return -1;
    }
    return removed;
}

} // namespace lansync
