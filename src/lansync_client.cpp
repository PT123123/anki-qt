#include "lansync_client.h"
#include "lansync_wsa.h"

#include <QDateTime>
#include <QFile>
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

// Raw Winsock client. The callers live in worker threads (foreign to Qt's
// thread machinery) and QTcpSocket's connect from there was observed to time
// out on loopback while main-thread connects succeeded — so this layer drops
// Qt sockets entirely: blocking connect/send/recv, one connection per
// request, `Connection: close`.

namespace lansync {

namespace {

constexpr int kConnectTimeoutMs = 3000;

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

} // namespace

LanHttpClient::LanHttpClient() = default;

void LanHttpClient::setPeerName(const QString &peerName)
{
    m_peerName = peerName;
}

void LanHttpClient::setPeerId(const QString &peerId)
{
    m_peerId = peerId;
}

void LanHttpClient::setMagic(const QString &magic)
{
    m_magic = magic;
}

bool LanHttpClient::connectSocket(qintptr *outFd, const QString &host, int port, QString *error)
{
    if (!lanWsaAcquire()) {
        if (error) {
            *error = QStringLiteral("WSAStartup 失败");
        }
        return false;
    }
    const SOCKET fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == INVALID_SOCKET) {
        lanWsaRelease();
        if (error) {
            *error = QStringLiteral("socket() 失败");
        }
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<u_short>(port));
    if (::inet_pton(AF_INET, host.toLatin1().constData(), &address.sin_addr) != 1) {
        ::closesocket(fd);
        lanWsaRelease();
        if (error) {
            *error = QStringLiteral("bad host %1").arg(host);
        }
        return false;
    }
    // connect with a deadline: non-blocking + SO_ERROR polling. select() was
    // observed to fail (-1, WSAGetLastError()==0) on foreign threads here too.
    u_long nonBlocking = 1;
    ::ioctlsocket(fd, FIONBIO, &nonBlocking);
    if (::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == SOCKET_ERROR) {
        const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + kConnectTimeoutMs;
        int connectError = WSAEWOULDBLOCK;
        while (QDateTime::currentMSecsSinceEpoch() < deadline) {
            int soLen = sizeof(connectError);
            ::getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&connectError), &soLen);
            if (connectError == 0) {
                break;
            }
            if (connectError != WSAEWOULDBLOCK && connectError != WSAEINPROGRESS) {
                ::closesocket(fd);
                lanWsaRelease();
                if (error) {
                    *error = QStringLiteral("connect %1:%2 failed (WSA %3)")
                                 .arg(host)
                                 .arg(port)
                                 .arg(connectError);
                }
                return false;
            }
            ::Sleep(50);
        }
        int soLen = sizeof(connectError);
        ::getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&connectError), &soLen);
        if (connectError != 0) {
            ::closesocket(fd);
            lanWsaRelease();
            if (error) {
                *error = QStringLiteral("connect %1:%2 timed out").arg(host).arg(port);
            }
            return false;
        }
    }
    // back to blocking for the transfer
    u_long blocking = 0;
    ::ioctlsocket(fd, FIONBIO, &blocking);
    *outFd = static_cast<qintptr>(fd);
    return true;
}

void LanHttpClient::closeSocket(qintptr fd)
{
    ::shutdown(static_cast<SOCKET>(fd), SD_SEND);
    ::closesocket(static_cast<SOCKET>(fd));
    lanWsaRelease();
}

bool LanHttpClient::readResponse(qintptr fd, int timeoutMs, LanHttpResult *result)
{
    QByteArray raw;
    qint64 headerLen = -1; // -1 until parsed; afterwards the header byte count
    qint64 declared = -1;
    const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + timeoutMs;
    while (QDateTime::currentMSecsSinceEpoch() < deadline) {
        char buffer[16384];
        const int n = ::recv(fd, buffer, sizeof(buffer), 0);
        if (n <= 0) {
            break;
        }
        raw += QByteArray(buffer, n);
        if (headerLen < 0) {
            const qint64 headerEnd = raw.indexOf("\r\n\r\n");
            if (headerEnd < 0) {
                continue;
            }
            const QList<QByteArray> headerLines = raw.left(headerEnd).split('\n');
            result->status = headerLines.value(0).trimmed().split(' ').value(1).toInt();
            for (const QByteArray &line : headerLines) {
                const QByteArray trimmed = line.trimmed();
                const int colon = trimmed.indexOf(':');
                if (colon > 0) {
                    result->headers.insert(trimmed.left(colon).trimmed().toLower(),
                                           trimmed.mid(colon + 1).trimmed());
                }
            }
            declared = [&]() {
                for (auto it = result->headers.cbegin(); it != result->headers.cend(); ++it) {
                    if (it.key() == QByteArrayLiteral("content-length")) {
                        return it.value().toLongLong();
                    }
                }
                return qint64(-1);
            }();
            headerLen = headerEnd + 4;
        }
        if (declared >= 0 && raw.size() - headerLen >= declared) {
            break;
        }
    }
    if (headerLen < 0) {
        result->error = QStringLiteral("no HTTP header from peer (%1 bytes)").arg(raw.size());
        return false;
    }
    if (declared >= 0) {
        result->body = raw.mid(headerLen, declared);
    } else {
        result->body = raw.mid(headerLen);
    }
    return true;
}

