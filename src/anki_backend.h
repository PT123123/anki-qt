#pragma once

#include <QLibrary>
#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include "deck_codec.h"
#include "deckoptions.h"
#include "sched_codec.h"
#include "stats_codec.h"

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
    QVector<TtsVoice> allTtsVoices(bool validate, QString *error);
    bool writeTtsStream(const QString &path, const QString &voiceId, float speed,
                        const QString &text, QString *error);

    qint64 defaultNotetypeId(QString *error);
    /// Creates the note through new_note (backend-canonical guid) + add_note.
    /// Returns the new note id, or -1 on failure (duplicate/missing deck).
    qint64 addNote(qint64 notetypeId, qint64 deckId, const QStringList &fields, QString *error);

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
    /// Stores bytes under the desired media name; returns the stored basename.
    QString storeMediaFile(const QString &name, const QByteArray &data, QString *error);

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
    QString latestProgress(QString *error);
    bool setWantsAbort(QString *error);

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
