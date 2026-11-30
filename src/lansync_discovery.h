#pragma once

#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>

class QNetworkDatagram;

namespace lansync {

struct PeerInfo;

/// SPEC-v2 §3 discovery over UDP broadcast (the mDNS-free path, enough for a
/// single subnet; the Android end registers NSD *and* broadcasts, so a C++
/// peer is reachable by the broadcast leg alone).
///
/// Packet shape (LanProtocol.encodeAnnounce on Android): `"<magic> <compact
/// JSON of the peer info>"` UTF-8. A v2 device announces twice (v2 magic +
/// legacy v1 magic); the C++ end announces the v2 packet only. The receiving
/// socket's source address is the truth — whatever the packet says about its
/// own address is ignored (VPN/multi-NIC self-reports are wrong).
class LanDiscovery : public QObject
{
    Q_OBJECT

public:
    explicit LanDiscovery(QObject *parent = nullptr);

    /// Announces `self` every announceMs and listens on UDP_PORT for peers.
    /// self is the full v2 peer info JSON (device_id/name/port/kind/...).
    bool start(const QJsonObject &selfInfo, QString *error);
    void stop();
    bool listening() const;
    /// Actual bound listen port. Normally 46000; may be 46001/46002 when the
    /// protocol port is squatted by an unrelated process (broadcasts still go
    /// to the fixed 46000 so peers need no code change).
    int listenPort() const;

    /// One announce packet to an explicit target without touching the listen
    /// socket (so a test's second instance never steals the shared UDP port).
    /// `packet` comes from encodeAnnounceV2; empty = the current self packet.
    qint64 sendAnnounceTo(const QString &targetIp, int port, const QByteArray &packet = {});

    /// `"<magic> <json>"` for the v2 magic.
    static QByteArray encodeAnnounceV2(const QJsonObject &v2Info);
    /// Accepts both magics; v1 packets decode into the v1 alias keys.
    static bool decodeAnnounce(const QByteArray &packet, QJsonObject *out, QString *magicOut);

    static QStringList localSiteLocalAddresses();
    static QStringList broadcastTargetsFor(const QString &localIp);

signals:
    void peerSeen(const QJsonObject &peerInfo, const QString &sourceIp, qint64 protocol);

private slots:
    void announceOnce();
    void readPending();

private:
    QUdpSocket m_announceSocket;
    QUdpSocket m_listenSocket;
    QTimer m_timer;
    QJsonObject m_self;
    QByteArray m_packet;
    int m_announceMs = 5000;
};

} // namespace lansync
