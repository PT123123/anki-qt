#include "ankiconnect.h"

#include "anki_backend.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>

namespace {

constexpr quint64 kProtocolVersion = 6;

QJsonValue idListToJson(const QVector<qint64> &ids)
{
    QJsonArray array;
    for (const qint64 id : ids) {
        array.append(static_cast<qint64>(id));
    }
    return array;
}

QVector<qint64> idListFromJson(const QJsonValue &value)
{
    QVector<qint64> out;
    const QJsonArray array = value.toArray();
    for (const auto &entry : array) {
        out.append(static_cast<qint64>(entry.toDouble(0)));
    }
    return out;
}

/// Upstream accepts both a bare id and a one-element list in some params; we
/// only take arrays, so wrap a bare number to be forgiving.
QVector<qint64> cardIdsFromParams(const QJsonObject &params, const char *key)
{
    const QJsonValue value = params.value(QLatin1String(key));
    if (value.isArray()) {
        return idListFromJson(value);
    }
    if (value.isDouble()) {
        return {static_cast<qint64>(value.toDouble(0))};
    }
    return {};
}

QStringList stringListFromJson(const QJsonValue &value)
{
    QStringList out;
    const QJsonArray array = value.toArray();
    for (const auto &entry : array) {
        out << entry.toString();
    }
    return out;
}

QJsonObject makeIdName(qint64 id, const QString &name)
{
    return QJsonObject{{QStringLiteral("id"), static_cast<qint64>(id)},
                       {QStringLiteral("name"), name}};
}

const char *const kWelcomePage =
    "<html><head><title>anki-qt AnkiConnect</title></head><body>"
    "<h1>AnkiConnect</h1>"
    "<p>anki-qt local API — POST JSON to this endpoint, e.g.:</p>"
    "<pre>{\"action\": \"version\", \"version\": 6}</pre>"
    "<p>Supported actions: version, requestPermission, deckNames, deckNamesAndIds, "
    "modelNames, modelNamesAndIds, modelFieldNames, modelFields, findCards, findNotes, "
    "cardsInfo, notesInfo, addNote, addNotes, addTags, removeTags, getTags, suspend, "
    "unsuspend, bury, getEaseOfCards, cardsToNotes, storeMediaFile, sync.</p>"
    "</body></html>";

} // namespace

AnkiConnectServer::AnkiConnectServer(AnkiBackend *backend, quint16 port, QObject *parent)
    : QObject(parent)
    , m_backend(backend)
    , m_port(port)
{
}

AnkiConnectServer::~AnkiConnectServer()
{
    stop();
}

bool AnkiConnectServer::start(QString *error)
{
    stop();
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &AnkiConnectServer::onNewConnection);
    if (!m_server->listen(QHostAddress::LocalHost, m_port)) {
        if (error) {
            *error = QStringLiteral("AnkiConnect 端口 %1 监听失败：%2")
                         .arg(m_port)
                         .arg(m_server->errorString());
        }
        m_server->deleteLater();
        m_server = nullptr;
        return false;
    }
    m_port = m_server->serverPort();
    return true;
}

void AnkiConnectServer::stop()
{
    if (!m_server) {
        return;
    }
    m_server->close();
    m_server->deleteLater();
    m_server = nullptr;
    for (auto it = m_buffers.begin(); it != m_buffers.end(); ++it) {
        it.key()->disconnectFromHost();
    }
    m_buffers.clear();
}

quint16 AnkiConnectServer::port() const
{
    return m_port;
}

void AnkiConnectServer::onNewConnection()
{
    while (m_server->hasPendingConnections()) {
        auto *socket = m_server->nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, this, &AnkiConnectServer::onReadyRead);
        connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
        m_buffers[socket] = QByteArray();
    }
}

void AnkiConnectServer::onReadyRead()
{
    auto *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket) {
        return;
    }
    QByteArray &buffer = m_buffers[socket];
    buffer += socket->readAll();

    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        return;
    }
    // enough of the headers arrived to read the length once
    int contentLength = 0;
    const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
    for (const QByteArray &line : lines) {
        const QByteArray trimmed = line.trimmed();
        // QByteArray::startsWith has no case-sensitivity overload, compare lowered
        if (trimmed.left(15).toLower() == QByteArrayLiteral("content-length:")) {
            contentLength = trimmed.mid(15).trimmed().toInt();
        }
    }
    if (buffer.size() < headerEnd + 4 + contentLength) {
        return; // body still in flight
    }

    const QByteArray method = lines.value(0).split(' ').value(0).trimmed();
    const QByteArray body = buffer.mid(headerEnd + 4, contentLength);
    m_buffers.remove(socket);

    handleRequest(socket, method, body);
}

