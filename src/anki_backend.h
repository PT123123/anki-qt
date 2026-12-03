#pragma once

#include <QLibrary>
#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include "deck_codec.h"
#include "deckoptions.h"
#include "sched_codec.h"
#include "stats_codec.h"

namespace ankio {
struct ImageOcclusionNote;
}

/// Loads anki_cxx.dll and talks to the Rust core over the protobuf service
/// surface. Buffers handed back by the DLL stay in the DLL's own CRT heap (it
/// is built with crt-static) and are released here via anki_free_*.
class AnkiBackend
{
public:
    using InitFn = int (*)(const uint8_t *, uint32_t, uint64_t *, char **);
    using RunFn = int (*)(uint64_t, uint32_t, uint32_t, const uint8_t *, uint32_t, uint8_t **, uint32_t *, char **);
    using CloseFn = int (*)(uint64_t);
    using BuildhashFn = int (*)(char **);
    using FreeBytesFn = void (*)(uint8_t *, uint32_t);
    using FreeStringFn = void (*)(char *);
    /// B31 · the Rust side turns the shell's JSON search tree into the
    /// official SearchNode and runs rslib's build_search_string on it.
    using BuildSearchStringJsonFn = int (*)(uint64_t, const uint8_t *, uint32_t, uint8_t **, uint32_t *, char **);

    bool load(const QString &dllPath, QString *error);
    ~AnkiBackend();

    QString buildhash() const { return m_buildhash; }
    bool started() const { return m_handle != 0; }

    bool start(const QString &collectionPath, const QString &mediaDir, const QString &mediaDb, QString *error);
    void shutdown();

    QVector<DeckEntry> deckNames(QString *error);
    qint64 addDeck(const QString &name, QString *error);
    bool removeDeck(qint64 id, QString *error);

    /// B49 deck management. rename/reparent/unbury are undoable through the
    /// collection history. deckIsFiltered gates the rebuild/empty actions: a
    /// normal deck has no filtered kind, so rslib would reject those calls.
    bool renameDeck(qint64 deckId, const QString &newName, QString *error);
    /// B60 · explicit collection switches for a deck options save. The
    /// two-argument overload below re-reads and preserves them instead.
    bool updateDeckConfigs(qint64 deckId, const QByteArray &deckConfigRaw,
                           const DeckConfigSwitches &switches, QString *error);
    /// B61 · 预设管理。复制会新建预设并应用到该牌组；重命名保留 id；删除会把
    /// 引用它的牌组恢复为默认预设。
    bool duplicateDeckConfig(qint64 deckId, const QString &name, QString *error);
    bool renameDeckConfig(qint64 deckId, const QString &name, QString *error);
    bool removeDeckConfig(qint64 deckId, QString *error);
    /// B59 · 新建筛选牌组（decks 19 → 20）。模板配置原样保留，只替换名称、
    /// 搜索条件与 reschedule；返回新牌组 id，失败为 -1。
    qint64 createFilteredDeck(const FilteredDeckUpdate &update, QString *error);
    qint64 reparentDecks(const QVector<qint64> &deckIds, qint64 newParent, QString *error);
    bool deckIsFiltered(qint64 deckId, QString *error);
    bool unburyDeck(qint64 deckId, QString *error);
    qint64 rebuildFilteredDeck(qint64 deckId, QString *error);
    bool emptyFilteredDeck(qint64 deckId, QString *error);
    /// B56 · 自定义学习。额度模式延长当前牌组今日上限；其余模式创建/复用
    /// 「自定义学习进程」筛选牌组。Defaults 给出可增加量与常用标签。
    bool customStudy(const CustomStudyRequestData &request, QString *error);
    CustomStudyDefaults customStudyDefaults(qint64 deckId, QString *error);
    /// B57 · FSRS simulator (scheduler 33/34). Both calls run synchronously and
    /// can take a second or two for a long horizon, so keep them off the GUI
    /// thread when the horizon is large.
    FsrsReviewSimulation simulateFsrsReview(const FsrsSimulationRequest &request, QString *error);
    FsrsWorkloadSimulation simulateFsrsWorkload(const FsrsSimulationRequest &request,
                                                QString *error);
    /// B58 · 用当前预设的复习历史训练 FSRS-6 参数（scheduler 13/30）。结果由调用方
    /// 写回预设；没有足够复习记录时 params 为空。
    FsrsParamsResult computeFsrsParams(const FsrsParamsRequest &request, QString *error);
    /// Exports one deck (with its children) as .apkg; returns the note count.
    qint64 exportDeckApkg(const QString &outPath, qint64 deckId, QString *error);

