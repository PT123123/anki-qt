#include "lansync_node.h"

#include "anki_backend.h"
#include "lansync_client.h"
#include "lansync_discovery.h"
#include "lansync_server.h"
#include "sched_codec.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>

namespace lansync {

namespace {

constexpr int kHttpPort = 5600;
constexpr qint64 kSafetyNetMs = 10 * 60 * 1000;     // SPEC §8, fixed cadence (no tiers)
constexpr qint64 kWriteDebounceMs = 5000;
constexpr qint64 kMinRoundIntervalMs = 15000;
constexpr qint64 kAutoPairScanMs = 5000;
constexpr qint64 kAutoPairCooldownMs = 60000;
constexpr qint64 kTicketRefreshMarginSecs = 60;
constexpr int kOnlineWindowSecs = 20;

QString deviceKindToString() // the desktop kind literal shared with the announce packets
{
    return QStringLiteral("desktop");
}

QByteArray secretFromHex(const QString &hex)
{
    return QByteArray::fromHex(hex.toUtf8());
}

} // namespace

LanSyncNode::LanSyncNode(QObject *parent)
    : QObject(parent)
{
}

LanSyncNode::~LanSyncNode()
{
    stop();
}

void LanSyncNode::setBackend(AnkiBackend *backend)
{
    m_backend = backend;
}

QString LanSyncNode::deviceId() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_deviceId;
}

bool LanSyncNode::start(const QString &dataDir, int portHint, QString *error)
{
    stop();
    QDir().mkpath(dataDir);
    m_dataDir = dataDir;

    // ---- identity: one device_id per collection directory, forever ----
    const QString identityPath = QDir(dataDir).filePath(QStringLiteral("lansync-identity.json"));
    QFile identityFile(identityPath);
    QJsonObject identity;
    if (identityFile.open(QIODevice::ReadOnly)) {
        identity = QJsonDocument::fromJson(identityFile.readAll()).object();
        identityFile.close();
    }
    m_deviceId = identity.value(QStringLiteral("device_id")).toString();
    if (m_deviceId.isEmpty()) {
        m_deviceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        identity.insert(QStringLiteral("device_id"), m_deviceId);
    }
    m_deviceName = identity.value(QStringLiteral("name")).toString();
    if (m_deviceName.isEmpty()) {
        m_deviceName = QHostInfo::localHostName();
        identity.insert(QStringLiteral("name"), m_deviceName);
    }
    if (identityFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        identityFile.write(QJsonDocument(identity).toJson(QJsonDocument::Compact));
        identityFile.close();
    }

    // ---- trust + pairing stores ----
    m_trust = std::make_unique<TrustStore>(QDir(dataDir).filePath(QStringLiteral("trust.json")));
    m_codes = std::make_unique<PairCodeBook>(QDir(dataDir).filePath(QStringLiteral("pair_codes.json")));
    {
        QVector<Device> devices;
        QString trustError;
        if (!m_trust->load(&devices, &trustError)) {
            if (error) {
                *error = QStringLiteral("互信表读取失败：%1").arg(trustError);
            }
            m_trust.reset();
            m_codes.reset();
            return false;
        }
        m_devices = devices;
    }
    const PeerInfo self = [this, portHint]() {
        PeerInfo info;
        info.deviceId = m_deviceId;
        info.name = m_deviceName;
        info.kind = deviceKindToString();
        info.protocol = kProtocolVersion;
        info.modes = {QStringLiteral("apkg")};
        info.roles = {QStringLiteral("p2p")};
        info.port = portHint == 0 ? kHttpPort : portHint;
        info.ts = QDateTime::currentSecsSinceEpoch();
        return info;
    }();
    m_session = std::make_unique<PairingSession>(self, m_trust.get(), m_codes.get());

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_log.clear();
        m_autoPairRetry.clear();
        m_lastSyncByPeer.clear();
        m_pairTicket.clear();
        m_ticketExpires = 0;
    }

    // ---- HTTP surface + discovery ----
    m_server = new LanSyncServer(this, QDir(dataDir).filePath(QStringLiteral("apkg-tmp")));
    QDir(QDir(dataDir).filePath(QStringLiteral("apkg-tmp"))).mkpath(QStringLiteral("."));
    QString serverError;
    if (!m_server->start(portHint, &serverError)) {
        if (error) {
            *error = serverError;
        }
        delete m_server;
        m_server = nullptr;
        m_trust.reset();
        m_codes.reset();
        m_session.reset();
        return false;
    }
    m_port = m_server->port();

    m_discovery = new LanDiscovery(this);
    QJsonObject announce = peerInfoObject(ownPeerInfoLocked(QDateTime::currentSecsSinceEpoch()));
    announce.insert(QStringLiteral("autopair"), true);
    if (!m_discovery->start(announce, &serverError)) {
        if (error) {
            *error = serverError;
        }
        m_discovery->deleteLater();
        m_discovery = nullptr;
        m_server->stop();
        delete m_server;
        m_server = nullptr;
        m_trust.reset();
        m_codes.reset();
        m_session.reset();
        return false;
    }
    connect(m_discovery, &LanDiscovery::peerSeen, this, &LanSyncNode::peerDiscovered);

    // ---- worker ----
    m_running = true;
    m_stopWorker = false;
    m_worker = std::thread([this]() { workerLoop(); });

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        addLogLocked(QStringLiteral("LAN sync 已启动，端口 %1").arg(m_port));
    }
    emit changed();
    return true;
}

