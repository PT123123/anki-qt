#include "reviewactions.h"

#include "anki_backend.h"
#include "api.h"
#include "sched_codec.h"

namespace reviewactions {

namespace {

// bury_or_suspend_cards_request::Mode
constexpr int kModeSuspend = 0;
constexpr int kModeBurySched = 1;

QString *errorSlot(QString *error, QString *fallback)
{
    return error ? error : fallback;
}

void setError(QString *error, const QString &message)
{
    if (error) {
        *error = message;
    }
}

} // namespace

QString markedTag()
{
    return QStringLiteral("marked");
}

bool noteIsMarked(const QStringList &tags)
{
    for (const QString &tag : tags) {
        if (tag.compare(markedTag(), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

QVector<qint64> noteCardIds(AnkiBackend *backend, qint64 noteId, QString *error)
{
    QString localError;
    QString *err = errorSlot(error, &localError);
    if (!backend || noteId <= 0) {
        setError(err, QStringLiteral("无效的笔记 id"));
        return {};
    }
    return backend->searchCards(QStringLiteral("nid:%1").arg(noteId), err);
}

bool toggleNoteMarked(AnkiBackend *backend, qint64 noteId, bool *nowMarked, QString *error)
{
    QString localError;
    QString *err = errorSlot(error, &localError);
    if (!backend || noteId <= 0) {
        setError(err, QStringLiteral("无效的笔记 id"));
        return false;
    }

    const NoteData note = backend->note(noteId, err);
    if (!err->isEmpty() || note.id <= 0) {
        if (err->isEmpty()) {
            setError(err, QStringLiteral("读不到这条笔记"));
        }
        return false;
    }

    const bool marked = noteIsMarked(note.tags);
    const bool ok = marked
        ? backend->removeNoteTags(QVector<qint64>{noteId}, markedTag(), err)
        : backend->addNoteTags(QVector<qint64>{noteId}, markedTag(), err);
    if (ok && nowMarked) {
        *nowMarked = !marked;
    }
    return ok;
}

bool buryNote(AnkiBackend *backend, qint64 noteId, QString *error)
{
    QString localError;
    QString *err = errorSlot(error, &localError);
    if (!backend || noteId <= 0) {
        setError(err, QStringLiteral("无效的笔记 id"));
        return false;
    }
    const QByteArray request = ankodec::encodeBuryOrSuspendNote(noteId, kModeBurySched);
    QByteArray ignored;
    return backend->run(ankiapi::kServiceScheduler, ankiapi::kSchedulerBuryOrSuspend,
                        request, &ignored, err);
}

bool suspendNote(AnkiBackend *backend, qint64 noteId, QString *error)
{
    QString localError;
    QString *err = errorSlot(error, &localError);
    if (!backend || noteId <= 0) {
        setError(err, QStringLiteral("无效的笔记 id"));
        return false;
    }
    const QByteArray request = ankodec::encodeBuryOrSuspendNote(noteId, kModeSuspend);
    QByteArray ignored;
    return backend->run(ankiapi::kServiceScheduler, ankiapi::kSchedulerBuryOrSuspend,
                        request, &ignored, err);
}

bool noteIsSuspended(AnkiBackend *backend, qint64 noteId, bool *suspended, QString *error)
{
    QString localError;
    QString *err = errorSlot(error, &localError);
    if (suspended) {
        *suspended = false;
    }
    if (!backend || noteId <= 0) {
        setError(err, QStringLiteral("无效的笔记 id"));
        return false;
    }

    const QVector<qint64> cardIds = noteCardIds(backend, noteId, err);
    if (!err->isEmpty()) {
        return false;
    }
    if (cardIds.isEmpty()) {
        setError(err, QStringLiteral("这条笔记没有卡片"));
        return false;
    }

    bool allSuspended = true;
    for (const qint64 cardId : cardIds) {
        const CardState state = backend->cardState(cardId, err);
        if (!err->isEmpty()) {
            return false;
        }
        if (state.queue != -1) {
            allSuspended = false;
            break;
        }
    }
    if (suspended) {
        *suspended = allSuspended;
    }
    return true;
}

bool unsuspendNote(AnkiBackend *backend, qint64 noteId, QString *error)
{
    QString localError;
    QString *err = errorSlot(error, &localError);
    if (!backend || noteId <= 0) {
        setError(err, QStringLiteral("无效的笔记 id"));
        return false;
    }
    const QVector<qint64> cardIds = noteCardIds(backend, noteId, err);
    if (!err->isEmpty()) {
        return false;
    }
    if (cardIds.isEmpty()) {
        setError(err, QStringLiteral("这条笔记没有卡片"));
        return false;
    }
    return backend->unsuspendCards(cardIds, err);
}

} // namespace reviewactions