    /// Reviewing. setCurrentDeck must run before getQueuedCards so the queue
    /// comes from the intended deck.
    bool setCurrentDeck(qint64 deckId, QString *error);
    QueuedCards getQueuedCards(uint32_t fetchLimit, bool intradayLearningOnly, QString *error);
    bool answerCard(qint64 cardId, const QByteArray &statesBody, int rating,
                    qint64 answeredAtMillis, uint32_t millisecondsTaken, QString *error);
    RenderedCard renderExistingCard(qint64 cardId, bool browser, QString *error);

    /// Card audio. extractAvTags splits a rendered face into marker text plus
    /// the ordered sound/TTS tags; the shell plays them natively because
    /// WebView2 blocks autoplay on an unactivated document. writeTtsStream
    /// synthesizes through the OS speech engine and blocks until the file is
    /// written, so call it off the GUI thread.
    ExtractedAvTags extractAvTags(const QString &text, bool questionSide, QString *error);
    /// B55 · typing answer. compareAnswer returns Anki's diff HTML
    /// (`<code id=typeans>…`); extractClozeForTyping narrows a cloze field to
    /// the ordinal being reviewed (1-based).
    QString compareAnswer(const QString &expected, const QString &provided, bool combining,
                          QString *error);
    QString extractClozeForTyping(const QString &text, uint32_t ordinal, QString *error);

    /// B63 · creates an Image Occlusion note through Anki's native service,
    /// which imports the image into the media folder. notetypeId 0 asks Anki
    /// to create/use its stock Image Occlusion notetype.
    bool addImageOcclusionNote(const QString &imagePath, const QString &occlusions,
                               const QString &header, const QString &backExtra,
                               const QStringList &tags, qint64 notetypeId, QString *error);
    /// B64 · reads an existing I/O note back (37/1) for the editor. A note of
    /// another notetype is not a hard failure: `note.error` carries Anki's
    /// message so the UI can show it.
    ankio::ImageOcclusionNote imageOcclusionNote(qint64 noteId, QString *error);
    /// B64 · rewrites occlusions/header/back_extra/tags of an I/O note (37/5).
    bool updateImageOcclusionNote(qint64 noteId, const QString &occlusions,
                                  const QString &header, const QString &backExtra,
                                  const QStringList &tags, QString *error);
    QVector<TtsVoice> allTtsVoices(bool validate, QString *error);
    bool writeTtsStream(const QString &path, const QString &voiceId, float speed,
                        const QString &text, QString *error);

    qint64 defaultNotetypeId(QString *error);
    /// Creates the note through new_note (backend-canonical guid) + add_note.
    /// Returns the new note id, or -1 on failure (duplicate/missing deck).
    qint64 addNote(qint64 notetypeId, qint64 deckId, const QStringList &fields, QString *error);
    /// Same as addNote, carrying the initial space-separated tag list.
    qint64 addNoteWithTags(qint64 notetypeId, qint64 deckId, const QStringList &fields,
                           const QStringList &tags, QString *error);

    /// Reviewer operations (A4 batch 2). undoStatus returns the localized name
    /// of the undoable operation, empty when there is none. cardState exposes
    /// the raw cards.Card queue/flags; queue -1 means suspended.
    QString undoStatus(QString *error);
    bool undo(QString *error);
    QString studiedToday(QString *error);
    bool setFlag(qint64 cardId, uint32_t flag, QString *error);
    /// B24 · FSRS Helper. `days` is an absolute spec accepted by rslib
    /// ("N" / "N-M" / "N!"), NOT a relative "+3d". Undoable as one batch.
    bool setDueDate(const QVector<qint64> &cardIds, const QString &days, QString *error);
    /// B37 · 把卡片重置为新卡（scheduler 17/18），保留撤销记录。
    bool scheduleCardsAsNew(const QVector<qint64> &cardIds, QString *error);
    /// B51 · 批量设置旗帜（单次 cards.set_flag），flag 0 表示清除。
    bool setFlags(const QVector<qint64> &cardIds, uint32_t flag, QString *error);
    /// B51 · 批量把卡片移到另一个牌组（cards.set_deck），返回受影响卡片数。
    qint64 setCardDeck(const QVector<qint64> &cardIds, qint64 deckId, QString *error);
    /// B51 · 在浏览器里按给定评分立即作答（scheduler.grade_now）。
    bool gradeNow(const QVector<qint64> &cardIds, int rating, QString *error);
    /// B51 · 重新定位新卡（scheduler.sort_cards），返回受影响卡片数。
    qint64 sortCards(const QVector<qint64> &cardIds, uint32_t startingFrom, uint32_t stepSize,
                     bool randomize, bool shiftExisting, QString *error);
    /// B51 · 集合里的重定位默认值（scheduler.reposition_defaults）。
    ankodec::RepositionDefaults repositionDefaults(QString *error);
    bool setLoadBalancerEnabled(bool enabled, QString *error);
    bool suspendCard(qint64 cardId, QString *error);
    bool unsuspendCard(qint64 cardId, QString *error);
    bool buryCard(qint64 cardId, QString *error);
    CardState cardState(qint64 cardId, QString *error);