void LanSyncNode::stop()
{
    if (!m_running) {
        return;
    }
    m_stopWorker = true;
    if (m_worker.joinable()) {
        m_worker.join();
    }
    if (m_discovery) {
        m_discovery->stop();
        m_discovery->deleteLater();
        m_discovery = nullptr;
    }
    if (m_server) {
        m_server->stop();
        delete m_server;
        m_server = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_trust.reset();
        m_codes.reset();
        m_session.reset();
        addLogLocked(QStringLiteral("LAN sync 已停止"));
    }
    m_running = false;
    emit changed();
}

void LanSyncNode::noteLocalWrite()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_localWriteAt = now; // atomicity of a 64-bit store is fine for a debounce hint
    m_localDirty = true;
}

void LanSyncNode::runOnceNow()
{
    m_runOnce = true;
}

void LanSyncNode::unpair(const QString &peerId)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_trust->removePeer(peerId, nullptr);
        QVector<Device> devices;
        m_trust->load(&devices, nullptr);
        m_devices = devices;
        addLogLocked(QStringLiteral("已解除配对 %1").arg(peerId));
    }
    emit changed();
}

void LanSyncNode::peerDiscovered(const QJsonObject &peer, const QString &sourceIp, qint64 protocol)
{
    const QString id = peer.value(QStringLiteral("device_id")).toString();
    if (id.isEmpty() || id == m_deviceId || protocol < 2) {
        return;
    }
    Device device;
    device.peerId = id;
    device.name = peer.value(QStringLiteral("name")).toString();
    device.kind = peer.value(QStringLiteral("kind")).toString(QStringLiteral("desktop"));
    device.protocol = int(protocol);
    device.endpoints = {sourceIp + ':' + QString::number(peer.value(QStringLiteral("port")).toInt())};
    device.lastSeen = QDateTime::currentSecsSinceEpoch();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_trust->upsert(device, QDateTime::currentSecsSinceEpoch(), nullptr, nullptr);
        bool mirrored = false;
        for (auto &known : m_devices) {
            if (known.peerId == id) {
                known.name = device.name;
                known.lastSeen = QDateTime::currentSecsSinceEpoch();
                mirrored = true;
            }
        }
        if (!mirrored) {
            m_devices.append(device);
        }
        m_onlineByPeer.insert(id, true);
        // paired peer came online → pull its changes (made while offline).
        // 直连模式下新发现的未配对设备同样立即触发投递（LocalSend 式发现即传）。
        if (device.paired || m_directMode.load()) {
            m_notifyDue = true;
        }
    }
    emit changed();
}

void LanSyncNode::setAutoPairEnabled(bool enabled)
{
    m_autoPairEnabled = enabled;
}

void LanSyncNode::setDirectMode(bool enabled)
{
    m_directMode = enabled;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        addLogLocked(enabled ? QStringLiteral("免配对直连已开启：同网段任意设备可同步（不提供机密性）")
                             : QStringLiteral("免配对直连已关闭：恢复为仅配对设备可同步"));
    }
    emit changed();
}

int LanSyncNode::listenPort() const
{
    return m_discovery ? m_discovery->listenPort() : 0;
}

QString LanSyncNode::progressText() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_progressStep.isEmpty()) {
        return QString();
    }
    return QStringLiteral("%1：%2").arg(m_progressPeer, m_progressStep);
}

QVector<LanSyncNode::PeerView> LanSyncNode::peerViews() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
    QVector<PeerView> out;
    for (const Device &device : m_devices) {
        PeerView view;
        view.id = device.peerId;
        view.name = device.name;
        view.kind = device.kind;
        view.paired = device.paired;
        view.online = nowSecs - device.lastSeen <= kOnlineWindowSecs;
        view.lastSeen = device.lastSeen;
        view.lastSync = m_lastSyncByPeer.value(device.peerId, 0);
        view.securityCode = device.securityCode;
        out.append(view);
    }
    return out;
}

QVector<LanSyncNode::LogLine> LanSyncNode::logLines() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_log;
}

// ---------------- LanServerSink ----------------

