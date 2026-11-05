#include "lansync_store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>

namespace lansync {

namespace {

void setErr(QString *error, const QString &code)
{
    if (error != nullptr) {
        *error = code;
    }
}

// 键序由 QJsonObject 排序输出，**不参与**任何跨端字节对齐——这张表是本机私有状态。
// `src/lansync.cpp` 里那些「键序即协议」的 JSON 是另一回事，别把两套规矩混起来。
QJsonObject deviceJson(const Device &device)
{
    QJsonObject o;
    o.insert(QStringLiteral("peer_id"), device.peerId);
    o.insert(QStringLiteral("name"), device.name);
    o.insert(QStringLiteral("kind"), device.kind);
    o.insert(QStringLiteral("protocol"), device.protocol);
    o.insert(QStringLiteral("endpoints"), QJsonArray::fromStringList(device.endpoints));
    o.insert(QStringLiteral("kid"), device.kid);
    o.insert(QStringLiteral("security_code"), device.securityCode);
    o.insert(QStringLiteral("paired"), device.paired);
    o.insert(QStringLiteral("added_via"), device.addedVia);
    o.insert(QStringLiteral("first_seen"), static_cast<double>(device.firstSeen));
    o.insert(QStringLiteral("last_seen"), static_cast<double>(device.lastSeen));
    o.insert(QStringLiteral("mdns_seen_at"), static_cast<double>(device.mdnsSeenAt));
    o.insert(QStringLiteral("superseded_by"), device.supersededBy);
    o.insert(QStringLiteral("machine_uid"), device.machineUid);
    // 密钥不写进设备行：桌面的理由是「任何 `/devices` 响应都不带密钥」（`store.py` 里独立成
    // `device_secrets` 表），这边把它挪到顶层 `secrets` 段，让「渲染设备列表」这条路拿不到它。
    return o;
}

QString stringField(const QJsonObject &o, const char *key)
{
    return o.value(QLatin1String(key)).toString();
}

qint64 intField(const QJsonObject &o, const char *key)
{
    const QJsonValue value = o.value(QLatin1String(key));
    // 只认 JSON 数字：`"1700000000"` 这种字符串时间戳是写坏了的行，不是能强转的输入。
    if (value.type() != QJsonValue::Double) {
        return 0;
    }
    return static_cast<qint64>(value.toDouble());
}

bool deviceFromJson(const QJsonObject &o, Device *device, QString *error)
{
    const QString peerId = stringField(o, "peer_id");
    if (peerId.isEmpty()) {
        setErr(error, QStringLiteral("bad_peer_id"));
        return false;
    }
    device->peerId = peerId;
    device->name = stringField(o, "name");
    device->kind = stringField(o, "kind");
    device->protocol = static_cast<int>(intField(o, "protocol"));
    for (const QJsonValue &value : o.value(QStringLiteral("endpoints")).toArray()) {
        const QString endpoint = value.toString();
        if (!endpoint.isEmpty()) {
            device->endpoints << endpoint;
        }
    }
    device->kid = stringField(o, "kid");
    device->securityCode = stringField(o, "security_code");
    device->paired = o.value(QStringLiteral("paired")).toBool();
    device->addedVia = stringField(o, "added_via");
    device->firstSeen = intField(o, "first_seen");
    device->lastSeen = intField(o, "last_seen");
    device->mdnsSeenAt = intField(o, "mdns_seen_at");
    device->supersededBy = stringField(o, "superseded_by");
    device->machineUid = stringField(o, "machine_uid");
    // secretHex 不在这里读：它不在设备行里，由 load() 从顶层 `secrets` 段贴回来。
    return true;
}

// 新的在前 + 去重 + 封顶 8（SPEC §4.5）。空串一律丢掉，免得列表里长出空地址。
QStringList mergeEndpoints(const QStringList &fresh, const QStringList &history)
{
    QStringList out;
    for (const QString &endpoint : fresh) {
        if (!endpoint.isEmpty() && !out.contains(endpoint)) {
            out << endpoint;
        }
    }
    for (const QString &endpoint : history) {
        if (!endpoint.isEmpty() && !out.contains(endpoint)) {
            out << endpoint;
        }
    }
    while (out.size() > TrustStore::kMaxEndpoints) {
        out.removeLast();
    }
    return out;
}

} // namespace

TrustStore::TrustStore(const QString &filePath)
    : m_path(filePath)
{
}

bool TrustStore::load(QVector<Device> *out, QString *error) const
{
    if (out == nullptr) {
        setErr(error, QStringLiteral("bad_path"));
        return false;
    }
    out->clear();

    QFile file(m_path);
    if (!file.exists()) {
        // 文件不存在是真的「还没配对过」，与「读坏了」必须分得开——后者一律报错。
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("read_failed"));
        return false;
    }
    const QByteArray raw = file.readAll();
    if (raw.isEmpty()) {
        // 空文件多半是写一半断电，绝不能当成空表：那会把用户的配对历史静默清零。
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
    // 只认当前这一档：过高（别人用新格式写的）和过低（没升上来的）都拒绝，不猜着往下读。
    const qint64 version = intField(root, "v");
    if (root.value(QLatin1String("v")).type() != QJsonValue::Double || version != kSchemaVersion) {
        setErr(error, QStringLiteral("bad_version"));
        return false;
    }
    if (root.value(QLatin1String("devices")).type() != QJsonValue::Array) {
        setErr(error, QStringLiteral("corrupt"));
        return false;
    }
    for (const QJsonValue &value : root.value(QStringLiteral("devices")).toArray()) {
        if (!value.isObject()) {
            setErr(error, QStringLiteral("corrupt"));
            return false;
        }
        Device device;
        // 一条坏行就整表判坏：默默跳过它等于悄悄丢掉一台设备的密钥。
        if (!deviceFromJson(value.toObject(), &device, error)) {
            return false;
        }
        out->append(device);
    }
    const QJsonValue secrets = root.value(QLatin1String("secrets"));
    if (!secrets.isUndefined() && !secrets.isObject()) {
        setErr(error, QStringLiteral("corrupt"));
        return false;
    }
    // 按 peer_id 贴回密钥；段里多出来的（设备已删）不认识就直接丢，下一次 save 也就把它写没了。
    if (secrets.isObject()) {
        const QJsonObject map = secrets.toObject();
        for (Device &device : *out) {
            device.secretHex = map.value(device.peerId).toString();
        }
    }
    return true;
}

bool TrustStore::save(const QVector<Device> &devices, QString *error)
{
    QJsonObject root;
    root.insert(QStringLiteral("v"), static_cast<double>(kSchemaVersion));
    QJsonArray array;
    QJsonObject secrets;
    for (const Device &device : devices) {
        array.append(deviceJson(device));
        if (!device.secretHex.isEmpty()) {
            secrets.insert(device.peerId, device.secretHex);
        }
    }
    root.insert(QStringLiteral("devices"), array);
    root.insert(QStringLiteral("secrets"), secrets);
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);

