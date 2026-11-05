#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>

// anki.scheduler.QueuedCards.Queue
enum CardQueue
{
    QueueNew = 0,
    QueueLearning = 1,
    QueueReview = 2,
};

/// One due card from scheduler get_queued_cards. The SchedulingStates
/// sub-message (current/again/hard/good/easy) is kept as raw wire bytes and
/// echoed back verbatim in the CardAnswer — no full decode needed.
struct QueuedCardEntry
{
    qint64 cardId = 0;
    uint32_t templateOrd = 0; // cards.Card.template_idx, for the body.cardN class
    int queue = 0;            // CardQueue
    QByteArray states;        // raw SchedulingStates body
};

struct QueuedCards
{
    QVector<QueuedCardEntry> cards;
    uint32_t newCount = 0;
    uint32_t learningCount = 0;
    uint32_t reviewCount = 0;
};

struct RenderedCard
{
    QString questionHtml;
    QString answerHtml;
    QString css;
    bool isEmpty = false;
};

/// cards.Card snapshot from cards get_card. queue is the proto sint32
/// (zigzag-decoded): -1 = suspended, 0 = new, 1 = intraday learning,
/// 2 = review, 3 = day learning, 4 = preview.
struct CardState
{
    qint32 queue = 0;
    uint32_t flags = 0;
};

/// Subset of anki.notes.Note as returned by new_note; add_note assigns id and
/// usn itself, so they are not re-encoded.
struct NoteTemplate
{
    qint64 id = 0;
    QString guid;
    qint64 notetypeId = 0;
    uint32_t mtimeSecs = 0;
    QStringList tags;
};

namespace ankodec {

QByteArray encodeEmpty();

// anki.notetypes.NotetypeId { int64 ntid = 1; } — request for new_note.
QByteArray encodeNewNote(qint64 notetypeId);

// anki.notes.Note — reply of new_note.
NoteTemplate decodeNoteTemplate(const QByteArray &reply, QString *error);

// anki.scheduler.GetQueuedCardsRequest { uint32 fetch_limit = 1; bool intraday_learning_only = 2; }
QByteArray encodeGetQueuedCards(uint32_t fetchLimit, bool intradayLearningOnly);

// anki.decks.DeckId { int64 did = 1; }
QByteArray encodeSetCurrentDeck(qint64 deckId);

// anki.scheduler.CardAnswer { int64 card_id = 1; SchedulingState current_state = 2;
//   SchedulingState new_state = 3; Rating rating = 4; int64 answered_at_millis = 5;
//   uint32 milliseconds_taken = 6; }
// rating is CardAnswer.Rating: AGAIN=0 HARD=1 GOOD=2 EASY=3, and statesBody is
// the raw SchedulingStates body of the queued card.
QByteArray encodeAnswerCard(qint64 cardId, const QByteArray &statesBody, int rating,
                            qint64 answeredAtMillis, uint32_t millisecondsTaken);

// anki.card_rendering.RenderExistingCardRequest { int64 card_id = 1; bool browser = 2;
//   bool partial_render = 3; }
QByteArray encodeRenderExistingCard(qint64 cardId, bool browser);

// anki.notes.Note { int64 id = 1; string guid = 2; int64 notetype_id = 3;
//   uint32 mtime_secs = 4; repeated string tags = 6; repeated string fields = 7; }
// anki.notes.AddNoteRequest { Note note = 1; int64 deck_id = 2; }
QByteArray encodeAddNote(const NoteTemplate &note, qint64 deckId, const QStringList &fields);

QueuedCards decodeQueuedCards(const QByteArray &reply, QString *error);
RenderedCard decodeRenderCardResponse(const QByteArray &reply, QString *error);

// anki.notes.DeckAndNotetype { int64 deck_id = 1; int64 notetype_id = 2; }
qint64 decodeDefaultNotetypeId(const QByteArray &reply, QString *error);

// anki.cards.CardIds { repeated int64 cids = 1; } — also the base of
// SetFlagRequest (which adds uint32 flag = 2) and BuryOrSuspendCardsRequest's
// card_ids (field 1, mode SUSPEND=0 is the elided default).
QByteArray encodeCardIds(qint64 cardId);
QByteArray encodeSetFlag(qint64 cardId, uint32_t flag);
// anki.cards.Card { sint32 queue = 8; uint32 flags = 17; }
CardState decodeCardState(const QByteArray &reply, QString *error);

// anki.collection.UndoStatus { string undo = 1; string redo = 2; uint32 last_step = 3; }
/// Returns the localized name of the undoable operation, empty when nothing
/// can be undone.
QString decodeUndoName(const QByteArray &reply, QString *error);

/// Copies the raw SchedulingState of one slot out of a SchedulingStates body.
/// Slots: 1=current 2=again 3=hard 4=good 5=easy. Empty when absent.
QByteArray schedulingStateSlot(const QByteArray &statesBody, int slot);

/// Short "10分钟" / "3天" label for the next due interval carried by a raw
/// SchedulingState body. Empty when nothing readable is in there.
QString schedulingIntervalLabel(const QByteArray &stateBody);

} // namespace ankodec
