#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QVector>

#include <cstdint>

class AnkiBackend;
class QTcpServer;
class QTcpSocket;

/// AnkiConnect-compatible local HTTP API (B15, port of the foosoft/anki-connect
/// add-on). Listens on 127.0.0.1 only and speaks the upstream JSON protocol —
/// POST with {"action", "version", "params"}, replied as {"result", "error"} —
/// translating each action onto the backend's protobuf services. A practical
/// subset; unknown actions answer the upstream "unsupported action" error.
/// Everything runs on the GUI event loop, same thread as every other backend
/// call, so requests are handled strictly one at a time.
class AnkiConnectServer : public QObject
{
    Q_OBJECT

public:
    /// port 0 lets the OS pick a free port (used by the test gate).
    AnkiConnectServer(AnkiBackend *backend, quint16 port, QObject *parent = nullptr);
    ~AnkiConnectServer() override;

    bool start(QString *error);
    void stop();
    quint16 port() const;

private:
    void onNewConnection();
    void onReadyRead();
    void handleRequest(QTcpSocket *socket, const QByteArray &method, const QByteArray &body);
    void sendResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                      const QByteArray &body, bool cors);

    /// Returns the action's "result" value; an empty-but-valid JSON object
    /// result with a set *error means failure (result becomes null).
    QJsonValue dispatch(const QString &action, const QJsonObject &params, QString *error);

    AnkiBackend *m_backend = nullptr;
    QTcpServer *m_server = nullptr;
    quint16 m_port = 0;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};