QJsonObject LanSyncNode::infoDocument(QString *pairTicket)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
    if (!m_autoPairEnabled) {
        if (pairTicket) {
            *pairTicket = QString();
        }
        return peerInfoObject(ownPeerInfoLocked(nowSecs));
    }
    ensureTicketLocked(nowSecs);
    PeerInfo info = ownPeerInfoLocked(nowSecs);
    for (const Device &device : m_devices) {
        if (device.paired && !device.kid.isEmpty() && !info.kids.contains(device.kid)) {
            info.kids << device.kid;
        }
    }
    if (pairTicket) {
        *pairTicket = m_pairTicket;
    }
    return peerInfoObject(info);
}

QJsonObject LanSyncNode::pairBeginDocument(QString *errorCode)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
    ensureTicketLocked(nowSecs);
    if (m_pairTicket.isEmpty()) {
        if (errorCode) {
            *errorCode = QStringLiteral("internal_error");
        }
        return {};
    }
    PairBeginResult begin;
    if (!m_session->begin(nowSecs, &begin, errorCode)) {
        return {};
    }
    return QJsonObject{{QStringLiteral("pair_code"), begin.pairCode},
                       {QStringLiteral("security_code"), QJsonValue(QJsonValue::Null)},
                       {QStringLiteral("expires_in"), double(begin.ttlSecs)},
                       {QStringLiteral("hint"), QStringLiteral("输入到对端，或由自动配对消费")}};
}

QJsonObject LanSyncNode::pairCommitDocument(const QJsonObject &payload, const QString &sourceIp,
                                            QString *errorCode)
{
    Q_UNUSED(sourceIp);
    std::lock_guard<std::mutex> lock(m_mutex);
    const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
    PairCommitResult result;
    if (!m_session->handleCommit(payload, nowSecs, &result, errorCode)) {
        return {};
    }
    {
        QVector<Device> devices;
        m_trust->load(&devices, nullptr);
        m_devices = devices;
        addLogLocked(QStringLiteral("已配对 %1（安全码 %2，日志备查）").arg(result.peerId, result.securityCode));
    }
    emit changed();
    return QJsonObject{{QStringLiteral("peer_info"), result.peerInfo},
                       {QStringLiteral("envelope"), result.envelope},
                       {QStringLiteral("security_code"), result.securityCode},
                       {QStringLiteral("peer_id"), result.peerId}};
}

QJsonObject LanSyncNode::devicesSyncDocument(const QJsonObject &request, QString *errorCode)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Q_UNUSED(errorCode);
    // public fields only: name/kind/protocol refreshes; addresses and pairing
    // state stay local (SPEC §5)
    const QJsonArray incoming = request.value(QStringLiteral("devices")).toArray();
    bool changed = false;
    for (const auto &value : incoming) {
        const QJsonObject device = value.toObject();
        const QString peerId = device.value(QStringLiteral("peer_id")).toString();
        for (auto &known : m_devices) {
            if (known.peerId == peerId) {
                known.name = device.value(QStringLiteral("name")).toString(known.name);
                known.kind = device.value(QStringLiteral("kind")).toString(known.kind);
                changed = true;
            }
        }
    }
    if (changed) {
        m_trust->save(m_devices, nullptr);
    }
    QJsonArray out;
    const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
    for (const Device &device : m_devices) {
        out.append(QJsonObject{{QStringLiteral("peer_id"), device.peerId},
                               {QStringLiteral("name"), device.name},
                               {QStringLiteral("kind"), device.kind},
                               {QStringLiteral("protocol"), device.protocol},
                               {QStringLiteral("kid"), device.kid},
                               {QStringLiteral("paired"), device.paired},
                               {QStringLiteral("last_seen"), double(device.lastSeen)}});
    }
    return QJsonObject{{QStringLiteral("devices"), out}, {QStringLiteral("now"), double(nowSecs)}};
}

QJsonObject LanSyncNode::roundNotifyDocument(const QString &peerId, const QString &peerName,
                                             QString *errorCode)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Q_UNUSED(errorCode);
    m_notifyDue = true;
    m_notifyPeerId = peerId;
    addLogLocked(QStringLiteral("对端 %1 通知有变更").arg(peerName.isEmpty() ? peerId : peerName));
    emit changed();
    return QJsonObject{{QStringLiteral("queued"), true}};
}

QJsonObject LanSyncNode::stateDocument()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    QJsonArray log;
    for (const LogLine &line : m_log) {
        log.append(QStringLiteral("%1  %2")
                       .arg(QDateTime::fromSecsSinceEpoch(line.at).toString(QStringLiteral("HH:mm:ss")),
                            line.text));
    }
    QJsonObject state{{QStringLiteral("busy"), bool(m_busy)},
                      {QStringLiteral("log"), log}};
    if (!m_progressStep.isEmpty()) {
        state.insert(QStringLiteral("progress"),
                     QJsonObject{{QStringLiteral("peer"), m_progressPeer},
                                 {QStringLiteral("step"), m_progressStep}});
    }
    return state;
}

