#pragma once

#include <QByteArray>
#include <QMap>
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

/// anki.media.CheckMediaResponse.
struct MediaCheckData
{
    QStringList unused;
    QStringList missing;
    QVector<qint64> missingMediaNotes;
    QString report;
    bool haveTrash = false;
};

/// One anki.card_rendering.EmptyCardsReport.NoteWithEmptyCards entry.
struct EmptyNoteCards
{
    qint64 noteId = 0;
    QVector<qint64> cardIds;
    bool willDeleteNote = false;
};

/// anki.card_rendering.EmptyCardsReport.
struct EmptyCardsData
{
    QString report;
    QVector<EmptyNoteCards> notes;

    QVector<qint64> allCardIds() const
    {
        QVector<qint64> out;
        for (const auto &note : notes) {
            out += note.cardIds;
        }
        return out;
    }
};

/// One search.browser_row_for_id row: the backend-formatted cell texts
/// (column set fixed by set_active_browser_columns) and the row tint.
struct BrowserRowData
{
    QStringList cells;
    int color = 0; // BrowserRow.Color: 1=marked 2=suspended 3-9=flags 10=buried
};

/// anki.tags.TagTreeNode: the root returned by tag_tree, children recursively.
struct TagTreeNode
{
    QString name;
    QVector<TagTreeNode> children;
    uint32_t level = 0;
    bool collapsed = false;
};

/// anki.notetypes.NotetypeNameId from get_notetype_names.
struct NotetypeName
{
    qint64 id = 0;
    QString name;
};

/// anki.notetypes.NotetypeNameIdUseCount from get_notetype_names_and_counts.
struct NotetypeUseCount
{
    qint64 id = 0;
    QString name;
    uint32_t useCount = 0;
};

/// anki.notetypes.Notetype.Field.Config. The unknown `other` bytes are kept
/// verbatim so a read→edit→write round trip cannot silently drop a field the
/// shell does not model.
struct NotetypeFieldData
{
    uint32_t ord = 0;
    QString name;
    bool sticky = false;
    bool rtl = false;
    QString fontName;
    uint32_t fontSize = 0;
    QString description;
    bool plainText = false;
    bool collapsed = false;
    bool excludeFromSearch = false;
    qint64 id = 0;
    bool hasId = false;
    uint32_t tag = 0;
    bool hasTag = false;
    bool preventDeletion = false;
    QByteArray other;
};

/// anki.notetypes.Notetype.Template.Config.
struct NotetypeTemplateData
{
    uint32_t ord = 0;
    QString name;
    QString qFormat;
    QString aFormat;
    QString qFormatBrowser;
    QString aFormatBrowser;
    qint64 targetDeckId = 0;
    QString browserFontName;
    uint32_t browserFontSize = 0;
    qint64 id = 0;
    bool hasId = false;
    QByteArray other;
};

/// Full anki.notetypes.Notetype, enough to edit and write back through
/// update_notetype. `kind` is 0 normal / 1 cloze.
struct NotetypeData
{
    qint64 id = 0;
    QString name;
    int kind = 0;
    uint32_t sortFieldIdx = 0;
    QString css;
    QString latexPre;
    QString latexPost;
    bool latexSvg = false;
    int originalStockKind = 0;
    qint64 originalId = 0;
    bool hasOriginalId = false;
    QByteArray other;
    QVector<NotetypeFieldData> fields;
    QVector<NotetypeTemplateData> templates;
};