void LanHttpClient::writeRequestHead(qintptr fd, const QString &method, const QString &host,
                                     int port, const QString &path,
                                     const QMap<QString, QString> &extraHeaders,
                                     qint64 contentLength)
{
    QByteArray head = method.toUtf8() + ' ' + path.toUtf8() + " HTTP/1.1\r\n";
    head += "Host: " + host.toUtf8() + ':' + QByteArray::number(port) + "\r\n";
    head += "X-Anki-Sync: " + m_magic.toUtf8() + "\r\n";
    if (!m_peerName.isEmpty()) {
        head += "X-Anki-Peer: " + QUrl::toPercentEncoding(m_peerName) + "\r\n";
    }
    if (!m_peerId.isEmpty()) {
        head += "X-Anki-Peer-Id: " + m_peerId.toUtf8() + "\r\n";
    }
    for (auto it = extraHeaders.cbegin(); it != extraHeaders.cend(); ++it) {
        head += it.key().toUtf8() + ": " + it.value().toUtf8() + "\r\n";
    }
    head += "Content-Length: " + QByteArray::number(contentLength) + "\r\n";
    head += "Connection: close\r\n\r\n";
    sendAll(fd, head);
}

LanHttpResult LanHttpClient::request(const QString &method, const QString &host, int port,
                                     const QString &path,
                                     const QMap<QString, QString> &extraHeaders,
                                     const QByteArray &body, int timeoutMs)
{
    LanHttpResult result;
    qint64 fd = 0;
    if (!connectSocket(&fd, host, port, &result.error)) {
        return result;
    }
    writeRequestHead(fd, method, host, port, path, extraHeaders, body.size());
    if (!body.isEmpty()) {
        sendAll(fd, body);
    }
    readResponse(fd, timeoutMs, &result);
    closeSocket(fd);
    return result;
}

LanHttpResult LanHttpClient::postFile(const QString &host, int port, const QString &path,
                                      const QMap<QString, QString> &extraHeaders,
                                      const QString &filePath, int timeoutMs)
{
    LanHttpResult result;
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("cannot open %1: %2").arg(filePath, file.errorString());
        return result;
    }
    const qint64 fileSize = file.size();

    qint64 fd = 0;
    if (!connectSocket(&fd, host, port, &result.error)) {
        return result;
    }
    writeRequestHead(fd, QStringLiteral("POST"), host, port, path, extraHeaders, fileSize);

    // stream from disk: the import leg can be 1 GiB
    constexpr qint64 kChunk = 512 * 1024;
    char buffer[512 * 1024];
    qint64 sent = 0;
    while (sent < fileSize) {
        const qint64 want = qMin<qint64>(kChunk, fileSize - sent);
        const qint64 got = file.read(buffer, want);
        if (got <= 0) {
            result.error = QStringLiteral("read %1 failed at %2").arg(filePath).arg(sent);
            closeSocket(fd);
            return result;
        }
        if (!sendAll(fd, buffer, got)) {
            result.error = QStringLiteral("upload stalled at %1").arg(sent);
            closeSocket(fd);
            return result;
        }
        sent += got;
    }
    file.close();

    readResponse(fd, timeoutMs, &result);
    closeSocket(fd);
    return result;
}

LanHttpResult LanHttpClient::downloadToFile(const QString &host, int port, const QString &path,
                                            const QMap<QString, QString> &extraHeaders,
                                            const QByteArray &requestBody, const QString &outPath,
                                            int timeoutMs)
{
    LanHttpResult result;
    QFile out(outPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        result.error = QStringLiteral("cannot write %1: %2").arg(outPath, out.errorString());
        return result;
    }

    qint64 fd = 0;
    if (!connectSocket(&fd, host, port, &result.error)) {
        return result;
    }
    writeRequestHead(fd, QStringLiteral("POST"), host, port, path, extraHeaders,
                     requestBody.size());
    sendAll(fd, requestBody);

    // the pull leg streams up to 1 GiB → written straight to disk
    qint64 headerLen = -1;
    qint64 declared = -1;
    qint64 written = 0;
    QByteArray raw;
    const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + timeoutMs;
    while (QDateTime::currentMSecsSinceEpoch() < deadline) {
        char buffer[65536];
        const int n = ::recv(fd, buffer, sizeof(buffer), 0);
        if (n <= 0) {
            break;
        }
        raw += QByteArray(buffer, n);
        if (headerLen < 0) {
            const qint64 headerEnd = raw.indexOf("\r\n\r\n");
            if (headerEnd < 0) {
                continue;
            }
            const QList<QByteArray> headerLines = raw.left(headerEnd).split('\n');
            result.status = headerLines.value(0).trimmed().split(' ').value(1).toInt();
            for (const QByteArray &line : headerLines) {
                const QByteArray trimmed = line.trimmed();
                const int colon = trimmed.indexOf(':');
                if (colon > 0) {
                    result.headers.insert(trimmed.left(colon).trimmed().toLower(),
                                          trimmed.mid(colon + 1).trimmed());
                }
            }
            for (auto it = result.headers.cbegin(); it != result.headers.cend(); ++it) {
                if (it.key() == QByteArrayLiteral("content-length")) {
                    declared = it.value().toLongLong();
                }
            }
            headerLen = headerEnd + 4;
        }
        const qint64 available = raw.size() - headerLen;
        if (available > 0) {
            out.write(raw.constData() + headerLen, int(available));
            written += available;
            raw.clear();
            headerLen = 0; // from here on `raw` holds pure body bytes
        }
        if (declared >= 0 && written >= declared) {
            break;
        }
    }
    closeSocket(fd);
    out.close();

    if (headerLen < 0) {
        result.error = QStringLiteral("no HTTP header from peer");
        return result;
    }
    result.body = QByteArray::number(written);
    return result;
}

} // namespace lansync
