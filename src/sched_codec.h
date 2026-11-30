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

/// One anki.card_rendering.AVTag. Sound carries a media basename; Tts carries
/// the text plus the voice request the template asked for.
struct AvTag
{
    enum Kind { Sound, Tts };
    Kind kind = Sound;
    QString filename;
    QString text;
    QString lang;
    QStringList voices;
    float speed = 1.0f;
};

/// anki.card_rendering.ExtractAvTagsResponse: the face HTML with every
/// [sound:…] / [anki:tts …] replaced by an [anki:play:{q|a}:N] marker, and the
/// tags in marker order. The shell plays them natively — WebView2 refuses
/// autoplay on a document the user has not activated.
struct ExtractedAvTags
{
    QString text;
    QVector<AvTag> tags;
};

/// anki.card_rendering.AllTtsVoicesResponse.TtsVoice. `available` is an optional
/// proto bool: only an explicit false means the voice cannot synthesize.
struct TtsVoice
{
    QString id;
    QString name;
    QString language;
    bool available = true;
};

/// cards.Card snapshot from cards get_card. queue is the proto sint32
/// (zigzag-decoded): -1 = suspended, 0 = new, 1 = intraday learning,
/// 2 = review, 3 = day learning, 4 = preview.
struct CardState
{
    qint32 queue = 0;
    uint32_t flags = 0;
};

/// cards.Card from cards get_card, full field set (AnkiConnect bridge).
/// queue/due are zigzag-decoded sint32; interval is days, ease permill.
struct CardFullData
{
    qint64 cardId = 0;
    qint64 noteId = 0;
    qint64 deckId = 0;
    uint32_t templateOrd = 0;
    int32_t queue = 0;
    int32_t due = 0;
    uint32_t ctype = 0;
    uint32_t intervalDays = 0;
    uint32_t easePermill = 0;
    uint32_t reps = 0;
    uint32_t lapses = 0;
    uint32_t flags = 0;
};

/// anki.notes.Note from notes get_note.
struct NoteData
{
    qint64 id = 0;
    QString guid;
    qint64 notetypeId = 0;
    uint32_t mtimeSecs = 0;
    QStringList tags;
    QStringList fields;
};

/// Note groups of ImportResponse.Log, tallied for the import summary.
struct ImportLogCounts
{
    int newNotes = 0;
    int updated = 0;
    int duplicate = 0;
    int conflicting = 0;
    int firstFieldMatch = 0;
    int missingNotetype = 0;
    int missingDeck = 0;
    int emptyFirstField = 0;

    int total() const
    {
        return newNotes + updated + duplicate + conflicting + firstFieldMatch
            + missingNotetype + missingDeck + emptyFirstField;
    }
};

/// One search.browser_row_for_id row: the backend-formatted cell texts
/// (column set fixed by set_active_browser_columns) and the row tint.
struct BrowserRowData
{
    QStringList cells;
    int color = 0; // BrowserRow.Color: 1=marked 2=suspended 3-9=flags 10=buried
};