    const QString dir = QFileInfo(m_path).absolutePath();
    if (!dir.isEmpty() && !QDir().mkpath(dir)) {
        setErr(error, QStringLiteral("write_failed"));
        return false;
    }
    // QSaveFile 先写临时文件再改名进来，旧文件在新文件完整落盘前一直可读（同 card_ir_store 的规矩）。
    QSaveFile file(m_path);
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
        // commit 失败是「写完了但没能换上去」，临时文件由 QSaveFile 自己丢弃。
        setErr(error, QStringLiteral("rename_failed"));
        return false;
    }
    return true;
}

bool TrustStore::upsert(const Device &device, qint64 nowSecs, Device *merged, QString *error)
{
    if (device.peerId.isEmpty()) {
        setErr(error, QStringLiteral("bad_peer_id"));
        return false;
    }
    QVector<Device> all;
    if (!load(&all, error)) {
        return false;
    }

    Device entry = device;
    entry.endpoints = mergeEndpoints(device.endpoints, QStringList());
    for (Device &existing : all) {
        if (existing.peerId != device.peerId) {
            continue;
        }
        // 换 IP / 重复发现**不许**把已经配好的设备退回未配对，也不许重置 first_seen（SPEC §4.5）。
        entry.paired = existing.paired || device.paired;
        if (entry.firstSeen == 0) {
            entry.firstSeen = existing.firstSeen != 0 ? existing.firstSeen : nowSecs;
        }
        if (existing.addedVia == QLatin1String("manual")) {
            entry.addedVia = existing.addedVia; // 手输的来历粘住，不被自动发现覆盖
        } else if (entry.addedVia.isEmpty()) {
            entry.addedVia = existing.addedVia;
        }
        entry.endpoints = mergeEndpoints(device.endpoints, existing.endpoints);
        if (entry.kid.isEmpty()) {
            entry.kid = existing.kid;
        }
        if (entry.securityCode.isEmpty()) {
            entry.securityCode = existing.securityCode;
        }
        if (entry.secretHex.isEmpty()) {
            entry.secretHex = existing.secretHex;
        }
        if (entry.machineUid.isEmpty()) {
            entry.machineUid = existing.machineUid;
        }
        if (entry.mdnsSeenAt == 0) {
            entry.mdnsSeenAt = existing.mdnsSeenAt;
        }
        if (entry.supersededBy.isEmpty()) {
            entry.supersededBy = existing.supersededBy;
        }
        if (existing.lastSeen > entry.lastSeen) {
            entry.lastSeen = existing.lastSeen;
        }
        break;
    }
    if (entry.lastSeen < nowSecs) {
        entry.lastSeen = nowSecs;
    }

    bool replaced = false;
    for (Device &row : all) {
        if (row.peerId != device.peerId) {
            continue;
        }
        row = entry;
        replaced = true;
        break;
    }
    if (!replaced) {
        if (entry.firstSeen == 0) {
            entry.firstSeen = nowSecs;
        }
        all.append(entry);
    }
    if (!save(all, error)) {
        return false;
    }
    if (merged != nullptr) {
        *merged = entry;
    }
    return true;
}