    /// AnkiConnect bridge (B15). Batch forms of the suspend/bury operations
    /// plus the read-side payloads the JSON actions map onto.
    bool suspendCards(const QVector<qint64> &cardIds, QString *error);
    bool unsuspendCards(const QVector<qint64> &cardIds, QString *error);
    bool buryCards(const QVector<qint64> &cardIds, QString *error);
    CardFullData cardFull(qint64 cardId, QString *error);
    NoteData note(qint64 noteId, QString *error);
    /// B20: full-note round trip through update_notes; undoable (skip_undo_entry=false).
    bool updateNotes(const QVector<NoteData> &notes, QString *error);
    /// B39 · 删除笔记（连带其卡片），保留撤销记录。
    bool removeNotes(const QVector<qint64> &noteIds, QString *error);
    QVector<qint64> searchNotes(const QString &query, QString *error);
    /// B31 · builds an Anki search string from the shell's JSON search tree
    /// (docs/anki-qt/SEARCH-BUILDER.md). The tree is turned into the official
    /// SearchNode on the Rust side and handed to rslib's build_search_string,
    /// so the wildcard escaping and the normalisation rules stay in one place
    /// instead of being re-implemented on this side.
    QString buildSearchString(const QJsonObject &node, QString *error);
    QStringList allTags(QString *error);
    bool addNoteTags(const QVector<qint64> &noteIds, const QString &tags, QString *error);
    bool removeNoteTags(const QVector<qint64> &noteIds, const QString &tags, QString *error);
    /// B50 native tag find/replace (45/9). Returns the number of notes whose
    /// tags changed, or -1 on failure. An empty noteIds list means every note.
    qint64 findAndReplaceTags(const QVector<qint64> &noteIds, const QString &search,
                              const QString &replacement, bool regex, bool matchCase,
                              QString *error);

    /// Tag maintenance: the rename/reparent calls return the affected note count,
    /// clearUnusedTags the removed tag count (-1 on error). tagTree is the full
    /// hierarchy root as the backend sees it.
    TagTreeNode tagTree(QString *error);
    qint64 clearUnusedTags(QString *error);
    qint64 renameTagPrefix(const QString &currentPrefix, const QString &newPrefix, QString *error);
    qint64 reparentTags(const QStringList &tags, const QString &newParent, QString *error);
    /// Stores bytes under the desired media name; returns the stored basename.
    QString storeMediaFile(const QString &name, const QByteArray &data, QString *error);
    /// B44: imports a local file through Anki's native media service and returns
    /// the stored basename (empty on failure).
    QString addMediaFromPath(const QString &path, QString *error);
    /// B44: native NoteFieldsCheck. Returns -1 on transport failure, otherwise
    /// 0 NORMAL / 1 EMPTY / 2 DUPLICATE / 3 MISSING_CLOZE / 4 NOTETYPE_NOT_CLOZE
    /// / 5 FIELD_NOT_CLOZE.
    int noteFieldsCheck(qint64 notetypeId, const QStringList &fields, QString *error);
    /// B44: CompleteTag suggestions for a partial tag ('' when none).
    QStringList completeTag(const QString &input, uint32_t matchLimit, QString *error);

    /// Import/export (B10). importApkg runs a potentially long import on the
    /// calling thread; poll latestProgress from another thread for the
    /// backend-localized progress text, setWantsAbort to request a stop.
    /// importApkgPresets returns the raw ImportAnkiPackageOptions (39/3).
    QByteArray importApkgPresets(QString *error);
    ImportLogCounts importApkg(const QString &packagePath, const QByteArray &optionsRaw,
                               QString *error);
    /// Full-collection .apkg backup. Returns the number of exported notes.
    qint64 exportApkg(const QString &outPath, QString *error);
    /// withMedia=false carries the collection alone (B22 routine rounds);
    /// media flows only when the media folder actually changed.
    qint64 exportApkgOpt(const QString &outPath, bool withMedia, QString *error);

    /// CSV import/export (39/5-39/8). csvMetadata sniffs the file and returns
    /// the raw CsvMetadata, which importCsv feeds back unchanged. Both exports
    /// cover the whole collection and return the number of exported rows.
    QByteArray csvMetadata(const QString &path, QString *error);
    QByteArray csvMetadataFor(const QString &path, qint64 notetypeId, qint64 deckId,
                              QString *error);
    ImportLogCounts importCsv(const QString &path, const QByteArray &metadataRaw,
                              QString *error);
    /// B53 · Imports Anki's JSON "notes" file (39/9), returning the same log.
    ImportLogCounts importJsonFile(const QString &path, QString *error);
    qint64 exportNoteCsv(const QString &outPath, bool withHtml, bool withTags,
                         bool withDeck, bool withNotetype, bool withGuid, QString *error);
    qint64 exportCardCsv(const QString &outPath, bool withHtml, QString *error);

