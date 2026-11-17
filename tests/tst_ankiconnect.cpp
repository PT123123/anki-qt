#include <QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QTimer>

#include "anki_backend.h"
#include "ankiconnect.h"

// B15 · AnkiConnect 本地 HTTP API 门。真 dll + 真 socket：起后端、起服务器
// （端口 0 = 系统分配），然后用 QTcpSocket 发原始 HTTP 请求断 JSON 响应。
// 事件循环只在每条请求期间跑（QEventLoop），与服务器的 QTcpServer 同线程。

namespace {

const char *const kProbeDeck = "AnkiConnect\xe6\x8e\xa2\xe9\x92\x88"; // AnkiConnect探针

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    if (!fromEnv.isEmpty()) {
        return fromEnv;
    }
    return QStringLiteral(ANKI_CXX_DLL_DEFAULT);
}

QString collectionDir()
{
    QString dir = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (dir.isEmpty()) {
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-ankiconnect");
    }
    return dir;
}

/// One-time fresh start: called from initTestCase only. The plain
/// collectionDir() above must never wipe — a second call would delete the
/// media folder out from under the open backend (observed as the missing
/// ankiconnect-probe.txt).
QString freshCollectionDir()
{
    const QString dir = collectionDir();
    QDir parent(QFileInfo(dir).absolutePath());
    if (parent.exists(dir)) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

struct HttpReply
{
    int status = 0;
    QByteArray body;
};

bool bodyComplete(const QByteArray &raw, int *contentLength)
{
    const int headerEnd = raw.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        return false;
    }
    *contentLength = 0;
    const QList<QByteArray> lines = raw.left(headerEnd).split('\n');
    for (const QByteArray &line : lines) {
        const QByteArray trimmed = line.trimmed();
        // QByteArray::startsWith has no case-sensitivity overload, compare lowered
        if (trimmed.left(15).toLower() == QByteArrayLiteral("content-length:")) {
            *contentLength = trimmed.mid(15).trimmed().toInt();
        }
    }
    return raw.size() >= headerEnd + 4 + *contentLength;
}

HttpReply httpRequest(quint16 port, const QByteArray &rawRequest, QString *error)
{
    QTcpSocket socket;
    HttpReply reply;
    int contentLength = 0;
    bool aborted = false;
    QEventLoop loop;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&socket, &QTcpSocket::connected, &socket, [&socket, rawRequest]() {
        socket.write(rawRequest);
    });
    QObject::connect(&socket, &QTcpSocket::readyRead, &socket, [&]() {
        reply.body += socket.readAll(); // headers arrive here first
    });
    QObject::connect(&socket, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
    // RemoteHostClosed is the normal end of a Connection: close response —
    // aborting on it skips the last bodyComplete (the observed failure mode).
    QObject::connect(&socket, &QTcpSocket::errorOccurred, &loop,
                     [&](QAbstractSocket::SocketError err) {
                         if (err != QAbstractSocket::RemoteHostClosedError) {
                             aborted = true;
                         }
                         loop.quit();
                     });
    QObject::connect(&watchdog, &QTimer::timeout, &loop, [&]() {
        aborted = true;
        loop.quit();
    });

    // connectToHost is async: the first loop.iteration must run while the
    // socket is still ConnectingState, or the whole exchange never happens.
    socket.connectToHost(QHostAddress::LocalHost, port);
    watchdog.start(8000);
    while (!aborted && !bodyComplete(reply.body, &contentLength)
           && (socket.state() == QTcpSocket::ConnectedState
               || socket.state() == QTcpSocket::ConnectingState
               || socket.state() == QTcpSocket::BoundState
               || socket.state() == QTcpSocket::HostLookupState)) {
        loop.exec();
    }
    watchdog.stop();

    const int headerEnd = reply.body.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        *error = QStringLiteral("no HTTP header in reply (%1 bytes, aborted=%2)")
                     .arg(reply.body.size())
                     .arg(aborted);
        return {};
    }
    const QList<QByteArray> lines = reply.body.left(headerEnd).split(' ');
    reply.status = lines.value(1).toInt();
    reply.body = reply.body.mid(headerEnd + 4, contentLength);
    return reply;
}

