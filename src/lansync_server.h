#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QMap>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

namespace lansync {

class NonceCache;

/// SPEC-v2 §5 HTTP surface. One thread per connection with blocking reads —
/// NanoHTTPD semantics, which is what the Android end is built against and
/// what the long apkg legs want (a handler may run for minutes without
/// stalling the other routes). The sink is called from connection threads and
/// must be thread-safe. Responses always carry `Connection: close`, the §5.1
/// resolution of the leftover-body poisoning problem; it also frees the
/// parser from keep-alive state.
///
/// The listener is raw Winsock (not QTcpServer): accept() runs on the server
/// thread and each connection goes to its own std::thread as a plain
/// descriptor. That sidesteps QTcpSocket's thread-affinity rules — deleting
/// the QTcpServer's pending-socket wrapper would close the very connection
/// the handler thread just adopted (observed as connection resets, 2026-11-18).
struct LanServerSink
{
    virtual ~LanServerSink() = default;

    /// GET /info — v2 body. A non-empty `pairTicket` additionally advertises
    /// `autopair: true` + `pair_ticket` (B20 auto-pairing).
    virtual QJsonObject infoDocument(QString *pairTicket) = 0;
    virtual QJsonObject pairBeginDocument(QString *errorCode) = 0;
    /// `pair_code`+`peer_info`+`envelope` payload from the peer. Empty
    /// errorCode = success (the returned object is the JSON reply).
    virtual QJsonObject pairCommitDocument(const QJsonObject &payload, const QString &sourceIp,
                                           QString *errorCode) = 0;
    /// Envelope-authenticated; `request` is the opened plaintext.
    virtual QJsonObject devicesSyncDocument(const QJsonObject &request, QString *errorCode) = 0;
    virtual QJsonObject roundNotifyDocument(const QString &peerId, const QString &peerName,
                                            QString *errorCode) = 0;
    virtual QJsonObject stateDocument() = 0;
    /// Empty secret = unknown kid → 403 `not_paired`.
    virtual QByteArray secretForKid(const QString &kid) = 0;
    /// Blank = no profile routing guard on import.
    virtual QString profileName() = 0;
    /// Writes the whole collection package to `outPath`. Blocking; runs on the
    /// connection thread. False fills errorCode.
    virtual bool exportCollectionTo(const QString &peerName, const QString &outPath, qint64 *size,
                                    QString *errorCode) = 0;
    /// The spooled body is at `spoolPath` (server deletes it afterwards).
    virtual bool importSpooled(const QString &peerName, const QJsonObject &meta,
                               const QString &spoolPath, qint64 bodyLen, QString *errorCode) = 0;
};

class LanSyncServer
{
public:
    explicit LanSyncServer(LanServerSink *sink, const QString &tempDir);
    ~LanSyncServer();

    /// portHint 5600 tries hint..hint+10 per SPEC §2; 0 lets the OS pick
    /// (tests). The actual port is only meaningful after start.
    bool start(int portHint, QString *error);
    void stop();
    int port() const { return m_port.load(); }

private:
    void serveLoop(int portHint);
    void handleConnection(qintptr descriptor, const QString &sourceIp);

    LanServerSink *m_sink = nullptr;
    QString m_tempDir;
    std::unique_ptr<NonceCache> m_nonces;
    std::mutex m_noncesMutex;
    std::atomic<bool> m_stop{false};
    std::atomic<int> m_active{0};
    std::atomic<int> m_port{0};
    std::atomic<intptr_t> m_listenFd{0};
    QString m_listenFailed;
    std::thread m_thread;
};

} // namespace lansync