QByteArray LanSyncNode::secretForKid(const QString &kid)
{
    // §12：公开 kid 只在直连开关打开时放行；关掉后同一份密文立刻失效（fail-closed）。
    if (m_directMode.load() && kid == lansync::directKid()) {
        return lansync::directSecret();
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const Device &device : m_devices) {
        if (device.paired && device.kid == kid) {
            return secretFromHex(device.secretHex);
        }
    }
    return {};
}

bool LanSyncNode::exportCollectionTo(const QString &peerName, const QString &outPath, qint64 *size,
                                     QString *errorCode)
{
    if (!m_backend) {
        if (errorCode) {
            *errorCode = QStringLiteral("internal_error");
        }
        return false;
    }
    if (m_busy.exchange(true)) {
        if (errorCode) {
            *errorCode = QStringLiteral("BUSY");
        }
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_progressPeer = peerName;
        m_progressStep = QStringLiteral("导出整库");
    }
    emit changed();
    QString error;
    const qint64 count = m_backend->exportApkg(outPath, &error);
    m_busy = false;
    if (count < 0) {
        if (errorCode) {
            *errorCode = QStringLiteral("internal_error");
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            addLogLocked(QStringLiteral("导出失败：%1").arg(error));
        }
        emit changed();
        return false;
    }
    if (size) {
        *size = QFile(outPath).size();
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_progressStep = QStringLiteral("传输");
    }
    emit changed();
    return true;
}

bool LanSyncNode::importSpooled(const QString &peerName, const QJsonObject &meta,
                                const QString &spoolPath, qint64 bodyLen, QString *errorCode)
{
    if (!m_backend) {
        if (errorCode) {
            *errorCode = QStringLiteral("internal_error");
        }
        return false;
    }
    if (m_busy.exchange(true)) {
        if (errorCode) {
            *errorCode = QStringLiteral("BUSY");
        }
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_progressPeer = peerName;
        m_progressStep = QStringLiteral("导入整库");
    }
    emit changed();
    QString error;
    if (!m_presetsFetched) {
        m_presets = m_backend->importApkgPresets(&error);
        m_presetsFetched = error.isEmpty();
    }
    const ImportLogCounts counts = m_backend->importApkg(spoolPath, m_presets, &error);
    m_busy = false;
    if (error.isEmpty() && bodyLen > 0 && counts.total() >= 0) {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            addLogLocked(QStringLiteral("导入 %1：%2").arg(peerName).arg(error.isEmpty()
                                                                            ? QStringLiteral("完成")
                                                                            : error));
        }
        emit changed();
        return true;
    }
    if (errorCode) {
        *errorCode = QStringLiteral("internal_error");
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        addLogLocked(QStringLiteral("导入失败：%1").arg(error));
    }
    emit changed();
    return false;
}

// ---------------- worker ----------------

void LanSyncNode::workerLoop()
{
    while (!m_stopWorker) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        if (m_stopWorker) {
            break;
        }
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

        if (nowMs - m_lastScanAt.load() >= kAutoPairScanMs) {
            m_lastScanAt = nowMs;
            autoPairScan(nowMs);
        }

        bool roundDue = m_runOnce.exchange(false);
        bool wantPush = false;
        bool wantPull = false;
        // B22 event-driven: rounds fire on real change events only — no blind
        // full-collection exports on a timer.
        // ① local write (debounced) → push + pull
        if (m_localWriteAt.load() > 0 && nowMs - m_localWriteAt.load() >= kWriteDebounceMs
            && nowMs - m_lastRoundAt.load() >= kMinRoundIntervalMs) {
            roundDue = true;
            wantPush = true;
            wantPull = true;
        }
        // ② peer round/notify → pull its changes
        if (m_notifyDue.exchange(false)) {
            roundDue = true;
            wantPull = true;
        }
        // ③ safety net: a paired peer may have changed while both ends were
        // offline (missed notifies) — pull on a slow cadence
        if (nowMs - m_lastRoundAt.load() >= kSafetyNetMs) {
            roundDue = true;
            wantPull = true;
        }
        if (roundDue && !m_busy && m_backend) {
            runRounds(nowMs, wantPush, wantPull);
        }
    }
}