/// anki.notetypes.ChangeNotetypeInfo — the suggested field/template mapping the
/// backend hands back for an old→new note type pair, plus the ids/schema the
/// change_notetype request needs echoed back.
struct ChangeNotetypeInfo
{
    QStringList oldFieldNames;
    QStringList oldTemplateNames;
    QStringList newFieldNames;
    QStringList newTemplateNames;
    QString oldNotetypeName;
    qint64 oldNotetypeId = 0;
    qint64 newNotetypeId = 0;
    qint64 currentSchema = 0;
    bool isCloze = false;
    // target field/template -> source index; -1 means "leave blank / no template"
    QVector<int> newFields;
    QVector<int> newTemplates;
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

/// B56 · 自定义学习（scheduler 13/27）。一个请求只带一个 oneof 分支；宽限模式
/// 直接延长当前牌组的今日额度（不新建牌组），其余模式创建/复用「自定义学习
/// 进程」筛选牌组。
struct CustomStudyRequestData
{
    enum class Mode {
        NewLimitDelta,    // new_limit_delta = 2
        ReviewLimitDelta, // review_limit_delta = 3
        ForgotDays,       // forgot_days = 4
        ReviewAheadDays,  // review_ahead_days = 5
        PreviewDays,      // preview_days = 6
        Cram,             // cram = 7
    };
    qint64 deckId = 0;
    Mode mode = Mode::NewLimitDelta;
    /// limits: 增加张数；days 模式：天数；cram：卡片上限。
    int amount = 0;
    /// cram.kind: 0 到期 / 1 新卡 / 2 复习 / 3 全部。
    int cramKind = 0;
    QStringList includeTags;
    QStringList excludeTags;
};

/// anki.scheduler.CustomStudyDefaultsResponse
struct CustomStudyDefaults
{
    struct Tag
    {
        QString name;
        bool include = false;
        bool exclude = false;
    };
    QVector<Tag> tags;
    uint32_t extendNew = 0;
    uint32_t extendReview = 0;
    uint32_t availableNew = 0;
    uint32_t availableReview = 0;
    uint32_t availableNewInChildren = 0;
    uint32_t availableReviewInChildren = 0;
};

/// B57 · anki.scheduler.SimulateFsrsReviewRequest, shared by the review and
/// workload simulations. The dialog fills it from the deck preset; when no
/// preset data is available the test supplies Anki's FSRS-6 defaults.
struct FsrsSimulationRequest
{
    QVector<float> params;        // 1, FSRS-6 weights
    float desiredRetention = 0;   // 2, 0.70–0.97
    uint32_t deckSize = 0;        // 3, extra new cards added during the run
    uint32_t daysToSimulate = 0;  // 4, 1–3650
    uint32_t newLimit = 0;        // 5, new_per_day
    uint32_t reviewLimit = 0;     // 6, reviews_per_day
    uint32_t maxInterval = 0;     // 7, maximum_review_interval
    QString search = QStringLiteral("-is:suspended"); // 8, usually preset:"…"
    bool newCardsIgnoreReviewLimit = false; // 9
    QVector<float> easyDaysPercentages; // 10, 7 weekday weights (1 / 0.5 / 0)
    int reviewOrder = 0;                // 11, deck_config ReviewCardOrder
    bool suspendAfterLapse = false;     // 12 optional: only sent when set
    uint32_t suspendAfterLapseCount = 0;
    float historicalRetention = 0;      // 13
    uint32_t learningStepCount = 0;     // 14
    uint32_t relearningStepCount = 0;   // 15
};

/// anki.scheduler.SimulateFsrsReviewResponse; one entry per simulated day.
struct FsrsReviewSimulation
{
    QVector<float> accumulatedKnowledge; // 1
    QVector<uint32_t> dailyReviewCount;  // 2
    QVector<uint32_t> dailyNewCount;     // 3
    QVector<float> dailyTimeCost;        // 4, seconds
};

/// anki.scheduler.SimulateFsrsWorkloadResponse. The three maps are keyed by
/// the target retention percentage (70…97).
struct FsrsWorkloadSimulation
{
    QMap<uint32_t, float> cost;            // 1, seconds
    float reviewlessEndMemorized = 0;      // 2
    QMap<uint32_t, float> memorized;       // 3
    QMap<uint32_t, uint32_t> reviewCount;  // 4
};

/// B58 · anki.scheduler.ComputeFsrsParamsRequest (13/30). Trains new FSRS-6
/// weights from the preset's review history.
struct FsrsParamsRequest
{
    QString search;                    // 1, preset:"…" -is:suspended
    QVector<float> currentParams;      // 2
    qint64 ignoreRevlogsBeforeMs = 0;  // 3
    uint32_t numOfRelearningSteps = 0; // 4
    bool healthCheck = false;          // 5
};

/// anki.scheduler.ComputeFsrsParamsResponse. `healthCheckPassed` is an
/// optional bool: only an explicit false means the check failed.
struct FsrsParamsResult
{
    QVector<float> params;      // 1
    uint32_t fsrsItems = 0;     // 2
    bool healthCheckPassed = true; // 3
};

namespace ankodec {

QByteArray encodeEmpty();

// anki.notetypes.NotetypeId { int64 ntid = 1; } — request for new_note.
QByteArray encodeNewNote(qint64 notetypeId);

// anki.notes.Note — reply of new_note.
NoteTemplate decodeNoteTemplate(const QByteArray &reply, QString *error);

// anki.scheduler.GetQueuedCardsRequest { uint32 fetch_limit = 1; bool intraday_learning_only = 2; }
QByteArray encodeGetQueuedCards(uint32_t fetchLimit, bool intradayLearningOnly);

QByteArray encodeCustomStudyRequest(const CustomStudyRequestData &request);
CustomStudyDefaults decodeCustomStudyDefaults(const QByteArray &reply, QString *error);

// B57 · FSRS simulator (scheduler 13/33 review, 13/34 workload). Both calls
// take the same request; the reply differs.
QByteArray encodeSimulateFsrsRequest(const FsrsSimulationRequest &request);
FsrsReviewSimulation decodeSimulateFsrsReview(const QByteArray &reply, QString *error);
FsrsWorkloadSimulation decodeSimulateFsrsWorkload(const QByteArray &reply, QString *error);

// B58 · FSRS optimizer (scheduler 13/30).
QByteArray encodeComputeFsrsParamsRequest(const FsrsParamsRequest &request);
FsrsParamsResult decodeComputeFsrsParams(const QByteArray &reply, QString *error);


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
// anki.scheduler.UnburyDeckRequest { int64 deck_id = 1; Mode mode = 2; }
// Mode ALL=0 (elided), SCHED_ONLY=1, USER_ONLY=2.
QByteArray encodeUnburyDeckRequest(qint64 deckId, int mode);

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

// anki.cards.SetDeckRequest { repeated int64 card_ids = 1; int64 deck_id = 2; }
// Batch move of cards to another deck (browser "move cards").
QByteArray encodeSetDeckRequest(const QVector<qint64> &cardIds, qint64 deckId);

// Batch form of SetFlagRequest (repeated int64 card_ids = 1; uint32 flag = 2).
// flag 0 clears the flag and is the elided default.
QByteArray encodeSetFlagList(const QVector<qint64> &cardIds, uint32_t flag);

// anki.scheduler.GradeNowRequest { repeated int64 card_ids = 1;
//   CardAnswer.Rating rating = 2; } with Rating AGAIN=1 HARD=2 GOOD=3 EASY=4.
QByteArray encodeGradeNowRequest(const QVector<qint64> &cardIds, int rating);

// anki.scheduler.SortCardsRequest { repeated int64 card_ids = 1;
//   uint32 starting_from = 2; uint32 step_size = 3; bool randomize = 4;
//   bool shift_existing = 5; } — rewrites new-card positions (reposition).
QByteArray encodeSortCardsRequest(const QVector<qint64> &cardIds, uint32_t startingFrom,
                                  uint32_t stepSize, bool randomize, bool shiftExisting);

// anki.scheduler.RepositionDefaultsResponse { bool random = 1; bool shift = 2; }
struct RepositionDefaults
{
    bool random = false;
    bool shift = false;
};
RepositionDefaults decodeRepositionDefaults(const QByteArray &reply, QString *error);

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

// ---- field editing (notes / media / tags) ----

// anki.media.AddMediaFromPathRequest { string path = 1; } -> generic.String
QByteArray encodeAddMediaFromPath(const QString &path);
// generic.String { string val = 1; } - reply of add_media_from_path.
QString decodeString(const QByteArray &reply, QString *error);

/// B55 · typing answer. `provided` may legitimately be empty (the user typed
/// nothing), so it is written even when empty instead of being elided.
QByteArray encodeCompareAnswer(const QString &expected, const QString &provided, bool combining);
/// ExtractClozeForTypingRequest { string text = 1; uint32 ordinal = 2; }
QByteArray encodeExtractClozeForTyping(const QString &text, uint32_t ordinal);

// anki.notes.NoteFieldsCheckRequest is a Note { notetype_id = 3; repeated string fields = 7; }.
QByteArray encodeNoteFieldsCheck(qint64 notetypeId, const QStringList &fields);
// anki.notes.NoteFieldsCheckResponse { State state = 1; }
// 0 NORMAL, 1 EMPTY, 2 DUPLICATE, 3 MISSING_CLOZE, 4 NOTETYPE_NOT_CLOZE, 5 FIELD_NOT_CLOZE.
int decodeNoteFieldsCheckState(const QByteArray &reply, QString *error);

// anki.tags.CompleteTagRequest { string input = 1; uint32 match_limit = 2; }
QByteArray encodeCompleteTag(const QString &input, uint32_t matchLimit);
// CompleteTagResponse { repeated string tags = 1; } - same shape as generic.StringList,
// so decodeStringList() reads it.

// anki.generic.StringList { repeated string vals = 1; } — reply of tags all_tags.
QStringList decodeStringList(const QByteArray &reply, QString *error);

// anki.tags.RenameTagsRequest { string current_prefix = 1; string new_prefix = 2; }
// and ReparentTagsRequest { repeated string tags = 1; string new_parent = 2; }
QByteArray encodeRenameTagsRequest(const QString &currentPrefix, const QString &newPrefix);
QByteArray encodeReparentTagsRequest(const QStringList &tags, const QString &newParent);

// anki.tags.FindAndReplaceTagRequest { repeated int64 note_ids = 1; string search = 2;
//   string replacement = 3; bool regex = 4; bool match_case = 5; }
// Empty note_ids means every note, matching the backend's service contract.
// The replacement may not contain a tag separator (space); an empty
// replacement deletes the matching tags. Reply is OpChangesWithCount, where
// the count is the number of notes whose tags changed.
QByteArray encodeFindAndReplaceTagRequest(const QVector<qint64> &noteIds, const QString &search,
                                          const QString &replacement, bool regex, bool matchCase);

// anki.tags.TagTreeNode { string name=1; repeated TagTreeNode children=2;
//   uint32 level=3; bool collapsed=4; }
TagTreeNode decodeTagTree(const QByteArray &reply, QString *error);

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
// Same request with ExportLimit.deck_id set instead of whole_collection.
QByteArray encodeExportDeckRequest(const QString &outPath, qint64 deckId, bool withScheduling,
                                   bool withDeckConfigs, bool withMedia, bool legacy);

// anki.import_export.CsvMetadataRequest { string path = 1; optional delimiter=2,
//   notetype_id=3, deck_id=4, is_html=5 }. Zero ids let the backend sniff.
QByteArray encodeCsvMetadataRequest(const QString &path, qint64 notetypeId = 0,
                                    qint64 deckId = 0);

// anki.import_export.ImportCsvRequest { string path = 1; CsvMetadata metadata = 2; }
// metadataRaw is the verbatim CsvMetadata returned by get_csv_metadata (39/5).
QByteArray encodeImportCsvRequest(const QString &path, const QByteArray &metadataRaw);

// import_json_file takes generic.String { string val = 1; } and replies with an
// ImportResponse (decoded by decodeImportLog).
QByteArray encodeImportJsonFile(const QString &path);

// anki.import_export.ExportNoteCsvRequest / ExportCardCsvRequest, both limited
// to the whole_collection oneof arm. Replies are generic.UInt32 note/card counts.
QByteArray encodeExportNoteCsvRequest(const QString &outPath, bool withHtml, bool withTags,
                                      bool withDeck, bool withNotetype, bool withGuid);
QByteArray encodeExportCardCsvRequest(const QString &outPath, bool withHtml);

// ---- collection maintenance (service 3) ----

// anki.collection.CreateBackupRequest { string backup_folder = 1; bool force = 2;
//   bool wait_for_completion = 3; } -> generic.Bool { bool val = 1; }
QByteArray encodeCreateBackupRequest(const QString &backupFolder, bool force, bool waitForCompletion);
bool decodeBool(const QByteArray &reply, QString *error);

// anki.collection.CheckDatabaseResponse { repeated string problems = 1; }
QStringList decodeCheckDatabase(const QByteArray &reply, QString *error);

// ---- media maintenance (service 41) ----

// anki.media.TrashMediaFilesRequest { repeated string fnames = 1; }
QByteArray encodeTrashMediaFilesRequest(const QStringList &fileNames);
MediaCheckData decodeCheckMedia(const QByteArray &reply, QString *error);

// ---- empty cards (service 27 / cards service 5) ----

EmptyCardsData decodeEmptyCards(const QByteArray &reply, QString *error);

// anki.cards.RemoveCardsRequest { repeated int64 card_ids = 1; }
QByteArray encodeRemoveCardsRequest(const QVector<qint64> &cardIds);

// anki.collection.OpChangesWithCount { OpChanges changes = 1; uint32 count = 2; }
qint64 decodeOpChangesWithCount(const QByteArray &reply, QString *error);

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

// anki.notetypes.NotetypeUseCounts { repeated NotetypeNameIdUseCount entries = 1; }
QVector<NotetypeUseCount> decodeNotetypeUseCounts(const QByteArray &reply, QString *error);

// anki.notetypes.NotetypeId { int64 ntid = 1; } — get/remove/restore requests.
QByteArray encodeNotetypeId(qint64 notetypeId);

// Full anki.notetypes.Notetype, for add_notetype/update_notetype. The id is
// omitted when it is 0 (add allocates one); update echoes the decoded id.
QByteArray encodeNotetype(const NotetypeData &notetype);
NotetypeData decodeNotetype(const QByteArray &reply, QString *error);

// anki.notetypes.StockNotetype { Kind kind = 1; } — request for
// get_stock_notetype_legacy (23/5). 0 Basic, 1 Basic+reversed, 2 optional
// reversed, 3 typing, 4 cloze, 5 image occlusion.
QByteArray encodeStockNotetype(int kind);

// generic.Json { bytes json = 1; } — add_notetype_legacy (23/2) takes the JSON
// returned by get_stock_notetype_legacy unchanged. Reply is OpChangesWithId.
QByteArray encodeJson(const QByteArray &json);

// anki.notetypes.RestoreNotetypeToStockRequest { NotetypeId notetype_id = 1;
//   optional StockNotetype.Kind force_kind = 2; } — forceKind < 0 omits it.
QByteArray encodeRestoreNotetypeToStock(qint64 notetypeId, int forceKind);

// anki.notetypes.Notetype { … repeated Field fields = 8; } — Field{ord=1, name=2}.
// Returns the field names in proto order (== ordinal order).
QStringList decodeNotetypeFieldNames(const QByteArray &reply, QString *error);

// anki.notetypes.GetChangeNotetypeInfoRequest { old_notetype_id = 1;
//   new_notetype_id = 2; } -> ChangeNotetypeInfo { repeated string old_field_names=1,
//   old_template_names=2, new_field_names=3, new_template_names=4;
//   ChangeNotetypeRequest input=5; string old_notetype_name=6; }
QByteArray encodeGetChangeNotetypeInfo(qint64 oldNotetypeId, qint64 newNotetypeId);
ChangeNotetypeInfo decodeChangeNotetypeInfo(const QByteArray &reply, QString *error);

// anki.notetypes.ChangeNotetypeRequest { repeated int64 note_ids=1;
//   repeated int32 new_fields=2; repeated int32 new_templates=3;
//   int64 old_notetype_id=4; int64 new_notetype_id=5; int64 current_schema=6;
//   string old_notetype_name=7; bool is_cloze=8; } — the mapping arrays use -1
//   for "blank", so they are written even when the value is 0.
QByteArray encodeChangeNotetype(const QVector<qint64> &noteIds, const ChangeNotetypeInfo &info);

/// Copies the raw SchedulingState of one slot out of a SchedulingStates body.
/// Slots: 1=current 2=again 3=hard 4=good 5=easy. Empty when absent.
QByteArray schedulingStateSlot(const QByteArray &statesBody, int slot);

/// Short "10分钟" / "3天" label for the next due interval carried by a raw
/// SchedulingState body. Empty when nothing readable is in there.
QString schedulingIntervalLabel(const QByteArray &stateBody);

} // namespace ankodec
