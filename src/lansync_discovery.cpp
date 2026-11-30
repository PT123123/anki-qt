#include "lansync_discovery.h"

#include "lansync.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkDatagram>
#include <QNetworkInterface>

#include <cstring>

namespace lansync {

namespace {

constexpr int kUdpPort = 46000;
// 协议端口也可能被**别的**程序占住（实测 aw-server 用 --port 5600 时还占着
// UDP 46000，且没开 SO_REUSEADDR）。向后退让 2 个端口重试；广播目标始终是
// 协议固定的 kUdpPort，所以对端照旧能在 46000 收到公告，不需要改一行代码。
constexpr int kUdpPortFallback = 2;
constexpr int kAnnounceIntervalMs = 5000;
const char *const kMagicV2 = "ANKI-LAN/2";
const char *const kMagicV1 = "ANKIPLUS-LAN/1";

bool isAcceptablePort(const QJsonValue &value)
{
    const int port = value.toInt(0);
    return port >= 1 && port <= 65535;
}

} // namespace

LanDiscovery::LanDiscovery(QObject *parent)
    : QObject(parent)
{
    m_timer.setInterval(kAnnounceIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &LanDiscovery::announceOnce);
    connect(&m_listenSocket, &QUdpSocket::readyRead, this, &LanDiscovery::readPending);
}

bool LanDiscovery::start(const QJsonObject &selfInfo, QString *error)
{
    stop();
    m_self = selfInfo;
    m_packet = encodeAnnounceV2(selfInfo);

    QString lastError;
    bool bound = false;
    for (int candidate = kUdpPort; candidate <= kUdpPort + kUdpPortFallback; ++candidate) {
        m_listenSocket.close();
        if (m_listenSocket.bind(quint16(candidate),
                                QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
            bound = true;
            break;
        }
        lastError = m_listenSocket.errorString();
    }
    if (!bound) {
        if (error) {
            *error = QStringLiteral("UDP %1–%2 监听失败：%3")
                         .arg(kUdpPort)
                         .arg(kUdpPort + kUdpPortFallback)
                         .arg(lastError);
        }
        return false;
    }

    // announce immediately, then every interval; broadcast targets are
    // recomputed each time so a NIC/address change heals itself
    announceOnce();
    m_timer.start();
    return true;
}

void LanDiscovery::stop()
{
    m_timer.stop();
    m_listenSocket.close();
    m_announceSocket.close();
}

bool LanDiscovery::listening() const
{
    return m_listenSocket.state() == QAbstractSocket::BoundState;
}

int LanDiscovery::listenPort() const
{
    return m_listenSocket.state() == QAbstractSocket::BoundState
               ? static_cast<int>(m_listenSocket.localPort())
               : 0;
}

qint64 LanDiscovery::sendAnnounceTo(const QString &targetIp, int port, const QByteArray &packet)
{
    const QByteArray bytes = packet.isEmpty() ? m_packet : packet;
    if (bytes.isEmpty()) {
        return -1;
    }
    return m_announceSocket.writeDatagram(bytes, QHostAddress(targetIp), quint16(port));
}

void LanDiscovery::announceOnce()
{
    // re-derive the announce packet each tick: `ts` must stay fresh or a peer
    // could mistake us for a stale row
    m_packet = encodeAnnounceV2(m_self);
    const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
    QSet<QString> sentTargets;
    for (const QNetworkInterface &interface : interfaces) {
        if (!(interface.flags() & QNetworkInterface::CanBroadcast)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : interface.addressEntries()) {
            const QHostAddress address = entry.ip();
            if (!isSiteLocalIpv4(address.toString())) {
                continue;
            }
            for (const QString &target : broadcastTargetsFor(address.toString())) {
                if (sentTargets.contains(target)) {
                    continue;
                }
                m_announceSocket.writeDatagram(m_packet, QHostAddress(target), kUdpPort);
                sentTargets.insert(target);
            }
        }
    }
    if (sentTargets.isEmpty()) {
        // no site-local address (offline): stay silent rather than lie, per §3
        return;
    }
}

void LanDiscovery::readPending()
{
    while (m_listenSocket.hasPendingDatagrams()) {
        QNetworkDatagram datagram = m_listenSocket.receiveDatagram(4096);
        const QHostAddress sender = datagram.senderAddress();
        if (sender.isNull()) {
            continue;
        }
        QJsonObject peer;
        QString magic;
        if (!decodeAnnounce(datagram.data(), &peer, &magic)) {
            continue;
        }
        // the packet's self-reported address is untrustworthy; the socket
        // source is the truth (§3). A v1 packet says nothing about protocol 2.
        const qint64 protocol = magic == kMagicV2 ? 2 : 1;
        peer.insert(QStringLiteral("__source_ip"), sender.toString());
        emit peerSeen(peer, sender.toString(), protocol);
    }
}

QByteArray LanDiscovery::encodeAnnounceV2(const QJsonObject &v2Info)
{
    return QByteArray(kMagicV2) + ' ' + QJsonDocument(v2Info).toJson(QJsonDocument::Compact);
}

bool LanDiscovery::decodeAnnounce(const QByteArray &packet, QJsonObject *out, QString *magicOut)
{
    const QByteArray text = packet.trimmed();
    QString magic;
    int jsonStart = -1;
    if (text.startsWith(QByteArray(kMagicV2) + ' ')) {
        magic = kMagicV2;
        jsonStart = int(strlen(kMagicV2)) + 1;
    } else if (text.startsWith(QByteArray(kMagicV1) + ' ')) {
        magic = kMagicV1;
        jsonStart = int(strlen(kMagicV1)) + 1;
    } else {
        return false;
    }
    const QJsonDocument document = QJsonDocument::fromJson(text.mid(jsonStart));
    if (!document.isObject()) {
        return false;
    }
    QJsonObject object = document.object();
    // both shapes carry an id and a sane port; anything else is noise
    if (object.value(QStringLiteral("id")).toString().isEmpty()
        && object.value(QStringLiteral("device_id")).toString().isEmpty()) {
        return false;
    }
    if (!isAcceptablePort(object.value(QStringLiteral("port")))) {
        return false;
    }
    // protocol agreement: a v2 packet must say protocol 2, a v1 packet 1
    const int claimed = object.value(QStringLiteral("protocol")).toInt(-1);
    if (magic == kMagicV2 && claimed != 2) {
        return false;
    }
    if (magic == kMagicV1 && claimed != 1) {
        return false;
    }
    if (magicOut) {
        *magicOut = magic;
    }
    if (out) {
        *out = object;
    }
    return true;
}

QStringList LanDiscovery::localSiteLocalAddresses()
{
    QStringList out;
    const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &interface : interfaces) {
        if (!(interface.flags() & QNetworkInterface::IsUp)
            || !(interface.flags() & QNetworkInterface::IsRunning)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : interface.addressEntries()) {
            const QString address = entry.ip().toString();
            if (isSiteLocalIpv4(address) && !out.contains(address)) {
                out << address;
            }
        }
    }
    return out;
}

QStringList LanDiscovery::broadcastTargetsFor(const QString &localIp)
{
    QStringList out{QStringLiteral("255.255.255.255")};
    // subnet directed broadcast: 192.168.1.20 -> 192.168.1.255 (the common
    // /24 home case; anything else still gets the global broadcast)
    const QStringList parts = localIp.split('.');
    if (parts.size() == 4) {
        bool ok = true;
        for (const QString &part : parts) {
            part.toInt(&ok);
            if (!ok) {
                ok = false;
                break;
            }
        }
        if (ok) {
            out << parts[0] + '.' + parts[1] + '.' + parts[2] + ".255";
        }
    }
    return out;
}

} // namespace lansync
