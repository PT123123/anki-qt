#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>
#include <memory>
#include <mutex>

#include "lansync_paircodes.h"
#include "lansync_pairing.h"
#include "lansync_server.h"
#include "lansync_store.h"

class AnkiBackend;

namespace lansync {

/// B17/B18 coordinator: identity, trust store, the standing pairing ticket,
/// UDP discovery, the auto-pair scan and the fixed-schedule apkg rounds.
///
/// Zero-config contract (single user, home LAN): once started, the node
/// announces itself, auto-pairs with any peer that also advertises
/// `autopair`, and syncs every 60 s plus on local writes and /round/notify.
/// No pairing code, no interval tiers. Manual code/QR pairing stays available
/// through the same sink routes (pair/begin + pair/commit).
///
/// Threading: the server's connection threads and the worker thread both call
/// sink methods; every trust/pairing access goes through m_mutex. The worker
/// performs all outbound HTTP with blocking sockets created in its own thread.
class LanSyncNode : public QObject, public LanServerSink
{
    Q_OBJECT

public:
    explicit LanSyncNode(QObject *parent = nullptr);
    ~LanSyncNode() override;

    /// May be null (transport-only tests): without a backend the apkg legs
    /// answer `internal_error` and rounds are skipped.
    void setBackend(AnkiBackend *backend);
    bool start(const QString &dataDir, int portHint, QString *error);
    void stop();
    bool running() const { return m_running; }
    int port() const { return m_port; }
    QString deviceId() const;

    void noteLocalWrite();      // 5 s debounce / 15 s min interval
    void runOnceNow();          // sync every paired peer on the next tick
    void unpair(const QString &peerId);
    bool isBusy() const { return m_busy; }
    QString progressText() const;

    /// Discovery hook: LanDiscovery's peerSeen signal lands here, and the
    /// transport test drives the same path directly (source IP is the truth).
    void peerDiscovered(const QJsonObject &peer, const QString &sourceIp, qint64 protocol);
    /// Off = /info stops advertising autopair and the scan never initiates.
    void setAutoPairEnabled(bool enabled);
    /// §12 同网段信任直连：未配对设备也用公开 kid/secret 收发。默认值由
    /// 调用方从设置读入；这里可在运行时切换，服务端下一次信封就生效。
    /// 只提供格式兼容与误触防护，**不提供机密性**。
    void setDirectMode(bool enabled);
    bool directMode() const { return m_directMode.load(); }
    /// Actual UDP listen port (46000 normally, 46001/46002 on fallback).
    int listenPort() const;

    struct PeerView
    {
        QString id, name, kind;
        bool paired = false;
        bool online = false;
        qint64 lastSeen = 0;
        qint64 lastSync = 0;
        QString securityCode;
    };
    QVector<PeerView> peerViews() const;

    struct LogLine
    {
        qint64 at = 0;
        QString text;
    };
    QVector<LogLine> logLines() const;

    // ---- LanServerSink (called from connection threads) ----
    QJsonObject infoDocument(QString *pairTicket) override;
    QJsonObject pairBeginDocument(QString *errorCode) override;
    QJsonObject pairCommitDocument(const QJsonObject &payload, const QString &sourceIp,
                                   QString *errorCode) override;
    QJsonObject devicesSyncDocument(const QJsonObject &request, QString *errorCode) override;
    QJsonObject roundNotifyDocument(const QString &peerId, const QString &peerName,
                                    QString *errorCode) override;
    QJsonObject stateDocument() override;
    QByteArray secretForKid(const QString &kid) override;
    QString profileName() override { return QString(); } // blank: import routing guard off
    bool exportCollectionTo(const QString &peerName, const QString &outPath, qint64 *size,
                            QString *errorCode) override;
    bool importSpooled(const QString &peerName, const QJsonObject &meta, const QString &spoolPath,
                       qint64 bodyLen, QString *errorCode) override;

signals:
    void changed(); // peers / log / progress moved; UI refreshes off this

private:
    // ---- worker ----
    void workerLoop();
    void autoPairScan(qint64 nowMs);
    void runRounds(qint64 nowMs, bool wantPush, bool wantPull);
    void roundOne(const QString &peerId, const QString &peerName, const QString &ip, int port,
                  bool wantPush, bool wantPull, qint64 peerLastSync);
    QString mediaDir() const;
    void mediaScanLocked(qint64 *files, qint64 *bytes);
    bool mediaChangedSincePush();
    void noteMediaPushed();
    void notifyPeer(const QString &peerId, const QString &peerName, const QString &ip, int port);
    void ensureTicketLocked(qint64 nowSecs);
    void addLogLocked(const QString &line);
    PeerInfo ownPeerInfoLocked(qint64 nowSecs) const;
    QString kidForPeerLocked(const QString &peerId) const;
    QByteArray secretForPeerLocked(const QString &peerId) const;
    bool httpGetInfo(const QString &ip, int port, QJsonObject *out, QString *error);

    // ---- state (guarded by m_mutex unless marked atomic) ----
    mutable std::mutex m_mutex;
    QString m_dataDir;
    QString m_deviceId;
    QString m_deviceName;
    QVector<Device> m_devices;             // TrustStore mirror
    QString m_pairTicket;
    qint64 m_ticketExpires = 0;
    QMap<QString, qint64> m_autoPairRetry; // peerId → next attempt (ms)
    QMap<QString, qint64> m_lastSyncByPeer;
    QMap<QString, bool> m_onlineByPeer;
    QVector<LogLine> m_log;
    QString m_progressPeer;
    QString m_progressStep;
    QString m_notifyPeerId;
    std::atomic<qint64> m_localWriteAt{0};
    std::atomic<qint64> m_lastRoundAt{0};
    std::atomic<qint64> m_lastScanAt{0};
    std::atomic<bool> m_notifyDue{false};
    std::atomic<bool> m_localDirty{false};
    // B22 media heuristic: a signature (count+bytes) of the media folder at the
    // time of the last successful with-media push. Routine rounds export the
    // collection WITHOUT media (17 MB) unless the signature moved.
    qint64 m_mediaSnapFiles = -1;
    qint64 m_mediaSnapBytes = -1;

    std::unique_ptr<TrustStore> m_trust;
    std::unique_ptr<PairCodeBook> m_codes;
    std::unique_ptr<PairingSession> m_session;

    AnkiBackend *m_backend = nullptr; // not owned; set before start
    QByteArray m_presets;             // cached import options
    std::atomic<bool> m_presetsFetched{false};

    class LanSyncServer *m_server = nullptr;   // lansync::LanSyncServer (named to avoid clash)
    class LanDiscovery *m_discovery = nullptr; // QObject child

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_busy{false};
    std::atomic<bool> m_stopWorker{false};
    std::atomic<bool> m_runOnce{false};
    std::atomic<bool> m_autoPairEnabled{true};
    std::atomic<bool> m_directMode{false};
    std::thread m_worker;
    int m_port = 0;
};

} // namespace lansync