void LanSyncNode::autoPairScan(qint64 nowMs)
{
    struct Candidate
    {
        QString id, name, ip;
        int port = 0;
    };
    QVector<Candidate> candidates;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        // 直连模式不需要共享密钥，跳过握手，否则会为了已经能用的对端白跑一轮。
        if (!m_autoPairEnabled || m_directMode.load()) {
            return;
        }
        qDebug() << "lansync-scan devices" << m_devices.size() << "self" << m_deviceId;
        for (const Device &device : m_devices) {
            if (device.paired || device.peerId == m_deviceId) {
                continue;
            }
            const qint64 retryAt = m_autoPairRetry.value(device.peerId, 0);
            if (nowMs < retryAt) {
                continue;
            }
            // deterministic single initiator: only the lexicographically
            // smaller device id drives the handshake when both ends can see
            // each other, otherwise a double handshake could mint two
            // different shared secrets and never converge. Manual rows (the
            // user declared this peer; the other end may not know us yet)
            // always initiate.
            const bool manual = device.addedVia == QStringLiteral("manual");
            if (!manual && !(m_deviceId < device.peerId)) {
                continue;
            }
            QString ip;
            int port = 0;
            for (const QString &endpoint : device.endpoints) {
                QString host = endpoint;
                // ::ffff:192.168.x.x mapped-v4 form — inet_pton(AF_INET) rejects it
                if (host.startsWith(QStringLiteral("::ffff:"))) {
                    host = host.mid(7);
                }
                const int colon = host.lastIndexOf(':');
                if (colon > 0) {
                    const int candidatePort = host.mid(colon + 1).toInt();
                    if (candidatePort <= 0) {
                        continue;
                    }
                    ip = host.left(colon);
                    port = candidatePort;
                    if (!ip.startsWith(QStringLiteral("::ffff:"))) {
                        break; // prefer a clean v4 endpoint
                    }
                }
            }
            if (ip.isEmpty() || port <= 0) {
                continue;
            }
            candidates.append({device.peerId, device.name, ip, port});
        }
    }

    for (const Candidate &candidate : candidates) {
        if (m_stopWorker || m_busy) {
            return;
        }
        QJsonObject info;
        QString error;
        if (!httpGetInfo(candidate.ip, candidate.port, &info, &error)) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_autoPairRetry.insert(candidate.id, nowMs + kAutoPairCooldownMs);
            addLogLocked(QStringLiteral("自动配对 %1 探测失败：%2").arg(candidate.name, error));
            emit changed();
            return;
        }
        if (!info.value(QStringLiteral("autopair")).toBool()) {
            continue; // the peer wants manual pairing; leave it alone
        }
        const QString ticket = info.value(QStringLiteral("pair_ticket")).toString();
        if (ticket.isEmpty()) {
            continue;
        }
        Ticket parsed;
        if (!decodeTicket(ticket, &parsed, &error) || parsed.pairCode.isEmpty()
            || parsed.deviceId != candidate.id) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_autoPairRetry.insert(candidate.id, nowMs + kAutoPairCooldownMs);
            addLogLocked(QStringLiteral("自动配对 %1 票据无效：%2").arg(candidate.name, error));
            emit changed();
            continue;
        }

        // ---- the handshake, fully in-band ----
        QByteArray ownContribution = PairCodeBook::generateContribution();
        QJsonObject commit;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            const qint64 nowSecs = nowMs / 1000;
            if (!m_session->makeCommit(parsed.pairCode, ownContribution, nowSecs, &commit, &error)) {
                m_autoPairRetry.insert(candidate.id, nowMs + kAutoPairCooldownMs);
                addLogLocked(QStringLiteral("自动配对 %1 失败：%2").arg(candidate.name, error));
                return;
            }
        }
        LanHttpClient client;
        client.setPeerName(m_deviceName);
        client.setPeerId(m_deviceId);
        QMap<QString, QString> headers;
        headers.insert(QStringLiteral("Content-Type"), QStringLiteral("application/json"));
        const LanHttpResult reply =
            client.request(QStringLiteral("POST"), candidate.ip, candidate.port,
                           QStringLiteral("/pair/commit"), headers,
                           QJsonDocument(commit).toJson(QJsonDocument::Compact), 15000);
        const QJsonObject answer = QJsonDocument::fromJson(reply.body).object();
        if (!reply.ok() || reply.error.isEmpty() == false) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_autoPairRetry.insert(candidate.id, nowMs + kAutoPairCooldownMs);
            const QString code = answer.value(QStringLiteral("error")).toString();
            addLogLocked(QStringLiteral("自动配对 %1 失败：%2")
                             .arg(candidate.name, code.isEmpty() ? reply.error : code));
            return;
        }
        QString securityCode;
        PeerInfo peerInfo;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            const qint64 nowSecs = nowMs / 1000;
            if (!m_session->finishCommit(parsed.pairCode, ownContribution, answer, nowSecs, &peerInfo,
                                         &securityCode, &error)) {
                m_autoPairRetry.insert(candidate.id, nowMs + kAutoPairCooldownMs);
                addLogLocked(QStringLiteral("自动配对 %1 失败：%2").arg(candidate.name, error));
                return;
            }
            QVector<Device> devices;
            m_trust->load(&devices, nullptr);
            m_devices = devices;
            m_autoPairRetry.remove(candidate.id);
            addLogLocked(QStringLiteral("自动配对 %1 完成（安全码 %2，日志备查）")
                             .arg(peerInfo.name.isEmpty() ? candidate.name : peerInfo.name,
                                  securityCode));
        }
        emit changed();
    }
}