    QString latestProgress(QString *error);
    bool setWantsAbort(QString *error);

    /// Collection maintenance. checkDatabase returns true with `problems` filled
    /// (empty vector means healthy); the other calls return false on error.
    bool checkDatabase(QStringList *problems, QString *error);
    bool createBackup(const QString &backupFolder, bool force, QString *error);
    bool awaitBackupCompletion(QString *error);

    /// Media maintenance: check, then move unused files into the media trash.
    MediaCheckData checkMedia(QString *error);
    bool trashMediaFiles(const QStringList &fileNames, QString *error);
    bool emptyMediaTrash(QString *error);
    bool restoreMediaTrash(QString *error);

    /// Empty cards: scan the collection, then remove the selected card ids.
    EmptyCardsData emptyCards(QString *error);
    qint64 removeCards(const QVector<qint64> &cardIds, QString *error);

    /// Card browser (B6). The active column set must be installed once per
    /// collection before browserRowForId, or the backend rejects the row
    /// request ("Active browser columns not set.").
    bool setActiveBrowserColumns(const QStringList &columns, QString *error);
    QVector<qint64> searchCards(const QString &query, QString *error);
    BrowserRowData browserRowForId(qint64 cardId, QString *error);

    /// Deck options (B9).
    DeckConfigsForUpdateData getDeckConfigsForUpdate(qint64 deckId, QString *error);
    bool updateDeckConfigs(qint64 deckId, const QByteArray &deckConfigRaw, QString *error);

    /// Adding cards (B5): notetype list + per-notetype field names.
    QVector<NotetypeName> notetypeNames(QString *error);
    QStringList notetypeFieldNames(qint64 notetypeId, QString *error);
    /// B54 · note type management. notetypeUseCounts lists every type with the
    /// number of notes using it (for the delete confirmation). The full
    /// notetype round-trips through get/update, preserving fields, templates,
    /// config and the unknown `other` bytes.
    QVector<NotetypeUseCount> notetypeUseCounts(QString *error);
    NotetypeData notetype(qint64 notetypeId, QString *error);
    /// addNotetype returns the new id, or -1 on failure. updateNotetype is
    /// undoable and keeps the type's cards/notes aligned.
    qint64 addNotetype(const NotetypeData &notetype, QString *error);
    bool updateNotetype(const NotetypeData &notetype, QString *error);
    bool removeNotetype(qint64 notetypeId, QString *error);
    /// Creates one of Anki's stock note types (Basic / reversed / cloze …)
    /// through get_stock_notetype_legacy + add_notetype_legacy; returns its id.
    qint64 addStockNotetype(int kind, QString *error);
    /// Restores a stock type to its original fields/templates/CSS. forceKind < 0
    /// lets the backend use the recorded original kind.
    bool restoreNotetypeToStock(qint64 notetypeId, int forceKind, QString *error);
    /// B52 · Suggested field/template mapping for an old→new note type change.
    ChangeNotetypeInfo changeNotetypeInfo(qint64 oldNotetypeId, qint64 newNotetypeId,
                                          QString *error);
    /// B52 · Applies the mapping to the given notes (one undo entry).
    bool changeNotetype(const QVector<qint64> &noteIds, const ChangeNotetypeInfo &info,
                        QString *error);

    /// Statistics (B12, Review-Heatmap / True-Retention ports). days=0 gathers
    /// the whole revlog; GraphsData.reviews keys are relative to the current
    /// scheduling day (0 = today, negative = past).
    GraphsData statsGraphs(const QString &search, uint32_t days, QString *error);
    CardStatsData cardStats(qint64 cardId, QString *error);

    /// Raw service call. False leaves a message in *error when the backend
    /// supplied one; an empty *output with true means "no reply body".
    bool run(uint32_t service, uint32_t method, const QByteArray &input, QByteArray *output, QString *error);

private:
    QLibrary m_library;
    InitFn m_init = nullptr;
    RunFn m_run = nullptr;
    CloseFn m_close = nullptr;
    BuildhashFn m_buildhashFn = nullptr;
    BuildSearchStringJsonFn m_buildSearchStringJson = nullptr;
    FreeBytesFn m_freeBytes = nullptr;
    FreeStringFn m_freeString = nullptr;
    QString m_buildhash;
    uint64_t m_handle = 0;
};