bool TrustStore::touch(const QString &peerId, const QString &endpoint, qint64 nowSecs, bool viaMdns,
                       QString *error)
{
    QVector<Device> all;
    if (!load(&all, error)) {
        return false;
    }
    for (Device &row : all) {
        if (row.peerId != peerId) {
            continue;
        }
        row.endpoints = mergeEndpoints(QStringList{endpoint}, row.endpoints);
        if (nowSecs > row.lastSeen) {
            row.lastSeen = nowSecs;
        }
        if (viaMdns) {
            row.mdnsSeenAt = nowSecs;
        }
        return save(all, error);
    }
    setErr(error, QStringLiteral("not_found"));
    return false;
}

bool TrustStore::find(const QString &peerId, Device *out) const
{
    QVector<Device> all;
    QString error;
    if (!load(&all, &error)) {
        return false;
    }
    for (const Device &row : all) {
        if (row.peerId == peerId) {
            if (out != nullptr) {
                *out = row;
            }
            return true;
        }
    }
    return false;
}

bool TrustStore::pairedDevices(QVector<Device> *out) const
{
    if (out == nullptr) {
        return false;
    }
    QVector<Device> all;
    QString error;
    if (!load(&all, &error)) {
        out->clear();
        return false;
    }
    out->clear();
    for (const Device &row : all) {
        if (row.paired) {
            out->append(row);
        }
    }
    return true;
}

bool TrustStore::removePeer(const QString &peerId, QString *error)
{
    QVector<Device> all;
    if (!load(&all, error)) {
        return false;
    }
    QVector<Device> kept;
    bool removed = false;
    for (const Device &row : all) {
        if (row.peerId == peerId) {
            removed = true;
            continue;
        }
        kept.append(row);
    }
    if (!removed) {
        // 删不存在的行为成功（同 CardIrStore::removeIr），重复点删除不该弹错误。
        return true;
    }
    return save(kept, error);
}

bool TrustStore::markSuperseded(const QString &oldPeerId, const QString &newPeerId, QString *error)
{
    if (newPeerId.isEmpty()) {
        setErr(error, QStringLiteral("bad_peer_id"));
        return false;
    }
    QVector<Device> all;
    if (!load(&all, error)) {
        return false;
    }
    bool changed = false;
    for (Device &row : all) {
        if (row.peerId != oldPeerId) {
            continue;
        }
        row.supersededBy = newPeerId;
        changed = true;
        break;
    }
    if (!changed) {
        setErr(error, QStringLiteral("not_found"));
        return false;
    }
    // 只贴指针，不删旧行也不折叠密钥：归并要人在界面上确认（SPEC §4.5）。
    return save(all, error);
}

} // namespace lansync