void LanSyncNode::runRounds(qint64 nowMs, bool wantPush, bool wantPull)
{
    struct Target
    {
        QString id, name, ip;
        int port = 0;
        QString kid;
        QByteArray secret;
        qint64 lastSync = 0;
    };
    QVector<Target> targets;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const qint64 nowSecs = nowMs / 1000;
        for (const Device &device : m_devices) {
            if ((!device.paired && !m_directMode.load()) || device.peerId == m_deviceId) {
                continue;
            }
            if (nowSecs - device.lastSeen > kOnlineWindowSecs) {
                continue;
            }
            QString ip;
            int port = 0;
            for (const QString &endpoint : device.endpoints) {
                QString host = endpoint;
                if (host.startsWith(QStringLiteral("::ffff:"))) {
                    host = host.mid(7);
                }
                const int colon = host.lastIndexOf(':');
                if (colon > 0) {
                    ip = host.left(colon);
                    port = host.mid(colon + 1).toInt();
                    break;
                }
            }
            if (ip.isEmpty() || port <= 0) {
                continue;
            }
            // "never synced with us" = no successful round recorded yet; a
            // device with lastSeen == 0 was already filtered out above, so the
            // last-sync map is the only reliable source.
            targets.append({device.peerId, device.name, ip, port, device.kid,
                            secretFromHex(device.secretHex),
                            m_lastSyncByPeer.value(device.peerId, 0)});
        }
    }
    if (targets.isEmpty()) {
        m_lastRoundAt = nowMs; // nothing online; the next event tick comes anyway
        return;
    }
    if (!m_presetsFetched && m_backend) {
        QString error;
        m_presets = m_backend->importApkgPresets(&error);
        m_presetsFetched = error.isEmpty();
    }
    for (const Target &target : targets) {
        if (m_stopWorker || m_busy) {
            return;
        }
        roundOne(target.id, target.name, target.ip, target.port, wantPush, wantPull,
                 target.lastSync);
    }
    m_lastRoundAt = QDateTime::currentMSecsSinceEpoch();
}

