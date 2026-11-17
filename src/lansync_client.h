#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>

class QJsonObject;

namespace lansync {

// Blocking HTTP client for LAN sync worker threads. One TCP connection per
// request, always `Connection: close` (SPEC-v2 §5.1 makes that the safe
// choice, and it keeps the parser stateless). Sockets are created inside each
// call so the client can be used from any thread without affinity games.
//
// Magic/peer/envelope headers are the caller's business (they differ per
// route); this layer only moves bytes and reports the status line.

struct LanHttpResult
{
    int status = 0;
    QByteArray body;
    QMap<QByteArray, QByteArray> headers;
    QString error; // transport failure (connect/timeout), never an HTTP error status

    bool ok() const { return status == 200 && error.isEmpty(); }
};

class LanHttpClient
{
public:
    LanHttpClient();

    void setPeerName(const QString &peerName);   // X-Anki-Peer (URL-encoded by us)
    void setPeerId(const QString &peerId);       // X-Anki-Peer-Id
    void setMagic(const QString &magic);         // X-Anki-Sync, default ANKI-LAN/2

    LanHttpResult request(const QString &method, const QString &host, int port, const QString &path,
                          const QMap<QString, QString> &extraHeaders, const QByteArray &body,
                          int timeoutMs = 15000);

private:
    bool connectSocket(qintptr *outFd, const QString &host, int port, QString *error);
    void closeSocket(qintptr fd);
    bool readResponse(qintptr fd, int timeoutMs, LanHttpResult *result);
    void writeRequestHead(qintptr fd, const QString &method, const QString &host, int port,
                          const QString &path, const QMap<QString, QString> &extraHeaders,
                          qint64 contentLength);

public:

    /// POSTs the file's bytes with the given headers; body is streamed from
    /// disk so a 1 GiB import never sits in RAM.
    LanHttpResult postFile(const QString &host, int port, const QString &path,
                           const QMap<QString, QString> &extraHeaders, const QString &filePath,
                           int timeoutMs);

    /// POSTs `body` (the sealed envelope for /apkg/export) and appends the
    /// response body to `outPath` while it arrives; headers are returned for
    /// the X-Anki-Xfer check.
    LanHttpResult downloadToFile(const QString &host, int port, const QString &path,
                                 const QMap<QString, QString> &extraHeaders, const QByteArray &body,
                                 const QString &outPath, int timeoutMs);

private:
    QString m_peerName;
    QString m_peerId;
    QString m_magic = QStringLiteral("ANKI-LAN/2");
};

} // namespace lansync