void AnkiConnectServer::handleRequest(QTcpSocket *socket, const QByteArray &method,
                                      const QByteArray &body)
{
    if (method == "OPTIONS") {
        // CORS preflight: Yomichan & co. need it to talk from a browser origin.
        sendResponse(socket, 204, "text/plain", {}, true);
        return;
    }
    if (method != "POST") {
        sendResponse(socket, 200, "text/html; charset=utf-8", kWelcomePage, true);
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
    QJsonObject reply;
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        reply.insert(QStringLiteral("result"), QJsonValue(QJsonValue::Null));
        reply.insert(QStringLiteral("error"),
                     QStringLiteral("invalid request: %1").arg(parseError.errorString()));
        sendResponse(socket, 200, "application/json",
                     QJsonDocument(reply).toJson(QJsonDocument::Compact), true);
        return;
    }

    const QJsonObject request = document.object();
    const QString action = request.value(QStringLiteral("action")).toString();
    quint64 version = kProtocolVersion;
    if (request.contains(QStringLiteral("version"))) {
        version = static_cast<quint64>(request.value(QStringLiteral("version")).toDouble(0));
    }

    QString error;
    QJsonValue result(QJsonValue::Null);
    if (version > kProtocolVersion) {
        error = QStringLiteral("unsupported version: %1").arg(version);
    } else if (version < kProtocolVersion) {
        // upstream answers legacy clients with the wrapped array form; the
        // subset here keeps it simple and refuses them instead.
        error = QStringLiteral("unsupported version: %1 (use 6)").arg(version);
    } else {
        result = dispatch(action, request.value(QStringLiteral("params")).toObject(), &error);
    }

    reply.insert(QStringLiteral("result"), error.isEmpty() ? result : QJsonValue(QJsonValue::Null));
    reply.insert(QStringLiteral("error"), error.isEmpty() ? QJsonValue(QJsonValue::Null) : error);
    sendResponse(socket, 200, "application/json",
                 QJsonDocument(reply).toJson(QJsonDocument::Compact), true);
}

void AnkiConnectServer::sendResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                                     const QByteArray &body, bool cors)
{
    if (!socket) {
        return;
    }
    QByteArray head = QStringLiteral("HTTP/1.1 %1 OK\r\n").arg(status).toUtf8();
    head += "Content-Type: " + contentType + "\r\n";
    if (cors) {
        head += "Access-Control-Allow-Origin: *\r\n";
        head += "Access-Control-Allow-Headers: *\r\n";
        head += "Access-Control-Allow-Methods: POST, OPTIONS\r\n";
    }
    head += "Connection: close\r\n";
    head += "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n";
    socket->write(head + body);
    socket->flush();
    socket->disconnectFromHost();
}