/// Sends one AnkiConnect action and returns the parsed reply. Transport-level
/// failures never assert here (a helper cannot QVERIFY): they surface as a
/// {"error": "transport: …"} reply, which the callers' error.isNull() checks
/// turn into red.
QJsonObject sendAction(quint16 port, const QString &action, const QJsonObject &params,
                       QJsonObject *wholeReply = nullptr)
{
    QJsonObject request;
    request.insert(QStringLiteral("action"), action);
    request.insert(QStringLiteral("version"), 6);
    if (!params.isEmpty()) {
        request.insert(QStringLiteral("params"), params);
    }
    const QByteArray payload = QJsonDocument(request).toJson(QJsonDocument::Compact);
    QByteArray raw = "POST / HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\n";
    raw += "Content-Length: " + QByteArray::number(payload.size()) + "\r\n\r\n";
    raw += payload;

    QString error;
    QJsonObject parsed;
    const HttpReply reply = httpRequest(port, raw, &error);
    if (!error.isEmpty()) {
        qWarning() << "transport failure:" << error;
        parsed.insert(QStringLiteral("error"), QStringLiteral("transport: %1").arg(error));
    } else if (reply.status != 200) {
        qWarning() << "unexpected status" << reply.status;
        parsed.insert(QStringLiteral("error"), QStringLiteral("status %1").arg(reply.status));
    } else {
        parsed = QJsonDocument::fromJson(reply.body).object();
        if (parsed.isEmpty()) {
            parsed.insert(QStringLiteral("error"), QStringLiteral("unparseable reply body"));
        }
    }
    if (wholeReply) {
        *wholeReply = parsed;
    }
    return parsed;
}

} // namespace

class TestAnkiConnect : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void versionPermissionAndUnknownActions();
    void deckAndModelQueries();
    void searchAndInfoRoundTrip();
    void addNoteViaApi();
    void tagsRoundTrip();
    void suspendBuryRoundTrip();
    void mediaAndMalformedRequests();

private:
    AnkiBackend *m_backend = nullptr;
    AnkiConnectServer *m_server = nullptr;
    qint64 m_deckId = 0;
    qint64 m_noteId = 0;
    QString m_modelName;
};

void TestAnkiConnect::initTestCase()
{
    QVERIFY2(QFileInfo::exists(dllPath()),
             qPrintable(QStringLiteral("backend dll not built: %1").arg(dllPath())));

    m_backend = new AnkiBackend();
    QString error;
    QVERIFY2(m_backend->load(dllPath(), &error), qPrintable(error));
    const QString dir = freshCollectionDir();
    QVERIFY2(m_backend->start(dir + QStringLiteral("/collection.anki2"),
                              dir + QStringLiteral("/media"),
                              dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    m_deckId = m_backend->addDeck(QString::fromUtf8(kProbeDeck), &error);
    QVERIFY2(m_deckId > 0, qPrintable(error));
    const qint64 notetypeId = m_backend->defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));

    m_noteId = m_backend->addNote(notetypeId, m_deckId,
                                  {QStringLiteral("探针正面"), QStringLiteral("探针背面")}, &error);
    QVERIFY2(m_noteId > 0, qPrintable(error));

    // The model the JSON actions exercise must be the one the fixture note
    // actually uses — notetypeNames().first() is 图片遮盖 in a zh-CN collection.
    const NoteData fixtureNote = m_backend->note(m_noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    for (const auto &entry : m_backend->notetypeNames(&error)) {
        if (entry.id == fixtureNote.notetypeId) {
            m_modelName = entry.name;
        }
    }
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!m_modelName.isEmpty());

    // no QObject parent: the slot deletes both explicitly (a parent would
    // double-delete after cleanupTestCase).
    m_server = new AnkiConnectServer(m_backend, 0);
    QVERIFY2(m_server->start(&error), qPrintable(error));
    QVERIFY(m_server->port() > 0);
}

void TestAnkiConnect::cleanupTestCase()
{
    delete m_server;
    m_server = nullptr;
    delete m_backend;
    m_backend = nullptr;
}

void TestAnkiConnect::versionPermissionAndUnknownActions()
{
    const QJsonObject versionReply = sendAction(m_server->port(), QStringLiteral("version"), {});
    QCOMPARE(versionReply.value(QStringLiteral("result")).toInt(), 6);
    QVERIFY(versionReply.value(QStringLiteral("error")).isNull());

    const QJsonObject permission =
        sendAction(m_server->port(), QStringLiteral("requestPermission"), {});
    QCOMPARE(permission.value(QStringLiteral("result")).toObject()
                 .value(QStringLiteral("permission")).toString(),
             QStringLiteral("granted"));

    const QJsonObject unknown =
        sendAction(m_server->port(), QStringLiteral("noSuchAction"), {});
    QVERIFY(!unknown.value(QStringLiteral("error")).isNull());
    QVERIFY(unknown.value(QStringLiteral("error")).toString()
                .contains(QStringLiteral("unsupported action")));
    QVERIFY(unknown.value(QStringLiteral("result")).isNull());
}