/// anki.notetypes.NotetypeNameId from get_notetype_names.
struct NotetypeName
{
    qint64 id = 0;
    QString name;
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

// anki.notes.UpdateNotesRequest { repeated Note notes = 1; bool skip_undo_entry = 2; }
// Full NoteData round-trips (guid/mtime/tags included); usn stays unset like
// encodeAddNote — the backend assigns it.
QByteArray encodeUpdateNotes(const QVector<NoteData> &notes);

QueuedCards decodeQueuedCards(const QByteArray &reply, QString *error);
RenderedCard decodeRenderCardResponse(const QByteArray &reply, QString *error);

// ---- card audio / TTS (service 27) ----

// anki.card_rendering.ExtractAvTagsRequest { string text = 1; bool question_side = 2; }
QByteArray encodeExtractAvTags(const QString &text, bool questionSide);
ExtractedAvTags decodeExtractAvTags(const QByteArray &reply, QString *error);

// anki.card_rendering.AllTtsVoicesRequest { bool validate = 1; }
QByteArray encodeAllTtsVoices(bool validate);
QVector<TtsVoice> decodeAllTtsVoices(const QByteArray &reply, QString *error);

// anki.card_rendering.WriteTtsStreamRequest { string path = 1; string voice_id = 2;
//   float speed = 3; string text = 4; } — speed is fixed32 (wire type 5).
QByteArray encodeWriteTtsStream(const QString &path, const QString &voiceId, float speed,
                                const QString &text);

// anki.notes.DeckAndNotetype { int64 deck_id = 1; int64 notetype_id = 2; }
qint64 decodeDefaultNotetypeId(const QByteArray &reply, QString *error);

// anki.cards.CardIds { repeated int64 cids = 1; } — also the base of
// SetFlagRequest (which adds uint32 flag = 2) and BuryOrSuspendCardsRequest's
// card_ids (field 1, mode SUSPEND=0 is the elided default).
QByteArray encodeCardIds(qint64 cardId);
QByteArray encodeSetFlag(qint64 cardId, uint32_t flag);
// anki.scheduler.BuryOrSuspendCardsRequest { repeated int64 card_ids = 1;
//   bool include_siblings = 2; Mode mode = 3; } with mode BURY=1. Suspend keeps
//   using encodeCardIds (mode 0 is the elided default); undo with
//   restore_buried_and_suspended_cards (13/12).
QByteArray encodeBuryCard(qint64 cardId);
// Batch versions of the same two requests (AnkiConnect suspend/bury take lists).
QByteArray encodeCardIdList(const QVector<qint64> &cardIds);
QByteArray encodeBuryCardList(const QVector<qint64> &cardIds);

// B32 · BuryOrSuspendCardsRequest, note scope: repeated int64 note_ids = 2; Mode mode = 3.
// The note arm lets one request act on the whole note (rslib expands note_ids into
// its full card set). mode 0 = SUSPEND (elided), 1 = BURY_SCHED, 2 = BURY_USER.
QByteArray encodeBuryOrSuspendNote(qint64 noteId, int mode);

// anki.scheduler.SetDueDateRequest { repeated int64 card_ids = 1; string days = 2;
//   config.OptionalStringConfigKey config_key = 3; } — `days` is an ABSOLUTE day
//   spec ("N", "N-M", "N!") per rslib parse_due_date_str; relative "+3d" is
//   rejected. config_key is elided (SET_DUE_BROWSER = 0), which is what the
//   browser's set-due action uses.
QByteArray encodeSetDueDate(const QVector<qint64> &cardIds, const QString &days);

// B37 · 重置为新卡（scheduler 17/18）。官方客户端先问 Defaults（context BROWSER），
// 再把 restore_position/reset_counts 原样带进 ScheduleCardsAsNewRequest；log 恒 true
// 以便撤销。context 0 是 proto3 默认值，序列化时省略。
struct ScheduleAsNewDefaults
{
    bool restorePosition = false;
    bool resetCounts = false;
};
ScheduleAsNewDefaults decodeScheduleAsNewDefaults(const QByteArray &reply, QString *error);
QByteArray encodeScheduleCardsAsNew(const QVector<qint64> &cardIds,
                                    const ScheduleAsNewDefaults &defaults);

// anki.generic.Bool { bool val = 1; } — request for collection set_load_balancer_enabled.
QByteArray encodeBool(bool value);

// anki.tags.NoteIdsAndTagsRequest { repeated int64 note_ids = 1; string tags = 2; }
// tags is the upstream space-separated string ("a b c").
QByteArray encodeNoteIdsAndTags(const QVector<qint64> &noteIds, const QString &tags);

// anki.media.AddMediaFileRequest { string desired_name = 1; bytes data = 2; }
QByteArray encodeAddMediaFile(const QString &name, const QByteArray &data);

// anki.generic.StringList { repeated string vals = 1; } — reply of tags all_tags.
QStringList decodeStringList(const QByteArray &reply, QString *error);

// anki.notes.NoteId { int64 nid = 1; } — request for notes get_note.
QByteArray encodeNoteId(qint64 noteId);
// anki.notes.RemoveNotesRequest { repeated int64 note_ids = 1; }（B39）。
QByteArray encodeRemoveNotes(const QVector<qint64> &noteIds);
// anki.cards.Card { sint32 queue = 8; uint32 flags = 17; }
CardState decodeCardState(const QByteArray &reply, QString *error);
// Full cards.Card decode for the AnkiConnect bridge (same reply as above).
CardFullData decodeCardFull(const QByteArray &reply, QString *error);
// anki.notes.Note { int64 id = 1; string guid = 2; … tags = 6; fields = 7; }
NoteData decodeNoteData(const QByteArray &reply, QString *error);

// anki.collection.UndoStatus { string undo = 1; string redo = 2; uint32 last_step = 3; }
/// Returns the localized name of the undoable operation, empty when nothing
/// can be undone.
QString decodeUndoName(const QByteArray &reply, QString *error);

// ---- import/export (service 39) ----

// anki.import_export.ImportAnkiPackageRequest { string package_path = 1;
//   ImportAnkiPackageOptions options = 2; }
// optionsRaw is the verbatim ImportAnkiPackageOptions from the presets call
// (39/3), passed through without a decode/re-encode round trip.
QByteArray encodeImportApkgRequest(const QString &packagePath, const QByteArray &optionsRaw);

// anki.import_export.ImportResponse { OpChanges changes = 1; Log log = 2; }
// Log: repeated Note groups new=1 updated=2 duplicate=3 conflicting=4
// first_field_match=5 missing_notetype=6 missing_deck=7 empty_first_field=8.
ImportLogCounts decodeImportLog(const QByteArray &reply, QString *error);

// anki.import_export.ExportAnkiPackageRequest { string out_path = 1;
//   ExportAnkiPackageOptions options = 2; ExportLimit limit = 3; }
// limit is the whole_collection oneof arm; options booleans per proto fields.
QByteArray encodeExportApkgRequest(const QString &outPath, bool withScheduling,
                                   bool withDeckConfigs, bool withMedia, bool legacy);

// anki.generic.UInt32 { uint32 val = 1; }
qint64 decodeUInt32(const QByteArray &reply, QString *error);

// anki.collection.Progress oneof value: none=1, …, string importing=7,
// string exporting=8. Returns the localized text, empty when idle/other.
QString decodeProgressText(const QByteArray &reply, QString *error);

// ---- search (service 29) ----

// anki.search.SearchRequest { string search = 1; SortOrder order = 2; }
// order stays unset: the backend's default ordering.
QByteArray encodeSearchRequest(const QString &query);

// anki.search.SearchResponse { repeated int64 ids = 1; }
QVector<qint64> decodeSearchIds(const QByteArray &reply, QString *error);

// anki.generic.StringList { repeated string vals = 1; } — request for
// set_active_browser_columns, e.g. {"noteFld","template","cardDue","deck"}.
QByteArray encodeStringList(const QStringList &vals);

// anki.search.BrowserRow { repeated Cell cells = 1; Color color = 2; … }
// Cell { string text = 1; … }
BrowserRowData decodeBrowserRow(const QByteArray &reply, QString *error);

// ---- notetypes (service 23) ----

// anki.notetypes.NotetypeNames { repeated NotetypeNameId entries = 1; }
QVector<NotetypeName> decodeNotetypeNames(const QByteArray &reply, QString *error);

// anki.notetypes.Notetype { … repeated Field fields = 8; } — Field{ord=1, name=2}.
// Returns the field names in proto order (== ordinal order).
QStringList decodeNotetypeFieldNames(const QByteArray &reply, QString *error);

/// Copies the raw SchedulingState of one slot out of a SchedulingStates body.
/// Slots: 1=current 2=again 3=hard 4=good 5=easy. Empty when absent.
QByteArray schedulingStateSlot(const QByteArray &statesBody, int slot);

/// Short "10分钟" / "3天" label for the next due interval carried by a raw
/// SchedulingState body. Empty when nothing readable is in there.
QString schedulingIntervalLabel(const QByteArray &stateBody);

} // namespace ankodec