void LanSyncNode::roundOne(const QString &peerId, const QString &peerName, const QString &ip,
                           int port, bool wantPush, bool wantPull, qint64 peerLastSync)
{
    bool expected = false;
    if (!m_backend || !m_busy.compare_exchange_strong(expected, true)) {
        return;
    }
    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    auto setProgress = [this, &peerName](const QString &step) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_progressPeer = peerName;
        m_progressStep = step;
    };
    emit changed();

    QString error;
    qint64 pushBytes = 0;
    qint64 pullBytes = 0;
    int okLegs = 0;
    QString failure;

    // ---- push: export → POST /apkg/import (envelope in the header) ----
    // B22 media heuristic: routine rounds carry the collection alone; media is
    // included only when the peer never synced or the media folder moved since
    // the last with-media push.
    const bool neverSynced = peerLastSync == 0;
    const bool withMedia = wantPush && (neverSynced || mediaChangedSincePush());
    const QString outPath = QDir(m_dataDir).filePath(QStringLiteral("apkg-push-%1.colpkg")
                                                         .arg(QDateTime::currentMSecsSinceEpoch()));
    if (wantPush) {
        setProgress(withMedia ? QStringLiteral("导出整库（含媒体）") : QStringLiteral("导出收藏"));
        const qint64 exported = m_backend->exportApkgOpt(outPath, withMedia, &error);
        if (exported < 0) {
            failure = QStringLiteral("导出失败：%1").arg(error);
        } else {
            setProgress(QStringLiteral("推送"));
            const QJsonObject meta{{QStringLiteral("profile"), QString()},
                                   {QStringLiteral("bytes"), double(QFile(outPath).size())}};
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
                const Envelope envelope =
                    seal(QJsonDocument(meta).toJson(QJsonDocument::Compact), secretForPeerLocked(peerId),
                         QStringLiteral("apkg/import"), kidForPeerLocked(peerId), nowSecs);
                LanHttpClient client;
                client.setPeerName(m_deviceName);
                client.setPeerId(m_deviceId);
                QMap<QString, QString> headers;
                headers.insert(QStringLiteral("X-Anki-Kid"), kidForPeerLocked(peerId));
                headers.insert(QStringLiteral("X-Anki-Envelope"),
                               QString::fromUtf8(envelopeUrlSafeHeader(envelope)));
                pushBytes = QFile(outPath).size();
                const LanHttpResult reply = client.postFile(ip, port, QStringLiteral("/apkg/import"),
                                                            headers, outPath, 300000);
                if (!reply.ok()) {
                    failure = QStringLiteral("推送失败：%1 %2")
                                  .arg(reply.status)
                                  .arg(QString::fromUtf8(reply.body.left(200)));
                } else {
                    const QJsonObject answer = QJsonDocument::fromJson(reply.body).object();
                    QString openError;
                    Envelope answerEnvelope;
                    if (envelopeFromJson(answer, &answerEnvelope, &openError)) {
                        (void)openEnvelope(answerEnvelope, secretForPeerLocked(peerId),
                                           QStringLiteral("apkg/import"), kidForPeerLocked(peerId),
                                           QDateTime::currentSecsSinceEpoch(), &openError, nullptr);
                        if (openError.isEmpty()) {
                            ++okLegs;
                        } else {
                            failure = QStringLiteral("推送应答失败：%1").arg(openError);
                        }
                    } else {
                        failure = QStringLiteral("推送应答不是信封");
                    }
                }
            }
            QFile::remove(outPath);
        }
    }

    // ---- pull: POST /apkg/export (envelope in the body) → import ----
    if (failure.isEmpty() && wantPull) {
        setProgress(QStringLiteral("拉取"));
        const QString inPath = QDir(m_dataDir).filePath(QStringLiteral("apkg-pull-%1.colpkg")
                                                            .arg(QDateTime::currentMSecsSinceEpoch()));
        Envelope requestEnvelope;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
            requestEnvelope = seal(QByteArrayLiteral("{}"), secretForPeerLocked(peerId),
                                   QStringLiteral("apkg/export"), kidForPeerLocked(peerId), nowSecs);
        }
        const QByteArray exportEnvelopeBody = envelopeJson(requestEnvelope).toUtf8();
        LanHttpClient client;
        client.setPeerName(m_deviceName);
        client.setPeerId(m_deviceId);
        QMap<QString, QString> headers;
        headers.insert(QStringLiteral("X-Anki-Kid"), kidForPeerLocked(peerId));
        const LanHttpResult reply = client.downloadToFile(ip, port, QStringLiteral("/apkg/export"),
                                                          headers, exportEnvelopeBody, inPath,
                                                          600000);
        const QByteArray nonceEcho = reply.headers.value("x-anki-xfer");
        if (!reply.ok()) {
            failure = QStringLiteral("拉取失败：%1 %2 %3")
                          .arg(reply.status)
                          .arg(QString::fromUtf8(reply.body.left(120)),
                               reply.error);
        } else if (nonceEcho != QString::fromUtf8(requestEnvelope.nonce.toBase64())) {
            failure = QStringLiteral("拉取失败：xfer_mismatch");
        } else {
            pullBytes = QFile(inPath).size();
            setProgress(QStringLiteral("导入整库"));
            QString importError;
            const ImportLogCounts counts = m_backend->importApkg(inPath, m_presets, &importError);
            if (importError.isEmpty()) {
                ++okLegs;
            } else {
                failure = QStringLiteral("导入失败：%1").arg(importError);
            }
        }
        QFile::remove(inPath);
    }

    const qint64 millis = QDateTime::currentMSecsSinceEpoch() - started;
    m_busy = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_progressStep.clear();
        if (failure.isEmpty()) {
            m_lastSyncByPeer.insert(peerId, QDateTime::currentSecsSinceEpoch());
            addLogLocked(QStringLiteral("同步 %1 完成（推送 %2 / 拉取 %3 字节，%4 ms）")
                             .arg(peerName)
                             .arg(pushBytes)
                             .arg(pullBytes)
                             .arg(millis));
        } else {
            addLogLocked(QStringLiteral("同步 %1 失败：%2").arg(peerName, failure));
        }
    }
    emit changed();
    if (failure.isEmpty()) {
        // the peer received everything we had; routine pushes stop until the
        // collection or media changes again
        m_localDirty = false;
        if (withMedia) {
            noteMediaPushed();
        }
        // best-effort "I changed too", mirroring the Android engine (§5)
        notifyPeer(peerId, peerName, ip, port);
    }
}

void LanSyncNode::notifyPeer(const QString &peerId, const QString &peerName, const QString &ip,
                             int port)
{
    Envelope envelope;
    QString kid;
    QByteArray secret;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        kid = kidForPeerLocked(peerId);
        secret = secretForPeerLocked(peerId);
    }
    if (secret.isEmpty()) {
        return;
    }
    const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
    envelope = seal(QByteArrayLiteral("{}"), secret, QStringLiteral("round/notify"), kid, nowSecs);
    LanHttpClient client;
    client.setPeerName(m_deviceName);
    client.setPeerId(m_deviceId);
    QMap<QString, QString> headers;
    headers.insert(QStringLiteral("X-Anki-Kid"), kid);
    const LanHttpResult reply =
        client.request(QStringLiteral("POST"), ip, port, QStringLiteral("/round/notify"), headers,
                       envelopeJson(envelope).toUtf8(), 10000);
    Q_UNUSED(reply);
}