void TestAnkiConnect::deckAndModelQueries()
{
    const QJsonArray decks =
        sendAction(m_server->port(), QStringLiteral("deckNames"), {})
            .value(QStringLiteral("result")).toArray();
    QVERIFY(decks.contains(QJsonValue(QString::fromUtf8(kProbeDeck))));

    bool deckFound = false;
    for (const auto &entry :
         sendAction(m_server->port(), QStringLiteral("deckNamesAndIds"), {})
             .value(QStringLiteral("result")).toArray()) {
        const QJsonObject deck = entry.toObject();
        if (deck.value(QStringLiteral("name")).toString() == QString::fromUtf8(kProbeDeck)) {
            QCOMPARE(deck.value(QStringLiteral("id")).toDouble(), double(m_deckId));
            deckFound = true;
        }
    }
    QVERIFY(deckFound);

    const QJsonArray models =
        sendAction(m_server->port(), QStringLiteral("modelNames"), {})
            .value(QStringLiteral("result")).toArray();
    QVERIFY(!models.isEmpty());

    const QJsonArray fields =
        sendAction(m_server->port(), QStringLiteral("modelFieldNames"),
                   QJsonObject{{QStringLiteral("modelName"), m_modelName}})
            .value(QStringLiteral("result")).toArray();
    QCOMPARE(fields.size(), 2);
}

void TestAnkiConnect::searchAndInfoRoundTrip()
{
    const QString deckQuery =
        QStringLiteral("deck:\"%1\"").arg(QString::fromUtf8(kProbeDeck));

    const QJsonArray cards = sendAction(m_server->port(), QStringLiteral("findCards"),
                                        QJsonObject{{QStringLiteral("query"), deckQuery}})
                                 .value(QStringLiteral("result")).toArray();
    QCOMPARE(cards.size(), 1);
    const qint64 cardId = static_cast<qint64>(cards.first().toDouble());

    const QJsonArray notes = sendAction(m_server->port(), QStringLiteral("findNotes"),
                                        QJsonObject{{QStringLiteral("query"), deckQuery}})
                                 .value(QStringLiteral("result")).toArray();
    QCOMPARE(notes.size(), 1);
    QCOMPARE(static_cast<qint64>(notes.first().toDouble()), m_noteId);

    const QJsonObject cardInfo =
        sendAction(m_server->port(), QStringLiteral("cardsInfo"),
                   QJsonObject{{QStringLiteral("cards"), QJsonArray{cards.first()}}})
            .value(QStringLiteral("result")).toArray().first().toObject();
    QCOMPARE(cardInfo.value(QStringLiteral("deck")).toString(), QString::fromUtf8(kProbeDeck));
    QCOMPARE(static_cast<qint64>(cardInfo.value(QStringLiteral("noteId")).toDouble()), m_noteId);
    const QJsonObject fields = cardInfo.value(QStringLiteral("fields")).toObject();
    QCOMPARE(fields.size(), 2);
    QCOMPARE(fields.value(fields.keys().first()).toString(), QStringLiteral("探针正面"));
    QCOMPARE(cardInfo.value(QStringLiteral("reps")).toDouble(), 0.0);

    const QJsonObject noteInfo =
        sendAction(m_server->port(), QStringLiteral("notesInfo"),
                   QJsonObject{{QStringLiteral("notes"), QJsonArray{notes.first()}}})
            .value(QStringLiteral("result")).toArray().first().toObject();
    const QJsonArray fieldRows = noteInfo.value(QStringLiteral("fields")).toArray();
    QCOMPARE(fieldRows.size(), 2);
    QCOMPARE(fieldRows.first().toObject().value(QStringLiteral("value")).toString(),
             QStringLiteral("探针正面"));
}