QJsonValue AnkiConnectServer::dispatch(const QString &action, const QJsonObject &params,
                                       QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error) {
            *error = message;
        }
        return QJsonValue(QJsonValue::Null);
    };

    // ---- trivial ----
    if (action == QStringLiteral("version")) {
        return static_cast<qint64>(kProtocolVersion);
    }
    if (action == QStringLiteral("requestPermission")) {
        return QJsonObject{{QStringLiteral("permission"), QStringLiteral("granted")},
                           {QStringLiteral("requireApiKey"), false},
                           {QStringLiteral("version"), static_cast<qint64>(kProtocolVersion)}};
    }
    if (action == QStringLiteral("sync")) {
        return fail(QStringLiteral("sync is not available in anki-qt"));
    }

    // ---- decks / models ----
    if (action == QStringLiteral("deckNames") || action == QStringLiteral("modelNames")
        || action == QStringLiteral("deckNamesAndIds") || action == QStringLiteral("modelNamesAndIds")) {
        const bool decks = action.startsWith(QLatin1String("deck"));
        const bool withIds = action.endsWith(QLatin1String("AndIds"));
        QString backendError;
        QJsonArray array;
        if (decks) {
            const auto entries = m_backend->deckNames(&backendError);
            if (!backendError.isEmpty()) {
                return fail(backendError);
            }
            for (const auto &entry : entries) {
                array.append(withIds ? makeIdName(entry.id, entry.name)
                                     : QJsonValue(entry.name));
            }
        } else {
            const auto entries = m_backend->notetypeNames(&backendError);
            if (!backendError.isEmpty()) {
                return fail(backendError);
            }
            for (const auto &entry : entries) {
                array.append(withIds ? makeIdName(entry.id, entry.name)
                                     : QJsonValue(entry.name));
            }
        }
        return array;
    }
    if (action == QStringLiteral("modelFieldNames") || action == QStringLiteral("modelFields")) {
        const QString model = params.value(QStringLiteral("modelName")).toString();
        QString backendError;
        const auto models = m_backend->notetypeNames(&backendError);
        if (!backendError.isEmpty()) {
            return fail(backendError);
        }
        qint64 modelId = -1;
        for (const auto &entry : models) {
            if (entry.name == model) {
                modelId = entry.id;
                break;
            }
        }
        if (modelId < 0) {
            return fail(QStringLiteral("model was not found: %1").arg(model));
        }
        const QStringList fields = m_backend->notetypeFieldNames(modelId, &backendError);
        if (!backendError.isEmpty()) {
            return fail(backendError);
        }
        return QJsonArray::fromStringList(fields);
    }

    // ---- search ----
    if (action == QStringLiteral("findCards") || action == QStringLiteral("findNotes")) {
        const QString query = params.value(QStringLiteral("query")).toString();
        QString backendError;
        const QVector<qint64> ids = action == QStringLiteral("findCards")
            ? m_backend->searchCards(query, &backendError)
            : m_backend->searchNotes(query, &backendError);
        if (!backendError.isEmpty()) {
            return fail(backendError);
        }
        return idListToJson(ids);
    }

    // ---- card / note payloads ----
    if (action == QStringLiteral("cardsInfo") || action == QStringLiteral("getEaseOfCards")
        || action == QStringLiteral("cardsToNotes")) {
        const QVector<qint64> cardIds = cardIdsFromParams(params, "cards");
        if (cardIds.isEmpty()) {
            return fail(QStringLiteral("cards param must be a non-empty id list"));
        }
        if (action == QStringLiteral("getEaseOfCards")) {
            QJsonObject ease;
            for (const qint64 id : cardIds) {
                const CardFullData card = m_backend->cardFull(id, error);
                if (!error->isEmpty()) {
                    return QJsonValue(QJsonValue::Null);
                }
                ease.insert(QString::number(id), static_cast<qint64>(card.easePermill));
            }
            return ease;
        }
        if (action == QStringLiteral("cardsToNotes")) {
            QJsonArray notes;
            for (const qint64 id : cardIds) {
                const CardFullData card = m_backend->cardFull(id, error);
                if (!error->isEmpty()) {
                    return QJsonValue(QJsonValue::Null);
                }
                notes.append(static_cast<qint64>(card.noteId));
            }
            return notes;
        }

        QJsonArray cards;
        // name lookups done once: deck id → name, notetype id → name
        QHash<qint64, QString> deckNames;
        for (const auto &entry : m_backend->deckNames(error)) {
            deckNames[entry.id] = entry.name;
        }
        if (!error->isEmpty()) {
            return QJsonValue(QJsonValue::Null);
        }
        QHash<qint64, QString> modelNames;
        for (const auto &entry : m_backend->notetypeNames(error)) {
            modelNames[entry.id] = entry.name;
        }
        if (!error->isEmpty()) {
            return QJsonValue(QJsonValue::Null);
        }
        for (const qint64 id : cardIds) {
            const CardFullData card = m_backend->cardFull(id, error);
            if (!error->isEmpty()) {
                return QJsonValue(QJsonValue::Null);
            }
            const NoteData note = m_backend->note(card.noteId, error);
            if (!error->isEmpty()) {
                return QJsonValue(QJsonValue::Null);
            }
            const QStringList fieldNames =
                m_backend->notetypeFieldNames(note.notetypeId, error);
            if (!error->isEmpty()) {
                return QJsonValue(QJsonValue::Null);
            }
            QJsonObject fields;
            for (int i = 0; i < fieldNames.size() && i < note.fields.size(); ++i) {
                fields.insert(fieldNames.at(i), note.fields.at(i));
            }
            cards.append(QJsonObject{
                {QStringLiteral("id"), static_cast<qint64>(card.cardId)},
                {QStringLiteral("noteId"), static_cast<qint64>(card.noteId)},
                {QStringLiteral("deck"), deckNames.value(card.deckId)},
                {QStringLiteral("modelName"), modelNames.value(note.notetypeId)},
                {QStringLiteral("ord"), static_cast<qint64>(card.templateOrd)},
                {QStringLiteral("type"), static_cast<qint64>(card.ctype)},
                {QStringLiteral("queue"), static_cast<qint64>(card.queue)},
                {QStringLiteral("due"), static_cast<qint64>(card.due)},
                {QStringLiteral("interval"), static_cast<qint64>(card.intervalDays)},
                {QStringLiteral("factor"), static_cast<qint64>(card.easePermill)},
                {QStringLiteral("reps"), static_cast<qint64>(card.reps)},
                {QStringLiteral("lapses"), static_cast<qint64>(card.lapses)},
                {QStringLiteral("flags"), static_cast<qint64>(card.flags)},
                {QStringLiteral("fields"), fields},
            });
        }
        return cards;
    }
    if (action == QStringLiteral("notesInfo")) {
        const QVector<qint64> noteIds = cardIdsFromParams(params, "notes");
        if (noteIds.isEmpty()) {
            return fail(QStringLiteral("notes param must be a non-empty id list"));
        }
        QJsonArray notes;
        for (const qint64 id : noteIds) {
            const NoteData note = m_backend->note(id, error);
            if (!error->isEmpty()) {
                return QJsonValue(QJsonValue::Null);
            }
            const QStringList fieldNames = m_backend->notetypeFieldNames(note.notetypeId, error);
            if (!error->isEmpty()) {
                return QJsonValue(QJsonValue::Null);
            }
            QJsonArray fields;
            for (int i = 0; i < fieldNames.size(); ++i) {
                fields.append(QJsonObject{
                    {QStringLiteral("name"), fieldNames.at(i)},
                    {QStringLiteral("order"), i},
                    {QStringLiteral("value"), i < note.fields.size() ? note.fields.at(i)
                                                                     : QString()},
                });
            }
            notes.append(QJsonObject{
                {QStringLiteral("noteId"), static_cast<qint64>(note.id)},
                {QStringLiteral("guid"), note.guid},
                {QStringLiteral("tags"), QJsonArray::fromStringList(note.tags)},
                {QStringLiteral("fields"), fields},
            });
        }
        return notes;
    }

    // ---- adding ----
    if (action == QStringLiteral("addNote") || action == QStringLiteral("addNotes")) {
        const auto buildOne = [this, error](const QJsonObject &note) -> qint64 {
            const QString deckName = note.value(QStringLiteral("deckName")).toString();
            const QString modelName = note.value(QStringLiteral("modelName")).toString();
            const QJsonObject fieldsJson = note.value(QStringLiteral("fields")).toObject();

            qint64 deckId = -1;
            for (const auto &entry : m_backend->deckNames(error)) {
                if (entry.name == deckName) {
                    deckId = entry.id;
                    break;
                }
            }
            if (!error->isEmpty()) {
                return -1;
            }
            if (deckId < 0) {
                deckId = m_backend->addDeck(deckName, error); // upstream creates missing decks
                if (!error->isEmpty() || deckId < 0) {
                    return -1;
                }
            }
            qint64 modelId = -1;
            for (const auto &entry : m_backend->notetypeNames(error)) {
                if (entry.name == modelName) {
                    modelId = entry.id;
                    break;
                }
            }
            if (!error->isEmpty() || modelId < 0) {
                if (error->isEmpty()) {
                    *error = QStringLiteral("model was not found: %1").arg(modelName);
                }
                return -1;
            }
            const QStringList fieldNames = m_backend->notetypeFieldNames(modelId, error);
            if (!error->isEmpty()) {
                return -1;
            }
            QStringList values;
            for (const QString &name : fieldNames) {
                if (!fieldsJson.contains(name)) {
                    *error = QStringLiteral("field was not found in note: %1").arg(name);
                    return -1;
                }
                values << fieldsJson.value(name).toString();
            }
            const qint64 noteId = m_backend->addNote(modelId, deckId, values, error);
            if (noteId <= 0 || !error->isEmpty()) {
                return noteId;
            }
            // the add_note wire path carries no tags — apply them via the tags
            // service like upstream does after the note exists
            const auto tagsJson = note.value(QStringLiteral("tags"));
            if (tagsJson.isArray()) {
                QStringList tagList;
                for (const auto &tag : tagsJson.toArray()) {
                    const QString value = tag.toString();
                    if (!value.isEmpty()) {
                        tagList << value;
                    }
                }
                if (!tagList.isEmpty()) {
                    m_backend->addNoteTags({noteId}, tagList.join(QLatin1Char(' ')), error);
                }
            }
            return noteId;
        };

        if (action == QStringLiteral("addNote")) {
            const qint64 noteId = buildOne(params.value(QStringLiteral("note")).toObject());
            if (error->isEmpty() && noteId <= 0) {
                *error = QStringLiteral("note could not be added");
            }
            return error->isEmpty() ? QJsonValue(static_cast<qint64>(noteId))
                                    : QJsonValue(QJsonValue::Null);
        }
        QJsonArray results;
        for (const auto &noteRef : params.value(QStringLiteral("notes")).toArray()) {
            const qint64 noteId = buildOne(noteRef.toObject());
            // per-note failures degrade to null so one bad note does not kill the batch
            results.append(error->isEmpty() && noteId > 0
                               ? QJsonValue(static_cast<qint64>(noteId))
                               : QJsonValue(QJsonValue::Null));
            error->clear();
        }
        return results;
    }

    // ---- tags ----
    if (action == QStringLiteral("getTags")) {
        const QStringList tags = m_backend->allTags(error);
        if (!error->isEmpty()) {
            return QJsonValue(QJsonValue::Null);
        }
        return QJsonArray::fromStringList(tags);
    }
    if (action == QStringLiteral("addTags") || action == QStringLiteral("removeTags")) {
        const QVector<qint64> noteIds = cardIdsFromParams(params, "notes");
        if (noteIds.isEmpty()) {
            return fail(QStringLiteral("notes param must be a non-empty id list"));
        }
        // upstream takes a space-separated string here
        QString tags = params.value(QStringLiteral("tags")).toString();
        if (tags.isEmpty()) {
            tags = stringListFromJson(params.value(QStringLiteral("tags"))).join(QLatin1Char(' '));
        }
        const bool ok = action == QStringLiteral("addTags")
            ? m_backend->addNoteTags(noteIds, tags, error)
            : m_backend->removeNoteTags(noteIds, tags, error);
        if (!error->isEmpty()) {
            return QJsonValue(QJsonValue::Null);
        }
        return ok;
    }

    // ---- card scheduling ----
    if (action == QStringLiteral("suspend") || action == QStringLiteral("unsuspend")
        || action == QStringLiteral("bury")) {
        const QVector<qint64> cardIds = cardIdsFromParams(params, "cards");
        if (cardIds.isEmpty()) {
            return fail(QStringLiteral("cards param must be a non-empty id list"));
        }
        bool ok = false;
        if (action == QStringLiteral("suspend")) {
            ok = m_backend->suspendCards(cardIds, error);
        } else if (action == QStringLiteral("unsuspend")) {
            ok = m_backend->unsuspendCards(cardIds, error);
        } else {
            ok = m_backend->buryCards(cardIds, error);
        }
        if (!error->isEmpty()) {
            return QJsonValue(QJsonValue::Null);
        }
        return ok;
    }

    // ---- media ----
    if (action == QStringLiteral("storeMediaFile")) {
        const QString filename = params.value(QStringLiteral("filename")).toString();
        const QByteArray data = QByteArray::fromBase64(
            params.value(QStringLiteral("data")).toString().toLatin1());
        if (filename.isEmpty() || data.isEmpty()) {
            return fail(QStringLiteral("storeMediaFile needs a filename and base64 data"));
        }
        const QString stored = m_backend->storeMediaFile(filename, data, error);
        if (!error->isEmpty()) {
            return QJsonValue(QJsonValue::Null);
        }
        return stored;
    }

    return fail(QStringLiteral("unsupported action: %1").arg(action));
}