// ---------------- private helpers ----------------

void LanSyncNode::ensureTicketLocked(qint64 nowSecs)
{
    if (!m_ticketExpires || nowSecs + kTicketRefreshMarginSecs >= m_ticketExpires) {
        PairBeginResult begin;
        QString error;
        if (m_session->begin(nowSecs, &begin, &error)) {
            const QString localIp = LanDiscovery::localSiteLocalAddresses().value(0, QStringLiteral("127.0.0.1"));
            Ticket ticket;
            ticket.deviceId = m_deviceId;
            ticket.name = m_deviceName;
            ticket.kind = deviceKindToString();
            ticket.host = localIp;
            ticket.port = m_port > 0 ? m_port : kHttpPort;
            ticket.pairCode = begin.pairCode;
            QString encodeError;
            m_pairTicket = encodeTicket(ticket, &encodeError);
            if (!encodeError.isEmpty()) {
                m_pairTicket.clear();
            }
            m_ticketExpires = begin.expiresAt;
        } else {
            m_pairTicket.clear();
        }
    }
}

void LanSyncNode::addLogLocked(const QString &line)
{
    m_log.append({QDateTime::currentSecsSinceEpoch(), line});
    if (m_log.size() > 100) {
        m_log.removeFirst();
    }
}

PeerInfo LanSyncNode::ownPeerInfoLocked(qint64 nowSecs) const
{
    PeerInfo info;
    info.deviceId = m_deviceId;
    info.name = m_deviceName;
    info.kind = deviceKindToString();
    info.protocol = kProtocolVersion;
    info.modes = {QStringLiteral("apkg")};
    info.roles = {QStringLiteral("p2p")};
    info.port = m_port > 0 ? m_port : kHttpPort;
    info.ts = nowSecs;
    return info;
}

QString LanSyncNode::mediaDir() const
{
    return QDir(m_dataDir).filePath(QStringLiteral("media"));
}

// Cheap change signature for the media folder: file count + total bytes.
// A 38k-file walk is ~hundreds of ms and runs once per change-round only.
void LanSyncNode::mediaScanLocked(qint64 *files, qint64 *bytes)
{
    *files = 0;
    *bytes = 0;
    QDir dir(mediaDir());
    const auto entries = dir.entryList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden);
    *files = entries.size();
    qint64 total = 0;
    for (const QString &name : entries) {
        total += QFileInfo(dir.filePath(name)).size();
    }
    *bytes = total;
}

// withMedia for a push to `peer`: full package (media included) only when the
// peer never synced with us or the media folder moved since our last
// with-media push. Routine rounds carry the collection alone (~17 MB).
bool LanSyncNode::mediaChangedSincePush()
{
    qint64 files = 0;
    qint64 bytes = 0;
    mediaScanLocked(&files, &bytes);
    return m_mediaSnapFiles < 0 || files != m_mediaSnapFiles || bytes != m_mediaSnapBytes;
}

void LanSyncNode::noteMediaPushed()
{
    mediaScanLocked(&m_mediaSnapFiles, &m_mediaSnapBytes);
}

QString LanSyncNode::kidForPeerLocked(const QString &peerId) const
{
    const Device *device = nullptr;
    for (const Device &candidate : m_devices) {
        if (candidate.peerId == peerId) {
            device = &candidate;
            break;
        }
    }
    // 未配对（甚至尚未入表）的对端在直连模式下用公开 kid；已配对的对端
    // 仍走协商密钥，避免把既有安全通道降级成公开密钥。
    if (m_directMode.load() && (!device || !device->paired)) {
        return lansync::directKid();
    }
    return device ? device->kid : QString();
}

QByteArray LanSyncNode::secretForPeerLocked(const QString &peerId) const
{
    const Device *device = nullptr;
    for (const Device &candidate : m_devices) {
        if (candidate.peerId == peerId) {
            device = &candidate;
            break;
        }
    }
    if (m_directMode.load() && (!device || !device->paired)) {
        return lansync::directSecret();
    }
    return device ? secretFromHex(device->secretHex) : QByteArray();
}

bool LanSyncNode::httpGetInfo(const QString &ip, int port, QJsonObject *out, QString *error)
{
    LanHttpClient client;
    client.setPeerName(m_deviceName);
    client.setPeerId(m_deviceId);
    const LanHttpResult reply =
        client.request(QStringLiteral("GET"), ip, port, QStringLiteral("/info"), {}, {}, 8000);
    if (reply.status != 200) {
        if (error) {
            *error = QStringLiteral("info %1").arg(reply.status);
        }
        return false;
    }
    const QJsonDocument document = QJsonDocument::fromJson(reply.body);
    if (!document.isObject()) {
        if (error) {
            *error = QStringLiteral("info not json");
        }
        return false;
    }
    *out = document.object();
    return true;
}

} // namespace lansync