void TestAnkiConnect::addNoteViaApi()
{
    const QJsonArray models =
        sendAction(m_server->port(), QStringLiteral("modelNames"), {})
            .value(QStringLiteral("result")).toArray();
    const QJsonArray fieldNames =
        sendAction(m_server->port(), QStringLiteral("modelFieldNames"),
                   QJsonObject{{QStringLiteral("modelName"), m_modelName}})
            .value(QStringLiteral("result")).toArray();

    QJsonObject fields;
    fields.insert(fieldNames.first().toString(), QStringLiteral("接口新增正面"));
    fields.insert(fieldNames.last().toString(), QStringLiteral("接口新增背面"));

    const QJsonObject added =
        sendAction(m_server->port(), QStringLiteral("addNote"),
                   QJsonObject{
                       {QStringLiteral("note"),
                        QJsonObject{{QStringLiteral("deckName"), QString::fromUtf8(kProbeDeck)},
                                    {QStringLiteral("modelName"), m_modelName},
                                    {QStringLiteral("fields"), fields},
                                    {QStringLiteral("tags"), QJsonArray{QStringLiteral("api-note-tag")}}}}});
    QVERIFY(added.value(QStringLiteral("result")).toDouble() > 0);
    QVERIFY(added.value(QStringLiteral("error")).isNull());

    // the add_note wire path carries no tags — the bridge applies them via the
    // tags service after the note exists (fixed during GUI probe, 2026-11-18)
    const qint64 addedId = static_cast<qint64>(added.value(QStringLiteral("result")).toDouble());
    const QStringList tags = m_backend->allTags(nullptr);
    QVERIFY2(tags.contains(QStringLiteral("api-note-tag")),
             qPrintable(QStringLiteral("tags after addNote: %1").arg(tags.join(QChar(',')))));
    Q_UNUSED(addedId);

    // a note with a missing model fails cleanly; addNotes degrades per-note
    const QJsonObject badModel =
        sendAction(m_server->port(), QStringLiteral("addNote"),
                   QJsonObject{
                       {QStringLiteral("note"),
                        QJsonObject{{QStringLiteral("deckName"), QString::fromUtf8(kProbeDeck)},
                                    {QStringLiteral("modelName"), QStringLiteral("无此模板")},
                                    {QStringLiteral("fields"), fields}}}});
    QVERIFY(!badModel.value(QStringLiteral("error")).isNull());

    const QJsonArray batch =
        sendAction(m_server->port(), QStringLiteral("addNotes"),
                   QJsonObject{{QStringLiteral("notes"),
                                QJsonArray{QJsonObject{{QStringLiteral("deckName"),
                                                        QString::fromUtf8(kProbeDeck)},
                                                        {QStringLiteral("modelName"),
                                                         QStringLiteral("无此模板")},
                                                        {QStringLiteral("fields"), fields}}}}})
            .value(QStringLiteral("result")).toArray();
    QCOMPARE(batch.size(), 1);
    QVERIFY(batch.first().isNull());
}

void TestAnkiConnect::tagsRoundTrip()
{
    const QJsonObject added = sendAction(m_server->port(), QStringLiteral("addTags"),
                                         QJsonObject{{QStringLiteral("notes"),
                                                      QJsonArray{static_cast<double>(m_noteId)}},
                                                     {QStringLiteral("tags"),
                                                      QStringLiteral("probe-tag-1 probe-tag-2")}});
    QCOMPARE(added.value(QStringLiteral("result")).toBool(), true);

    const QJsonArray tags = sendAction(m_server->port(), QStringLiteral("getTags"), {})
                                .value(QStringLiteral("result")).toArray();
    QVERIFY(tags.contains(QJsonValue(QStringLiteral("probe-tag-1"))));

    QCOMPARE(sendAction(m_server->port(), QStringLiteral("removeTags"),
                        QJsonObject{{QStringLiteral("notes"),
                                     QJsonArray{static_cast<double>(m_noteId)}},
                                    {QStringLiteral("tags"), QStringLiteral("probe-tag-1")}})
                 .value(QStringLiteral("result")).toBool(),
             true);
    const NoteData note = m_backend->note(m_noteId, nullptr);
    QVERIFY(!note.tags.contains(QStringLiteral("probe-tag-1")));
    QVERIFY(note.tags.contains(QStringLiteral("probe-tag-2")));
}

