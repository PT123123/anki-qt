#include "lansync_server.h"

#include "lansync.h"
#include "lansync_wsa.h"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QUrl>

#include <chrono>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

namespace lansync {

namespace {

constexpr int kMaxControlBody = 64 * 1024;
constexpr qint64 kMaxImportBytes = 1024LL * 1024 * 1024; // 1 GiB, SPEC §5
constexpr int kPortFallback = 10;                        // 5600..5610, SPEC §2
const char *const kMagicV2 = "ANKI-LAN/2";

bool isLoopbackAddress(const QString &address)
{
    return address.startsWith(QStringLiteral("127.")) || address == QStringLiteral("::1")
        || address == QStringLiteral("0:0:0:0:0:0:1");
}

int statusForErrorCode(const QString &code)
{
    if (code == QStringLiteral("bad_peer_info")) {
        return 400;
    }
    if (code == QStringLiteral("stale_ts") || code == QStringLiteral("replay")
        || code == QStringLiteral("kid_mismatch") || code == QStringLiteral("decrypt_failed")
        || code == QStringLiteral("bad_envelope") || code == QStringLiteral("bad_payload")
        || code == QStringLiteral("xfer_mismatch") || code == QStringLiteral("pair_invalid")) {
        return 401;
    }
    if (code == QStringLiteral("need_magic") || code == QStringLiteral("not_paired")
        || code == QStringLiteral("hub_off") || code == QStringLiteral("v1_disabled")
        || code == QStringLiteral("loopback_only") || code == QStringLiteral("profile_mismatch")) {
        return 403;
    }
    if (code == QStringLiteral("not_found")) {
        return 404;
    }
    if (code == QStringLiteral("BUSY") || code == QStringLiteral("pair_consumed")
        || code == QStringLiteral("hub_seed_required")) {
        return 409;
    }
    if (code == QStringLiteral("pair_expired")) {
        return 410;
    }
    if (code == QStringLiteral("length_required")) {
        return 411;
    }
    if (code == QStringLiteral("pair_throttled")) {
        return 429;
    }
    if (code == QStringLiteral("too_large")) {
        return 507;
    }
    return 500;
}

QJsonObject errorBody(const QString &code, const QString &message)
{
    return QJsonObject{{QStringLiteral("error"), code},
                       {QStringLiteral("message"), message.isEmpty() ? code : message}};
}

bool sendAll(qintptr fd, const char *data, qint64 size)
{
    qint64 sent = 0;
    while (sent < size) {
        const int chunk = int(qMin<qint64>(size - sent, 256 * 1024));
        const int n = ::send(fd, data + sent, chunk, 0);
        if (n == SOCKET_ERROR) {
            return false;
        }
        sent += n;
    }
    return true;
}

bool sendAll(qintptr fd, const QByteArray &data)
{
    return sendAll(fd, data.constData(), data.size());
}

/// Reads until the header block is complete; returns the header length
/// (including the final CRLFCRLF) or -1 on deadline/close.
qint64 recvHeaders(qintptr fd, QByteArray *raw, qint64 deadlineMs)
{
    while (QDateTime::currentMSecsSinceEpoch() < deadlineMs) {
        const qint64 headerEnd = raw->indexOf("\r\n\r\n");
        if (headerEnd >= 0) {
            return headerEnd + 4;
        }
        char buffer[4096];
        const int n = ::recv(fd, buffer, sizeof(buffer), 0);
        if (n <= 0) {
            return -1;
        }
        raw->append(buffer, n);
    }
    return -1;
}

qint64 recvBodyToSpool(qintptr fd, qint64 bytes, QFile *spool, qint64 deadlineMs, QString *error)
{
    qint64 received = 0;
    while (received < bytes && QDateTime::currentMSecsSinceEpoch() < deadlineMs) {
        char buffer[16384];
        const int n = ::recv(fd, buffer, int(qMin<qint64>(sizeof(buffer), bytes - received)), 0);
        if (n <= 0) {
            *error = QStringLiteral("body truncated: %1 of %2").arg(received).arg(bytes);
            return received;
        }
        spool->write(buffer, n);
        received += n;
    }
    if (received < bytes) {
        *error = QStringLiteral("body timed out");
    }
    return received;
}

} // namespace

LanSyncServer::LanSyncServer(LanServerSink *sink, const QString &tempDir)
    : m_sink(sink)
    , m_tempDir(tempDir)
    , m_nonces(std::make_unique<NonceCache>())
{
}

LanSyncServer::~LanSyncServer()
{
    stop();
}

bool LanSyncServer::start(int portHint, QString *error)
{
    stop();
    m_stop = false;
    m_port = 0;
    m_listenFailed.clear();

    if (!lanWsaAcquire()) {
        if (error) {
            *error = QStringLiteral("WSAStartup 失败");
        }
        return false;
    }

    m_thread = std::thread([this, portHint]() { serveLoop(portHint); });

    // the listen walk happens on the server thread; wait for the outcome
    const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 8000;
    while (m_port == 0 && m_listenFailed.isEmpty() && QDateTime::currentMSecsSinceEpoch() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (m_port == 0) {
        if (error) {
            *error = m_listenFailed.isEmpty() ? QStringLiteral("LAN sync 端口监听超时") : m_listenFailed;
        }
        m_stop = true;
        const intptr_t fd = m_listenFd.load();
        if (fd != 0) {
            ::closesocket(static_cast<SOCKET>(fd));
        }
        if (m_thread.joinable()) {
            m_thread.join();
        }
        lanWsaRelease();
        return false;
    }
    return true;
}

void LanSyncServer::serveLoop(int portHint)
{
    const SOCKET listenFd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenFd == INVALID_SOCKET) {
        m_listenFailed = QStringLiteral("socket() 失败");
        return;
    }
    BOOL reuse = TRUE;
    ::setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    int chosen = 0;
    if (portHint == 0) {
        address.sin_port = 0;
        if (::bind(listenFd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0) {
            int length = sizeof(address);
            ::getsockname(listenFd, reinterpret_cast<sockaddr *>(&address), &length);
            chosen = ntohs(address.sin_port);
        }
    } else {
        for (int port = portHint; port <= portHint + kPortFallback; ++port) {
            address.sin_port = htons(static_cast<u_short>(port));
            if (::bind(listenFd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0) {
                chosen = port;
                break;
            }
        }
    }
    if (chosen == 0 || ::listen(listenFd, 8) != 0) {
        m_listenFailed = QStringLiteral("端口 %1-%2 监听失败（WSA %3）")
                             .arg(portHint)
                             .arg(portHint + kPortFallback)
                             .arg(::WSAGetLastError());
        ::closesocket(listenFd);
        return;
    }
    m_listenFd = static_cast<intptr_t>(listenFd);
    m_port = chosen;
    // Non-blocking accept + sleep loop. select() was observed to fail with
    // -1 / WSAGetLastError()==0 persistently for some sockets when called on
    // a foreign std::thread (2026-11-18), which killed those servers; plain
    // polling has no such failure mode.
    u_long nonBlocking = 1;
    ::ioctlsocket(listenFd, FIONBIO, &nonBlocking);

    while (!m_stop) {
        sockaddr_in peer{};
        int peerLen = sizeof(peer);
        const SOCKET fd = ::accept(listenFd, reinterpret_cast<sockaddr *>(&peer), &peerLen);
        if (fd == INVALID_SOCKET) {
            // transient failures (a peer reset between handshake and accept,
            // spurious wakeups with WSAGetLastError()==0 on some hosts —
            // observed 2026-11-18): sleep and keep serving. Python's
            // socketserver and NanoHTTPD tolerate these too; only an
            // m_stop-driven closesocket ends the loop.
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        char source[INET_ADDRSTRLEN] = {0};
        ::inet_ntop(AF_INET, &peer.sin_addr, source, sizeof(source));
        m_active.fetch_add(1);
        std::thread([this, fd, source = QString::fromLatin1(source)]() {
            handleConnection(static_cast<qintptr>(fd), source);
        }).detach();
    }
    ::closesocket(listenFd);
}

void LanSyncServer::stop()
{
    m_stop = true;
    const intptr_t fd = m_listenFd.load();
    if (fd != 0) {
        ::closesocket(static_cast<SOCKET>(fd)); // wakes a blocked accept()
        m_listenFd = 0;
    }
    if (m_thread.joinable()) {
        m_thread.join();
    }
    // in-flight handlers run to their own timeouts before the sink dies
    const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 10000;
    while (m_active.load() > 0 && QDateTime::currentMSecsSinceEpoch() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    lanWsaRelease();
}

void LanSyncServer::handleConnection(qintptr descriptor, const QString &sourceIp)
{
    const SOCKET fd = static_cast<SOCKET>(descriptor);
    QString method;
    QString path;
    QMap<QByteArray, QByteArray> headers; // lower-cased keys
    QByteArray body;                      // control bodies (≤64 KiB)
    QString spoolPath;                    // /apkg/import spools the big body to disk
    qint64 declaredBody = -1;
    QString errorCode;

    const auto finish = [&](int status, const QJsonObject &bodyJson) {
        const QByteArray bytes = QJsonDocument(bodyJson).toJson(QJsonDocument::Compact);
        QByteArray head = "HTTP/1.1 " + QByteArray::number(status) + " anki-lan\r\n"
                          "Content-Type: application/json\r\nConnection: close\r\nContent-Length: "
            + QByteArray::number(bytes.size()) + "\r\n\r\n";
        sendAll(fd, head);
        sendAll(fd, bytes);
    };

    // ---- request line + headers ----
    QByteArray raw;
    const qint64 headerDeadline = QDateTime::currentMSecsSinceEpoch() + 15000;
    const qint64 headerLen = recvHeaders(fd, &raw, headerDeadline);
    if (headerLen < 0) {
        finish(400, errorBody(QStringLiteral("bad_request"), QStringLiteral("no header")));
        ::closesocket(fd);
        m_active.fetch_sub(1);
        return;
    }
    const QList<QByteArray> lines = raw.left(headerLen - 4).split('\n');
    const QList<QByteArray> requestParts = lines.value(0).trimmed().split(' ');
    method = QString::fromUtf8(requestParts.value(0));
    const QByteArray rawPath = requestParts.value(1);
    const int queryMark = rawPath.indexOf('?');
    path = QString::fromUtf8(queryMark < 0 ? rawPath : rawPath.left(queryMark));
    for (const QByteArray &line : lines.mid(1)) {
        const QByteArray trimmed = line.trimmed();
        const int colon = trimmed.indexOf(':');
        if (colon > 0) {
            headers.insert(trimmed.left(colon).trimmed().toLower(),
                           trimmed.mid(colon + 1).trimmed());
        }
    }
    for (auto it = headers.cbegin(); it != headers.cend(); ++it) {
        if (it.key() == QByteArrayLiteral("content-length")) {
            declaredBody = it.value().toLongLong();
        }
    }

    // ---- body: control bodies in memory, everything else spooled to disk.
    // /apkg/import ALWAYS spools: its body IS the package (any size), and the
    // import runs from a file path — the small-package case must not take the
    // in-memory path or importApkg would receive an empty path (observed).
    const bool importRoute = path == QStringLiteral("/apkg/import");
    if (declaredBody > kMaxImportBytes) {
        finish(507, errorBody(QStringLiteral("too_large"), QStringLiteral("package too large")));
        ::closesocket(fd);
        m_active.fetch_sub(1);
        return;
    }
    const qint64 bodyDeadline = QDateTime::currentMSecsSinceEpoch() + 600000;
    if (importRoute || declaredBody > kMaxControlBody) {
        spoolPath =
            QDir(m_tempDir).filePath(QStringLiteral("apkg-in-%1.apkg").arg(QDateTime::currentMSecsSinceEpoch()));
        QFile spool(spoolPath);
        if (!spool.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            finish(500, errorBody(QStringLiteral("internal_error"), spool.errorString()));
            ::closesocket(fd);
            m_active.fetch_sub(1);
            return;
        }
        // the header read may have buffered early body bytes — count them
        // toward declaredBody, or the reader would wait for double the body
        const QByteArray early = raw.mid(headerLen);
        if (!early.isEmpty()) {
            spool.write(early);
        }
        QString recvError;
        qint64 received = early.size();
        while (received < declaredBody && QDateTime::currentMSecsSinceEpoch() < bodyDeadline) {
            char buffer[16384];
            const int n = ::recv(fd, buffer,
                                 int(qMin<qint64>(sizeof(buffer), declaredBody - received)), 0);
            if (n <= 0) {
                recvError = QStringLiteral("body truncated: %1 of %2")
                                .arg(received)
                                .arg(declaredBody);
                break;
            }
            spool.write(buffer, n);
            received += n;
        }
        spool.close();
        raw.clear();
        if (!recvError.isEmpty() || received < declaredBody) {
            QFile::remove(spoolPath);
            finish(400, errorBody(QStringLiteral("bad_request"), QStringLiteral("body truncated")));
            ::closesocket(fd);
            m_active.fetch_sub(1);
            return;
        }
        body = QByteArray::number(declaredBody); // the declared length travels in the body slot
    } else if (declaredBody > 0) {
        body = raw.mid(headerLen);
        const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 15000;
        while (body.size() < declaredBody && QDateTime::currentMSecsSinceEpoch() < deadline) {
            char buffer[16384];
            const int n = ::recv(fd, buffer, sizeof(buffer), 0);
            if (n <= 0) {
                break;
            }
            body.append(buffer, n);
        }
        if (body.size() < declaredBody) {
            finish(400, errorBody(QStringLiteral("bad_request"), QStringLiteral("body truncated")));
            ::closesocket(fd);
            m_active.fetch_sub(1);
            return;
        }
    }
    raw.clear();

    // ---- dispatch ----
    const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();

    if (method == QStringLiteral("GET") && path == QStringLiteral("/")) {
        const QByteArray magic = QByteArrayLiteral("anki LAN sync ANKI-LAN/2 (legacy ANKIPLUS-LAN/1)");
        QByteArray head = "HTTP/1.1 200 anki-lan\r\nContent-Type: text/plain\r\nConnection: close\r\n"
                          "Content-Length: " + QByteArray::number(magic.size()) + "\r\n\r\n";
        sendAll(fd, head);
        sendAll(fd, magic);
    } else if (method == QStringLiteral("GET") && path == QStringLiteral("/info")) {
        QString pairTicket;
        const QJsonObject info = m_sink->infoDocument(&pairTicket);
        if (headers.value("x-anki-sync") == QByteArrayLiteral("ANKI-LAN/2")) {
            QJsonObject v2 = info;
            v2.insert(QStringLiteral("autopair"), !pairTicket.isEmpty());
            if (!pairTicket.isEmpty()) {
                v2.insert(QStringLiteral("pair_ticket"), pairTicket);
            }
            finish(200, v2);
        } else {
            finish(200, QJsonObject{{QStringLiteral("id"), info.value(QStringLiteral("device_id"))},
                                    {QStringLiteral("name"), info.value(QStringLiteral("name"))},
                                    {QStringLiteral("port"), info.value(QStringLiteral("port"))},
                                    {QStringLiteral("platform"), info.value(QStringLiteral("kind"))},
                                    {QStringLiteral("appVersion"), QString()},
                                    {QStringLiteral("protocol"), 1},
                                    {QStringLiteral("sentAt"), nowSecs}});
        }
    } else if (method == QStringLiteral("POST") && path == QStringLiteral("/pair/begin")) {
        if (!isLoopbackAddress(sourceIp)) {
            errorCode = QStringLiteral("loopback_only");
        } else {
            const QJsonObject reply = m_sink->pairBeginDocument(&errorCode);
            if (errorCode.isEmpty()) {
                finish(200, reply);
            }
        }
        if (!errorCode.isEmpty()) {
            finish(statusForErrorCode(errorCode), errorBody(errorCode, QStringLiteral("pair begin refused")));
        }
    } else if (method == QStringLiteral("POST") && path == QStringLiteral("/pair/commit")) {
        const QJsonDocument document = QJsonDocument::fromJson(body);
        if (!document.isObject()) {
            errorCode = QStringLiteral("bad_payload");
        } else {
            const QJsonObject reply = m_sink->pairCommitDocument(document.object(), sourceIp, &errorCode);
            if (errorCode.isEmpty()) {
                finish(200, reply);
            }
        }
        if (!errorCode.isEmpty()) {
            finish(statusForErrorCode(errorCode), errorBody(errorCode, QStringLiteral("pair commit refused")));
        }
    } else if (method == QStringLiteral("GET") && path == QStringLiteral("/state")) {
        if (!isLoopbackAddress(sourceIp)) {
            finish(403, errorBody(QStringLiteral("loopback_only"), QStringLiteral("state is local only")));
        } else {
            finish(200, m_sink->stateDocument());
        }
    } else if (path == QStringLiteral("/devices/sync") || path == QStringLiteral("/round/notify")
               || path == QStringLiteral("/apkg/export") || path == QStringLiteral("/apkg/import")) {
        // ---- envelope-authenticated routes (SPEC §4.2/§5) ----
        const QString route = path.mid(1);
        const QString kid = QString::fromUtf8(headers.value("x-anki-kid"));
        const QByteArray secret = kid.isEmpty() ? QByteArray() : m_sink->secretForKid(kid);
        Envelope envelope;
        if (secret.isEmpty()) {
            errorCode = QStringLiteral("not_paired");
        } else {
            bool envelopeOk = false;
            if (path == QStringLiteral("/apkg/import")) {
                // urlsafe base64 of the envelope JSON travels in X-Anki-Envelope
                const QByteArray decoded = QByteArray::fromBase64(
                    headers.value("x-anki-envelope"), QByteArray::Base64UrlEncoding);
                envelopeOk = envelopeFromJson(QJsonDocument::fromJson(decoded).object(), &envelope, &errorCode);
            } else {
                envelopeOk = envelopeFromJson(QJsonDocument::fromJson(body).object(), &envelope, &errorCode);
            }
            if (!envelopeOk && errorCode.isEmpty()) {
                errorCode = QStringLiteral("bad_envelope");
            }
        }
        if (errorCode.isEmpty() && envelope.kid != kid) {
            errorCode = QStringLiteral("kid_mismatch");
        }
        QByteArray plain;
        if (errorCode.isEmpty()) {
            {
                std::lock_guard<std::mutex> lock(m_noncesMutex);
                plain = openEnvelope(envelope, secret, route, kid, nowSecs, &errorCode, m_nonces.get());
            }
        }
        if (!errorCode.isEmpty()) {
            finish(statusForErrorCode(errorCode), errorBody(errorCode, QStringLiteral("auth failed")));
        } else if (path == QStringLiteral("/devices/sync")) {
            const QJsonDocument document = QJsonDocument::fromJson(plain);
            const QJsonObject reply = m_sink->devicesSyncDocument(
                document.isObject() ? document.object() : QJsonObject(), &errorCode);
            if (errorCode.isEmpty()) {
                const QByteArray replyBytes = envelopeJson(
                    seal(QJsonDocument(reply).toJson(QJsonDocument::Compact), secret, route, kid,
                         nowSecs)).toUtf8();
                QByteArray head = "HTTP/1.1 200 anki-lan\r\nContent-Type: application/json\r\n"
                                  "Connection: close\r\nContent-Length: "
                    + QByteArray::number(replyBytes.size()) + "\r\n\r\n";
                sendAll(fd, head);
                sendAll(fd, replyBytes);
            } else {
                finish(statusForErrorCode(errorCode),
                       errorBody(errorCode, QStringLiteral("devices sync failed")));
            }
        } else if (path == QStringLiteral("/round/notify")) {
            const QString peerId = QString::fromUtf8(headers.value("x-anki-peer-id"));
            const QString peerName = QUrl::fromPercentEncoding(headers.value("x-anki-peer"));
            const QJsonObject reply = m_sink->roundNotifyDocument(peerId, peerName, &errorCode);
            if (errorCode.isEmpty()) {
                const QByteArray replyBytes = envelopeJson(
                    seal(QByteArrayLiteral("{\"queued\":true}"), secret, route, kid, nowSecs)).toUtf8();
                QByteArray head = "HTTP/1.1 200 anki-lan\r\nContent-Type: application/json\r\n"
                                  "Connection: close\r\nContent-Length: "
                    + QByteArray::number(replyBytes.size()) + "\r\n\r\n";
                sendAll(fd, head);
                sendAll(fd, replyBytes);
            } else {
                finish(statusForErrorCode(errorCode),
                       errorBody(errorCode, QStringLiteral("notify refused")));
            }
        } else if (path == QStringLiteral("/apkg/export")) {
            const QString peerName = QUrl::fromPercentEncoding(headers.value("x-anki-peer"));
            const QString outPath = QDir(m_tempDir).filePath(
                QStringLiteral("apkg-out-%1.colpkg").arg(QDateTime::currentMSecsSinceEpoch()));
            qint64 size = 0;
            if (!m_sink->exportCollectionTo(peerName, outPath, &size, &errorCode)) {
                QFile::remove(outPath);
                finish(statusForErrorCode(errorCode), errorBody(errorCode, QStringLiteral("export failed")));
            } else {
                QFile package(outPath);
                if (!package.open(QIODevice::ReadOnly)) {
                    finish(500, errorBody(QStringLiteral("internal_error"), QStringLiteral("temp file")));
                } else {
                    // raw bytes with a length: the client binds them to the verified
                    // request via the echoed nonce (SPEC §4.3)
                    QByteArray head = "HTTP/1.1 200 anki-lan\r\nContent-Type: application/octet-stream\r\n"
                                      "X-Anki-Xfer: "
                        + envelope.nonce.toBase64() + "\r\nConnection: close\r\nContent-Length: "
                        + QByteArray::number(size) + "\r\n\r\n";
                    sendAll(fd, head);
                    constexpr qint64 kChunk = 512 * 1024;
                    char buffer[512 * 1024];
                    qint64 sent = 0;
                    while (sent < size) {
                        const qint64 want = qMin<qint64>(kChunk, size - sent);
                        const qint64 got = package.read(buffer, want);
                        if (got <= 0) {
                            break;
                        }
                        sendAll(fd, buffer, got);
                        sent += got;
                    }
                    package.close();
                }
                QFile::remove(outPath);
            }
        } else if (path == QStringLiteral("/apkg/import")) {
            const QString peerName = QUrl::fromPercentEncoding(headers.value("x-anki-peer"));
            const QJsonDocument meta = QJsonDocument::fromJson(plain);
            const QJsonObject metaObject = meta.isObject() ? meta.object() : QJsonObject();
            const QString theirProfile = metaObject.value(QStringLiteral("profile")).toString();
            const QString ours = m_sink->profileName();
            if (!theirProfile.isEmpty() && !ours.isEmpty() && theirProfile != ours) {
                errorCode = QStringLiteral("profile_mismatch");
            }
            if (!errorCode.isEmpty()) {
                finish(statusForErrorCode(errorCode),
                       errorBody(errorCode, QStringLiteral("import refused")));
            } else {
                const qint64 bodyLen = body.toLongLong();
                const bool ok =
                    m_sink->importSpooled(peerName, metaObject, spoolPath, bodyLen, &errorCode);
                if (!ok) {
                    finish(statusForErrorCode(errorCode),
                           errorBody(errorCode, QStringLiteral("import failed")));
                } else {
                    const QByteArray replyBytes = envelopeJson(
                        seal(QJsonDocument(QJsonObject{{QStringLiteral("imported"), double(bodyLen)}})
                                 .toJson(QJsonDocument::Compact),
                             secret, route, kid, nowSecs)).toUtf8();
                    QByteArray head = "HTTP/1.1 200 anki-lan\r\nContent-Type: application/json\r\n"
                                      "Connection: close\r\nContent-Length: "
                        + QByteArray::number(replyBytes.size()) + "\r\n\r\n";
                    sendAll(fd, head);
                    sendAll(fd, replyBytes);
                }
            }
            if (!spoolPath.isEmpty()) {
                QFile::remove(spoolPath);
            }
        }
    } else {
        finish(404, errorBody(QStringLiteral("not_found"), QStringLiteral("unknown route")));
    }

    ::shutdown(fd, SD_SEND);
    ::closesocket(fd);
    m_active.fetch_sub(1);
}

} // namespace lansync