void TestAnkiConnect::suspendBuryRoundTrip()
{
    const QString deckQuery =
        QStringLiteral("deck:\"%1\"").arg(QString::fromUtf8(kProbeDeck));
    const QVector<qint64> cardIds = m_backend->searchCards(deckQuery, nullptr);
    QCOMPARE(cardIds.size(), 2); // the fixture note + the one added through the API

    const QJsonArray idJson{static_cast<double>(cardIds.first())};
    QCOMPARE(sendAction(m_server->port(), QStringLiteral("suspend"),
                        QJsonObject{{QStringLiteral("cards"), idJson}})
                 .value(QStringLiteral("result")).toBool(),
             true);
    QCOMPARE(m_backend->cardState(cardIds.first(), nullptr).queue, -1);

    QCOMPARE(sendAction(m_server->port(), QStringLiteral("unsuspend"),
                        QJsonObject{{QStringLiteral("cards"), idJson}})
                 .value(QStringLiteral("result")).toBool(),
             true);
    QCOMPARE(m_backend->cardState(cardIds.first(), nullptr).queue, 0);

    QCOMPARE(sendAction(m_server->port(), QStringLiteral("bury"),
                        QJsonObject{{QStringLiteral("cards"), idJson}})
                 .value(QStringLiteral("result")).toBool(),
             true);
    // bury_or_suspend_cards records SchedBuried(-2) in this build (see tst_backend)
    QCOMPARE(m_backend->cardState(cardIds.first(), nullptr).queue, -2);
    QCOMPARE(sendAction(m_server->port(), QStringLiteral("unsuspend"),
                        QJsonObject{{QStringLiteral("cards"), idJson}})
                 .value(QStringLiteral("result")).toBool(),
             true);

    const QJsonObject ease = sendAction(m_server->port(), QStringLiteral("getEaseOfCards"),
                                        QJsonObject{{QStringLiteral("cards"), idJson}})
                                 .value(QStringLiteral("result")).toObject();
    QCOMPARE(ease.value(QString::number(cardIds.first())).toDouble(), 0.0); // never reviewed

    const QJsonArray notesOfCards =
        sendAction(m_server->port(), QStringLiteral("cardsToNotes"),
                   QJsonObject{{QStringLiteral("cards"), idJson}})
            .value(QStringLiteral("result")).toArray();
    QCOMPARE(notesOfCards.first().toDouble(), double(m_noteId));
}

void TestAnkiConnect::mediaAndMalformedRequests()
{
    // "foobar" in base64
    const QJsonObject stored =
        sendAction(m_server->port(), QStringLiteral("storeMediaFile"),
                   QJsonObject{{QStringLiteral("filename"), QStringLiteral("ankiconnect-probe.txt")},
                               {QStringLiteral("data"), QStringLiteral("Zm9vYmFy")}});
    QCOMPARE(stored.value(QStringLiteral("result")).toString(),
             QStringLiteral("ankiconnect-probe.txt"));
    QVERIFY(QFile::exists(collectionDir() + QStringLiteral("/media/ankiconnect-probe.txt")));

    // malformed JSON body must answer {"error": …} with 200, not kill the server
    QString error;
    const HttpReply bad = httpRequest(m_server->port(),
                                      "POST / HTTP/1.1\r\nContent-Length: 7\r\n\r\nnotjson",
                                      &error);
    QVERIFY2(bad.status == 200, qPrintable(error));
    QVERIFY(!QJsonDocument::fromJson(bad.body).object().value(QStringLiteral("error")).isNull());

    // legacy version is refused
    QJsonObject request;
    request.insert(QStringLiteral("action"), QStringLiteral("version"));
    request.insert(QStringLiteral("version"), 5);
    const QByteArray payload = QJsonDocument(request).toJson(QJsonDocument::Compact);
    QByteArray raw = "POST / HTTP/1.1\r\nContent-Length: ";
    raw += QByteArray::number(payload.size()) + "\r\n\r\n" + payload;
    const HttpReply legacy = httpRequest(m_server->port(), raw, &error);
    QVERIFY2(legacy.status == 200, qPrintable(error));
    QVERIFY(QJsonDocument::fromJson(legacy.body).object().value(QStringLiteral("error"))
                .toString()
                .contains(QStringLiteral("unsupported version")));

    // the server survives all of the above
    QCOMPARE(sendAction(m_server->port(), QStringLiteral("version"), {})
                 .value(QStringLiteral("result")).toInt(),
             6);
}

QTEST_GUILESS_MAIN(TestAnkiConnect)
#include "tst_ankiconnect.moc"
