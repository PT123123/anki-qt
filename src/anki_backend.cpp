#include "anki_backend.h"
#include "api.h"
#include "imageocclusion.h"
#include "proto_wire.h"

#include <QJsonDocument>

bool AnkiBackend::load(const QString &dllPath, QString *error)
{
    m_library.setFileName(dllPath);
    if (!m_library.load()) {
        if (error) {
            *error = QStringLiteral("%1 加载失败：%2").arg(dllPath, m_library.errorString());
        }
        return false;
    }

    m_init = reinterpret_cast<InitFn>(m_library.resolve("anki_backend_init"));
    m_run = reinterpret_cast<RunFn>(m_library.resolve("anki_backend_run"));
    m_close = reinterpret_cast<CloseFn>(m_library.resolve("anki_backend_close"));
    m_buildhashFn = reinterpret_cast<BuildhashFn>(m_library.resolve("anki_buildhash"));
    m_buildSearchStringJson = reinterpret_cast<BuildSearchStringJsonFn>(
        m_library.resolve("anki_build_search_string_json"));
    m_freeBytes = reinterpret_cast<FreeBytesFn>(m_library.resolve("anki_free_bytes"));
    m_freeString = reinterpret_cast<FreeStringFn>(m_library.resolve("anki_free_string"));

    if (!m_init || !m_run || !m_close || !m_buildhashFn || !m_freeBytes || !m_freeString) {
        if (error) {
            *error = QStringLiteral("%1 缺少 anki_* 导出符号").arg(dllPath);
        }
        return false;
    }
    if (!m_buildSearchStringJson) {
        if (error) {
            *error = QStringLiteral(
                "%1 缺少 anki_build_search_string_json —— 这是搜索构造器用的入口，"
                "dll 比代码旧，先在 backend/ 里 cargo build 再重编").arg(dllPath);
        }
        return false;
    }

    char *raw = nullptr;
    if (m_buildhashFn(&raw) == 0) {
        m_buildhash = raw ? QString::fromUtf8(raw) : QString();
        m_freeString(raw);
    }
    return true;
}

AnkiBackend::~AnkiBackend()
{
    shutdown();
}

bool AnkiBackend::run(uint32_t service, uint32_t method, const QByteArray &input, QByteArray *output, QString *error)
{
    if (error) {
        error->clear();
    }
    if (output) {
        output->clear();
    }
    if (!m_run) {
        if (error) {
            *error = QStringLiteral("backend 未加载");
        }
        return false;
    }

    uint8_t *out = nullptr;
    uint32_t outLen = 0;
    char *outErr = nullptr;
    const int code = m_run(m_handle, service, method,
                           reinterpret_cast<const uint8_t *>(input.constData()),
                           static_cast<uint32_t>(input.size()), &out, &outLen, &outErr);
    if (code != 0) {
        if (error) {
            *error = outErr ? QString::fromUtf8(outErr) : QStringLiteral("backend error（无消息）");
        }
        m_freeString(outErr);
        return false;
    }
    if (out) {
        if (output) {
            const auto *first = reinterpret_cast<const char *>(out);
            output->assign(first, first + outLen);
        }
        m_freeBytes(out, outLen);
    }
    return true;
}

bool AnkiBackend::start(const QString &collectionPath, const QString &mediaDir, const QString &mediaDb, QString *error)
{
    const QByteArray init = ankodec::encodeBackendInit({QStringLiteral("zh-CN"), QStringLiteral("en")});

    uint64_t handle = 0;
    char *outErr = nullptr;
    const int code = m_init(reinterpret_cast<const uint8_t *>(init.constData()),
                            static_cast<uint32_t>(init.size()), &handle, &outErr);
    if (code != 0) {
        if (error) {
            *error = outErr ? QString::fromUtf8(outErr) : QStringLiteral("init 失败（无消息）");
        }
        m_freeString(outErr);
        return false;
    }
    m_handle = handle;

    const QByteArray open = ankodec::encodeOpenCollection(collectionPath, mediaDir, mediaDb);
    QByteArray ignored;
    if (!run(ankiapi::kServiceCollection, ankiapi::kCollectionOpen, open, &ignored, error)) {
        m_close(m_handle);
        m_handle = 0;
        return false;
    }
    return true;
}

void AnkiBackend::shutdown()
{
    if (!m_handle || !m_run) {
        return;
    }
    const QByteArray close = ankodec::encodeCloseCollection(false);
    QByteArray ignored;
    QString ignoredError;
    run(ankiapi::kServiceCollection, ankiapi::kCollectionClose, close, &ignored, &ignoredError);
    m_close(m_handle);
    m_handle = 0;
}

QVector<DeckEntry> AnkiBackend::deckNames(QString *error)
{
    const QByteArray request = ankodec::encodeGetDeckNames(true);
    QByteArray reply;
    if (!run(ankiapi::kServiceDecks, ankiapi::kDecksGetNames, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeDeckNames(reply, error);
}

qint64 AnkiBackend::addDeck(const QString &name, QString *error)
{
    const QByteArray deck = ankodec::encodeAddDeck(name);
    QByteArray reply;
    if (!run(ankiapi::kServiceDecks, ankiapi::kDecksAdd, deck, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithId(reply, error);
}

bool AnkiBackend::removeDeck(qint64 id, QString *error)
{
    const QByteArray request = ankodec::encodeRemoveDecks(id);
    QByteArray ignored;
    return run(ankiapi::kServiceDecks, ankiapi::kDecksRemove, request, &ignored, error);
}

bool AnkiBackend::renameDeck(qint64 deckId, const QString &newName, QString *error)
{
    const QByteArray request = ankodec::encodeRenameDeck(deckId, newName);
    QByteArray ignored;
    return run(ankiapi::kServiceDecks, ankiapi::kDecksRename, request, &ignored, error);
}

qint64 AnkiBackend::createFilteredDeck(const FilteredDeckUpdate &update, QString *error)
{
    // Decks 19 returns an unsaved FilteredDeckForUpdate for did=0; its config
    // carries the scheduler-version preview defaults we must keep.
    QByteArray templateReply;
    if (!run(ankiapi::kServiceDecks, ankiapi::kDecksGetOrCreateFiltered,
             ankodec::encodeDeckId(0), &templateReply, error)) {
        return -1;
    }
    QByteArray templateConfig;
    if (!ankodec::decodeFilteredDeckTemplate(templateReply, &templateConfig, error)) {
        return -1;
    }
    const QByteArray request = ankodec::encodeFilteredDeckUpdate(update, templateConfig);
    if (request.isEmpty()) {
        if (error) {
            *error = QStringLiteral("重建筛选牌组配置失败");
        }
        return -1;
    }
    QByteArray reply;
    if (!run(ankiapi::kServiceDecks, ankiapi::kDecksAddOrUpdateFiltered, request, &reply,
             error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithId(reply, error);
}

qint64 AnkiBackend::reparentDecks(const QVector<qint64> &deckIds, qint64 newParent,
                                  QString *error)
{
    const QByteArray request = ankodec::encodeReparentDecks(deckIds, newParent);
    QByteArray reply;
    if (!run(ankiapi::kServiceDecks, ankiapi::kDecksReparent, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

bool AnkiBackend::deckIsFiltered(qint64 deckId, QString *error)
{
    const QByteArray request = ankodec::encodeDeckId(deckId);
    QByteArray reply;
    if (!run(ankiapi::kServiceDecks, ankiapi::kDecksGetDeck, request, &reply, error)) {
        return false;
    }
    return ankodec::decodeDeckIsFiltered(reply, error);
}

bool AnkiBackend::unburyDeck(qint64 deckId, QString *error)
{
    // Mode ALL = 0 (the proto3 default) unburied manual and sibling cards.
    const QByteArray request = ankodec::encodeUnburyDeckRequest(deckId, 0);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerUnburyDeck, request, &ignored,
               error);
}

qint64 AnkiBackend::rebuildFilteredDeck(qint64 deckId, QString *error)
{
    const QByteArray request = ankodec::encodeDeckId(deckId);
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerRebuildFiltered, request, &reply,
             error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

bool AnkiBackend::emptyFilteredDeck(qint64 deckId, QString *error)
{
    const QByteArray request = ankodec::encodeDeckId(deckId);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerEmptyFiltered, request, &ignored,
               error);
}

bool AnkiBackend::customStudy(const CustomStudyRequestData &request, QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerCustomStudy,
               ankodec::encodeCustomStudyRequest(request), &ignored, error);
}

CustomStudyDefaults AnkiBackend::customStudyDefaults(qint64 deckId, QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerCustomStudyDefaults,
             ankodec::encodeDeckId(deckId), &reply, error)) {
        return {};
    }
    return ankodec::decodeCustomStudyDefaults(reply, error);
}

FsrsReviewSimulation AnkiBackend::simulateFsrsReview(const FsrsSimulationRequest &request,
                                                     QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerSimulateFsrsReview,
             ankodec::encodeSimulateFsrsRequest(request), &reply, error)) {
        return {};
    }
    return ankodec::decodeSimulateFsrsReview(reply, error);
}

FsrsWorkloadSimulation AnkiBackend::simulateFsrsWorkload(const FsrsSimulationRequest &request,
                                                         QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerSimulateFsrsWorkload,
             ankodec::encodeSimulateFsrsRequest(request), &reply, error)) {
        return {};
    }
    return ankodec::decodeSimulateFsrsWorkload(reply, error);
}

FsrsParamsResult AnkiBackend::computeFsrsParams(const FsrsParamsRequest &request, QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerComputeFsrsParams,
             ankodec::encodeComputeFsrsParamsRequest(request), &reply, error)) {
        return {};
    }
    return ankodec::decodeComputeFsrsParams(reply, error);
}

qint64 AnkiBackend::exportDeckApkg(const QString &outPath, qint64 deckId, QString *error)
{
    const QByteArray request =
        ankodec::encodeExportDeckRequest(outPath, deckId, true, true, true, false);
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportExportApkg, request, &reply,
             error)) {
        return -1;
    }
    return ankodec::decodeUInt32(reply, error);
}

bool AnkiBackend::setCurrentDeck(qint64 deckId, QString *error)
{
    const QByteArray request = ankodec::encodeSetCurrentDeck(deckId);
    QByteArray ignored;
    return run(ankiapi::kServiceDecks, ankiapi::kDecksSetCurrent, request, &ignored, error);
}

QueuedCards AnkiBackend::getQueuedCards(uint32_t fetchLimit, bool intradayLearningOnly, QString *error)
{
    const QByteArray request = ankodec::encodeGetQueuedCards(fetchLimit, intradayLearningOnly);
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerGetQueuedCards, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeQueuedCards(reply, error);
}

bool AnkiBackend::answerCard(qint64 cardId, const QByteArray &statesBody, int rating,
                             qint64 answeredAtMillis, uint32_t millisecondsTaken, QString *error)
{
    const QByteArray request = ankodec::encodeAnswerCard(cardId, statesBody, rating,
                                                         answeredAtMillis, millisecondsTaken);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerAnswerCard, request, &ignored, error);
}

RenderedCard AnkiBackend::renderExistingCard(qint64 cardId, bool browser, QString *error)
{
    const QByteArray request = ankodec::encodeRenderExistingCard(cardId, browser);
    QByteArray reply;
    if (!run(ankiapi::kServiceCardRendering, ankiapi::kCardRenderingRenderExistingCard,
             request, &reply, error)) {
        return {};
    }
    return ankodec::decodeRenderCardResponse(reply, error);
}

ExtractedAvTags AnkiBackend::extractAvTags(const QString &text, bool questionSide, QString *error)
{
    const QByteArray request = ankodec::encodeExtractAvTags(text, questionSide);
    QByteArray reply;
    if (!run(ankiapi::kServiceCardRendering, ankiapi::kCardRenderingExtractAvTags,
             request, &reply, error)) {
        return {};
    }
    return ankodec::decodeExtractAvTags(reply, error);
}

QString AnkiBackend::compareAnswer(const QString &expected, const QString &provided,
                                   bool combining, QString *error)
{
    const QByteArray request = ankodec::encodeCompareAnswer(expected, provided, combining);
    QByteArray reply;
    if (!run(ankiapi::kServiceCardRendering, ankiapi::kCardRenderingCompareAnswer,
             request, &reply, error)) {
        return {};
    }
    return ankodec::decodeString(reply, error);
}

QString AnkiBackend::extractClozeForTyping(const QString &text, uint32_t ordinal, QString *error)
{
    const QByteArray request = ankodec::encodeExtractClozeForTyping(text, ordinal);
    QByteArray reply;
    if (!run(ankiapi::kServiceCardRendering, ankiapi::kCardRenderingExtractClozeForTyping,
             request, &reply, error)) {
        return {};
    }
    return ankodec::decodeString(reply, error);
}

bool AnkiBackend::addImageOcclusionNote(const QString &imagePath, const QString &occlusions,
                                        const QString &header, const QString &backExtra,
                                        const QStringList &tags, qint64 notetypeId, QString *error)
{
    const QByteArray request =
        ankio::encodeAddImageOcclusionNote(imagePath, occlusions, header, backExtra, tags, notetypeId);
    QByteArray reply;
    // OpChanges: the editor only needs success/failure, so the empty reply body
    // is fine when the call itself succeeded.
    return run(ankiapi::kServiceImageOcclusion, ankiapi::kImageOcclusionAddNote, request, &reply,
               error);
}

ankio::ImageOcclusionNote AnkiBackend::imageOcclusionNote(qint64 noteId, QString *error)
{
    const QByteArray request = ankio::encodeGetImageOcclusionNote(noteId);
    QByteArray reply;
    if (!run(ankiapi::kServiceImageOcclusion, ankiapi::kImageOcclusionGetNote, request, &reply,
             error)) {
        return {};
    }
    ankio::ImageOcclusionNote note;
    if (!ankio::decodeGetImageOcclusionNoteResponse(reply, &note)) {
        if (error) {
            *error = QStringLiteral("无法解析图像遮挡笔记");
        }
        return {};
    }
    return note;
}

bool AnkiBackend::updateImageOcclusionNote(qint64 noteId, const QString &occlusions,
                                           const QString &header, const QString &backExtra,
                                           const QStringList &tags, QString *error)
{
    const QByteArray request =
        ankio::encodeUpdateImageOcclusionNote(noteId, occlusions, header, backExtra, tags);
    QByteArray reply;
    return run(ankiapi::kServiceImageOcclusion, ankiapi::kImageOcclusionUpdateNote, request,
               &reply, error);
}

QVector<TtsVoice> AnkiBackend::allTtsVoices(bool validate, QString *error)
{
    const QByteArray request = ankodec::encodeAllTtsVoices(validate);
    QByteArray reply;
    if (!run(ankiapi::kServiceCardRendering, ankiapi::kCardRenderingAllTtsVoices,
             request, &reply, error)) {
        return {};
    }
    return ankodec::decodeAllTtsVoices(reply, error);
}

bool AnkiBackend::writeTtsStream(const QString &path, const QString &voiceId, float speed,
                                 const QString &text, QString *error)
{
    const QByteArray request = ankodec::encodeWriteTtsStream(path, voiceId, speed, text);
    QByteArray ignored;
    return run(ankiapi::kServiceCardRendering, ankiapi::kCardRenderingWriteTtsStream,
               request, &ignored, error);
}

qint64 AnkiBackend::defaultNotetypeId(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceNotes, ankiapi::kNotesDefaultsForAdding, {}, &reply, error)) {
        return -1;
    }
    return ankodec::decodeDefaultNotetypeId(reply, error);
}

qint64 AnkiBackend::addNote(qint64 notetypeId, qint64 deckId, const QStringList &fields, QString *error)
{
    return addNoteWithTags(notetypeId, deckId, fields, {}, error);
}

qint64 AnkiBackend::addNoteWithTags(qint64 notetypeId, qint64 deckId, const QStringList &fields,
                                    const QStringList &tags, QString *error)
{
    // new_note returns a Note with backend-canonical guid/mtime; add_note
    // assigns id and usn and answers AddNoteResponse{changes=1, note_id=2} —
    // the same wire shape as OpChangesWithId (changes=1, id=2).
    const QByteArray newNoteRequest = ankodec::encodeNewNote(notetypeId);
    QByteArray reply;
    if (!run(ankiapi::kServiceNotes, ankiapi::kNotesNewNote, newNoteRequest, &reply, error)) {
        return -1;
    }
    NoteTemplate note = ankodec::decodeNoteTemplate(reply, error);
    if (!error->isEmpty()) {
        return -1;
    }
    note.notetypeId = notetypeId;
    note.tags = tags;
    const QByteArray request = ankodec::encodeAddNote(note, deckId, fields);
    QByteArray addReply;
    if (!run(ankiapi::kServiceNotes, ankiapi::kNotesAdd, request, &addReply, error)) {
        return -1;
    }
    const qint64 noteId = ankodec::decodeOpChangesWithId(addReply, error);
    return noteId > 0 ? noteId : -1;
}

QString AnkiBackend::undoStatus(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceCollection, ankiapi::kCollectionGetUndoStatus, {}, &reply, error)) {
        return {};
    }
    return ankodec::decodeUndoName(reply, error);
}

bool AnkiBackend::undo(QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceCollection, ankiapi::kCollectionUndo, {}, &ignored, error);
}

QString AnkiBackend::studiedToday(QString *error)
{
    // Localized by the backend from BackendInit's preferred_langs.
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerStudiedToday, {}, &reply, error)) {
        return {};
    }
    QString value;
    if (!error->isEmpty()) {
        return {};
    }
    // generic.String { string val = 1; }
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == 1 && tag->second == 2) {
            if (const auto text = reader.readLengthDelimited()) {
                value = QString::fromUtf8(*text);
            }
            break;
        }
        if (!reader.skip(tag->second)) {
            break;
        }
    }
    error->clear();
    return value;
}

bool AnkiBackend::setFlag(qint64 cardId, uint32_t flag, QString *error)
{
    const QByteArray request = ankodec::encodeSetFlag(cardId, flag);
    QByteArray ignored;
    return run(ankiapi::kServiceCards, ankiapi::kCardsSetFlag, request, &ignored, error);
}

bool AnkiBackend::setDueDate(const QVector<qint64> &cardIds, const QString &days, QString *error)
{
    const QByteArray request = ankodec::encodeSetDueDate(cardIds, days);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerSetDueDate, request, &ignored, error);
}

bool AnkiBackend::scheduleCardsAsNew(const QVector<qint64> &cardIds, QString *error)
{
    if (cardIds.isEmpty()) {
        return true;
    }
    // 官方顺序：先取 Defaults（BROWSER=0、字段省略成空请求），再把两项开关
    // 带回 ScheduleCardsAsNewRequest；log=true 保留撤销记录。
    QByteArray defaultsReply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerScheduleCardsAsNewDefaults,
             QByteArray(), &defaultsReply, error)) {
        return false;
    }
    const ankodec::ScheduleAsNewDefaults defaults =
        ankodec::decodeScheduleAsNewDefaults(defaultsReply, error);
    if (error && !error->isEmpty()) {
        return false;
    }
    const QByteArray request = ankodec::encodeScheduleCardsAsNew(cardIds, defaults);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerScheduleCardsAsNew,
               request, &ignored, error);
}

bool AnkiBackend::setFlags(const QVector<qint64> &cardIds, uint32_t flag, QString *error)
{
    if (cardIds.isEmpty()) {
        return true;
    }
    const QByteArray request = ankodec::encodeSetFlagList(cardIds, flag);
    QByteArray ignored;
    return run(ankiapi::kServiceCards, ankiapi::kCardsSetFlag, request, &ignored, error);
}

qint64 AnkiBackend::setCardDeck(const QVector<qint64> &cardIds, qint64 deckId, QString *error)
{
    const QByteArray request = ankodec::encodeSetDeckRequest(cardIds, deckId);
    QByteArray reply;
    if (!run(ankiapi::kServiceCards, ankiapi::kCardsSetDeck, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

bool AnkiBackend::gradeNow(const QVector<qint64> &cardIds, int rating, QString *error)
{
    const QByteArray request = ankodec::encodeGradeNowRequest(cardIds, rating);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerGradeNow, request, &ignored, error);
}

qint64 AnkiBackend::sortCards(const QVector<qint64> &cardIds, uint32_t startingFrom,
                              uint32_t stepSize, bool randomize, bool shiftExisting,
                              QString *error)
{
    const QByteArray request =
        ankodec::encodeSortCardsRequest(cardIds, startingFrom, stepSize, randomize, shiftExisting);
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerSortCards, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

ankodec::RepositionDefaults AnkiBackend::repositionDefaults(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceScheduler, ankiapi::kSchedulerRepositionDefaults, QByteArray(),
             &reply, error)) {
        return {};
    }
    return ankodec::decodeRepositionDefaults(reply, error);
}

bool AnkiBackend::setLoadBalancerEnabled(bool enabled, QString *error)
{
    const QByteArray request = ankodec::encodeBool(enabled);
    QByteArray ignored;
    return run(ankiapi::kServiceCollection, ankiapi::kCollectionSetLoadBalancerEnabled, request, &ignored, error);
}

bool AnkiBackend::suspendCard(qint64 cardId, QString *error)
{
    // BuryOrSuspendCardsRequest { repeated int64 card_ids = 1; ... Mode mode = 3; }
    // SUSPEND = 0 is the elided default.
    const QByteArray request = ankodec::encodeCardIds(cardId);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerBuryOrSuspend, request, &ignored, error);
}

bool AnkiBackend::unsuspendCard(qint64 cardId, QString *error)
{
    // restore_buried_and_suspended_cards: anki.cards.CardIds { repeated int64 cids = 1; }
    const QByteArray request = ankodec::encodeCardIds(cardId);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerRestoreBuried, request, &ignored, error);
}

bool AnkiBackend::buryCard(qint64 cardId, QString *error)
{
    // bury_or_suspend_cards with mode BURY; the card leaves today's queue and
    // comes back tomorrow (or via restore_buried_and_suspended_cards).
    const QByteArray request = ankodec::encodeBuryCard(cardId);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerBuryOrSuspend, request, &ignored, error);
}

CardState AnkiBackend::cardState(qint64 cardId, QString *error)
{
    const QByteArray request = ankodec::encodeCardIds(cardId);
    QByteArray reply;
    if (!run(ankiapi::kServiceCards, ankiapi::kCardsGet, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeCardState(reply, error);
}

bool AnkiBackend::suspendCards(const QVector<qint64> &cardIds, QString *error)
{
    const QByteArray request = ankodec::encodeCardIdList(cardIds);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerBuryOrSuspend, request, &ignored, error);
}

bool AnkiBackend::unsuspendCards(const QVector<qint64> &cardIds, QString *error)
{
    const QByteArray request = ankodec::encodeCardIdList(cardIds);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerRestoreBuried, request, &ignored, error);
}

bool AnkiBackend::buryCards(const QVector<qint64> &cardIds, QString *error)
{
    const QByteArray request = ankodec::encodeBuryCardList(cardIds);
    QByteArray ignored;
    return run(ankiapi::kServiceScheduler, ankiapi::kSchedulerBuryOrSuspend, request, &ignored, error);
}

CardFullData AnkiBackend::cardFull(qint64 cardId, QString *error)
{
    const QByteArray request = ankodec::encodeCardIds(cardId);
    QByteArray reply;
    if (!run(ankiapi::kServiceCards, ankiapi::kCardsGet, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeCardFull(reply, error);
}

NoteData AnkiBackend::note(qint64 noteId, QString *error)
{
    const QByteArray request = ankodec::encodeNoteId(noteId);
    QByteArray reply;
    if (!run(ankiapi::kServiceNotes, ankiapi::kNotesGet, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeNoteData(reply, error);
}

bool AnkiBackend::updateNotes(const QVector<NoteData> &notes, QString *error)
{
    const QByteArray request = ankodec::encodeUpdateNotes(notes);
    QByteArray ignored;
    return run(ankiapi::kServiceNotes, ankiapi::kNotesUpdateNotes, request, &ignored, error);
}

bool AnkiBackend::removeNotes(const QVector<qint64> &noteIds, QString *error)
{
    if (noteIds.isEmpty()) {
        return true;
    }
    const QByteArray request = ankodec::encodeRemoveNotes(noteIds);
    QByteArray ignored;
    return run(ankiapi::kServiceNotes, ankiapi::kNotesRemoveNotes, request, &ignored, error);
}

QVector<qint64> AnkiBackend::searchNotes(const QString &query, QString *error)
{
    const QByteArray request = ankodec::encodeSearchRequest(query);
    QByteArray reply;
    if (!run(ankiapi::kServiceSearch, ankiapi::kSearchNotes, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeSearchIds(reply, error);
}

QString AnkiBackend::buildSearchString(const QJsonObject &node, QString *error)
{
    if (error) {
        error->clear();
    }
    if (!m_buildSearchStringJson) {
        if (error) {
            *error = QStringLiteral("backend 缺少搜索构造入口");
        }
        return {};
    }

    const QByteArray payload = QJsonDocument(node).toJson(QJsonDocument::Compact);
    uint8_t *out = nullptr;
    uint32_t outLen = 0;
    char *outErr = nullptr;
    const int code = m_buildSearchStringJson(m_handle,
                                             reinterpret_cast<const uint8_t *>(payload.constData()),
                                             static_cast<uint32_t>(payload.size()),
                                             &out, &outLen, &outErr);
    if (code != 0) {
        if (error) {
            *error = outErr ? QString::fromUtf8(outErr) : QStringLiteral("搜索构造失败（无消息）");
        }
        m_freeString(outErr);
        return {};
    }

    QByteArray reply;
    if (out) {
        reply = QByteArray(reinterpret_cast<const char *>(out), static_cast<int>(outLen));
        m_freeBytes(out, outLen);
    }
    if (error) {
        error->clear();
    }
    // generic.String { string val = 1; }
    QString result;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == 1 && tag->second == 2) {
            if (const auto text = reader.readLengthDelimited()) {
                result = QString::fromUtf8(*text);
            }
            break;
        }
        if (!reader.skip(tag->second)) {
            break;
        }
    }
    return result;
}

QStringList AnkiBackend::allTags(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceTags, ankiapi::kTagsAll, {}, &reply, error)) {
        return {};
    }
    return ankodec::decodeStringList(reply, error);
}

bool AnkiBackend::addNoteTags(const QVector<qint64> &noteIds, const QString &tags, QString *error)
{
    const QByteArray request = ankodec::encodeNoteIdsAndTags(noteIds, tags);
    QByteArray ignored;
    return run(ankiapi::kServiceTags, ankiapi::kTagsAddNote, request, &ignored, error);
}

bool AnkiBackend::removeNoteTags(const QVector<qint64> &noteIds, const QString &tags, QString *error)
{
    const QByteArray request = ankodec::encodeNoteIdsAndTags(noteIds, tags);
    QByteArray ignored;
    return run(ankiapi::kServiceTags, ankiapi::kTagsRemoveNote, request, &ignored, error);
}

qint64 AnkiBackend::findAndReplaceTags(const QVector<qint64> &noteIds, const QString &search,
                                       const QString &replacement, bool regex, bool matchCase,
                                       QString *error)
{
    const QByteArray request = ankodec::encodeFindAndReplaceTagRequest(
        noteIds, search, replacement, regex, matchCase);
    QByteArray reply;
    if (!run(ankiapi::kServiceTags, ankiapi::kTagsFindAndReplace, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

TagTreeNode AnkiBackend::tagTree(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceTags, ankiapi::kTagsTagTree, {}, &reply, error)) {
        return {};
    }
    return ankodec::decodeTagTree(reply, error);
}

qint64 AnkiBackend::clearUnusedTags(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceTags, ankiapi::kTagsClearUnused, {}, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

qint64 AnkiBackend::renameTagPrefix(const QString &currentPrefix, const QString &newPrefix,
                                    QString *error)
{
    const QByteArray request = ankodec::encodeRenameTagsRequest(currentPrefix, newPrefix);
    QByteArray reply;
    if (!run(ankiapi::kServiceTags, ankiapi::kTagsRename, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

qint64 AnkiBackend::reparentTags(const QStringList &tags, const QString &newParent,
                                 QString *error)
{
    const QByteArray request = ankodec::encodeReparentTagsRequest(tags, newParent);
    QByteArray reply;
    if (!run(ankiapi::kServiceTags, ankiapi::kTagsReparent, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

QString AnkiBackend::storeMediaFile(const QString &name, const QByteArray &data, QString *error)
{
    const QByteArray request = ankodec::encodeAddMediaFile(name, data);
    QByteArray reply;
    if (!run(ankiapi::kServiceMedia, ankiapi::kMediaAddFile, request, &reply, error)) {
        return {};
    }
    // generic.String { string val = 1; }
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == 1 && tag->second == 2) {
            if (const auto text = reader.readLengthDelimited()) {
                return QString::fromUtf8(*text);
            }
            break;
        }
        if (!reader.skip(tag->second)) {
            break;
        }
    }
    return {};
}

QString AnkiBackend::addMediaFromPath(const QString &path, QString *error)
{
    const QByteArray request = ankodec::encodeAddMediaFromPath(path);
    QByteArray reply;
    if (!run(ankiapi::kServiceMedia, ankiapi::kMediaAddFromPath, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeString(reply, error);
}

int AnkiBackend::noteFieldsCheck(qint64 notetypeId, const QStringList &fields, QString *error)
{
    const QByteArray request = ankodec::encodeNoteFieldsCheck(notetypeId, fields);
    QByteArray reply;
    if (!run(ankiapi::kServiceNotes, ankiapi::kNotesFieldsCheck, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeNoteFieldsCheckState(reply, error);
}

QStringList AnkiBackend::completeTag(const QString &input, uint32_t matchLimit, QString *error)
{
    const QByteArray request = ankodec::encodeCompleteTag(input, matchLimit);
    QByteArray reply;
    if (!run(ankiapi::kServiceTags, ankiapi::kTagsCompleteTag, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeStringList(reply, error);
}

QByteArray AnkiBackend::importApkgPresets(QString *error)
{
    // The reply IS the ImportAnkiPackageOptions; kept raw for verbatim reuse.
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportPresets, {}, &reply, error)) {
        return {};
    }
    return reply;
}

ImportLogCounts AnkiBackend::importApkg(const QString &packagePath, const QByteArray &optionsRaw,
                                        QString *error)
{
    const QByteArray request = ankodec::encodeImportApkgRequest(packagePath, optionsRaw);
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportImportApkg, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeImportLog(reply, error);
}

qint64 AnkiBackend::exportApkg(const QString &outPath, QString *error)
{
    return exportApkgOpt(outPath, true, error);
}

qint64 AnkiBackend::exportApkgOpt(const QString &outPath, bool withMedia, QString *error)
{
    // Backup-grade defaults: scheduling, deck configs and media included,
    // new (zstd) package format.
    const QByteArray request = ankodec::encodeExportApkgRequest(outPath, true, true, withMedia, false);
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportExportApkg, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeUInt32(reply, error);
}

QByteArray AnkiBackend::csvMetadata(const QString &path, QString *error)
{
    return csvMetadataFor(path, 0, 0, error);
}

QByteArray AnkiBackend::csvMetadataFor(const QString &path, qint64 notetypeId, qint64 deckId,
                                       QString *error)
{
    const QByteArray request = ankodec::encodeCsvMetadataRequest(path, notetypeId, deckId);
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportGetCsvMetadata, request, &reply, error)) {
        return {};
    }
    return reply;
}

ImportLogCounts AnkiBackend::importCsv(const QString &path, const QByteArray &metadataRaw,
                                       QString *error)
{
    const QByteArray request = ankodec::encodeImportCsvRequest(path, metadataRaw);
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportImportCsv, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeImportLog(reply, error);
}

ImportLogCounts AnkiBackend::importJsonFile(const QString &path, QString *error)
{
    const QByteArray request = ankodec::encodeImportJsonFile(path);
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportImportJson, request, &reply,
             error)) {
        return {};
    }
    return ankodec::decodeImportLog(reply, error);
}

qint64 AnkiBackend::exportNoteCsv(const QString &outPath, bool withHtml, bool withTags,
                                  bool withDeck, bool withNotetype, bool withGuid, QString *error)
{
    const QByteArray request = ankodec::encodeExportNoteCsvRequest(
        outPath, withHtml, withTags, withDeck, withNotetype, withGuid);
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportExportNoteCsv, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeUInt32(reply, error);
}

qint64 AnkiBackend::exportCardCsv(const QString &outPath, bool withHtml, QString *error)
{
    const QByteArray request = ankodec::encodeExportCardCsvRequest(outPath, withHtml);
    QByteArray reply;
    if (!run(ankiapi::kServiceImportExport, ankiapi::kImportExportExportCardCsv, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeUInt32(reply, error);
}

QString AnkiBackend::latestProgress(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceCollection, ankiapi::kCollectionLatestProgress, {}, &reply, error)) {
        return {};
    }
    return ankodec::decodeProgressText(reply, error);
}

bool AnkiBackend::setWantsAbort(QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceCollection, ankiapi::kCollectionSetWantsAbort, {}, &ignored, error);
}

bool AnkiBackend::checkDatabase(QStringList *problems, QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceCollection, ankiapi::kCollectionCheckDatabase, {}, &reply, error)) {
        return false;
    }
    const QStringList parsed = ankodec::decodeCheckDatabase(reply, error);
    if (error && !error->isEmpty()) {
        return false;
    }
    if (problems) {
        *problems = parsed;
    }
    return true;
}

bool AnkiBackend::createBackup(const QString &backupFolder, bool force, QString *error)
{
    const QByteArray request = ankodec::encodeCreateBackupRequest(backupFolder, force, true);
    QByteArray reply;
    if (!run(ankiapi::kServiceCollection, ankiapi::kCollectionCreateBackup, request, &reply, error)) {
        return false;
    }
    return ankodec::decodeBool(reply, error);
}

bool AnkiBackend::awaitBackupCompletion(QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceCollection, ankiapi::kCollectionAwaitBackupCompletion, {}, &ignored, error);
}

MediaCheckData AnkiBackend::checkMedia(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceMedia, ankiapi::kMediaCheck, {}, &reply, error)) {
        return {};
    }
    return ankodec::decodeCheckMedia(reply, error);
}

bool AnkiBackend::trashMediaFiles(const QStringList &fileNames, QString *error)
{
    const QByteArray request = ankodec::encodeTrashMediaFilesRequest(fileNames);
    QByteArray ignored;
    return run(ankiapi::kServiceMedia, ankiapi::kMediaTrashFiles, request, &ignored, error);
}

bool AnkiBackend::emptyMediaTrash(QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceMedia, ankiapi::kMediaEmptyTrash, {}, &ignored, error);
}

bool AnkiBackend::restoreMediaTrash(QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceMedia, ankiapi::kMediaRestoreTrash, {}, &ignored, error);
}

EmptyCardsData AnkiBackend::emptyCards(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceCardRendering, ankiapi::kCardRenderingGetEmptyCards, {}, &reply, error)) {
        return {};
    }
    return ankodec::decodeEmptyCards(reply, error);
}

qint64 AnkiBackend::removeCards(const QVector<qint64> &cardIds, QString *error)
{
    const QByteArray request = ankodec::encodeRemoveCardsRequest(cardIds);
    QByteArray reply;
    if (!run(ankiapi::kServiceCards, ankiapi::kCardsRemove, request, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithCount(reply, error);
}

bool AnkiBackend::setActiveBrowserColumns(const QStringList &columns, QString *error)
{
    const QByteArray request = ankodec::encodeStringList(columns);
    QByteArray ignored;
    return run(ankiapi::kServiceSearch, ankiapi::kSetActiveBrowserColumns, request, &ignored, error);
}

QVector<qint64> AnkiBackend::searchCards(const QString &query, QString *error)
{
    const QByteArray request = ankodec::encodeSearchRequest(query);
    QByteArray reply;
    if (!run(ankiapi::kServiceSearch, ankiapi::kSearchCards, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeSearchIds(reply, error);
}

BrowserRowData AnkiBackend::browserRowForId(qint64 cardId, QString *error)
{
    // generic.Int64 { int64 val = 1; } — same wire shape as CardIds.
    const QByteArray request = ankodec::encodeCardIds(cardId);
    QByteArray reply;
    if (!run(ankiapi::kServiceSearch, ankiapi::kBrowserRowForId, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeBrowserRow(reply, error);
}

DeckConfigsForUpdateData AnkiBackend::getDeckConfigsForUpdate(qint64 deckId, QString *error)
{
    // anki.decks.DeckId { int64 did = 1; } — same wire shape as set_current_deck.
    const QByteArray request = ankodec::encodeSetCurrentDeck(deckId);
    QByteArray reply;
    if (!run(ankiapi::kServiceDeckConfig, ankiapi::kDeckConfigGetForUpdate, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeDeckConfigsForUpdate(reply, error);
}

bool AnkiBackend::updateDeckConfigs(qint64 deckId, const QByteArray &deckConfigRaw,
                                    const DeckConfigSwitches &switches, QString *error)
{
    DeckConfigUpdateRequest request;
    request.configs.push_back(deckConfigRaw);
    request.currentDeckLimitsRaw = switches.currentDeckLimitsRaw;
    request.cardStateCustomizer = switches.cardStateCustomizer;
    request.newCardsIgnoreReviewLimit = switches.newCardsIgnoreReviewLimit;
    request.fsrs = switches.fsrs;
    request.applyAllParentLimits = switches.applyAllParentLimits;
    request.fsrsHealthCheck = switches.fsrsHealthCheck;
    QByteArray ignored;
    return run(ankiapi::kServiceDeckConfig, ankiapi::kDeckConfigUpdate,
               ankodec::encodeUpdateDeckConfigs(deckId, request), &ignored, error);
}

bool AnkiBackend::updateDeckConfigs(qint64 deckId, const QByteArray &deckConfigRaw, QString *error)
{
    // The request's collection-level switches have no proto presence: omitting
    // them would write false, silently disabling FSRS and wiping the customizer.
    // Re-read the current values so every caller preserves them.
    const DeckConfigsForUpdateData current = getDeckConfigsForUpdate(deckId, error);
    if (error && !error->isEmpty()) {
        return false;
    }
    DeckConfigSwitches switches;
    switches.cardStateCustomizer = current.cardStateCustomizer;
    switches.newCardsIgnoreReviewLimit = current.newCardsIgnoreReviewLimit;
    switches.fsrs = current.fsrs;
    switches.applyAllParentLimits = current.applyAllParentLimits;
    switches.fsrsHealthCheck = current.fsrsHealthCheck;
    switches.currentDeckLimitsRaw = current.currentDeckLimitsRaw;
    return updateDeckConfigs(deckId, deckConfigRaw, switches, error);
}

namespace {

/// Fills the collection-level half of an UpdateDeckConfigsRequest from the
/// current state, so preset operations never reset unrelated switches.
DeckConfigUpdateRequest presetRequestBase(const DeckConfigsForUpdateData &current)
{
    DeckConfigUpdateRequest request;
    request.currentDeckLimitsRaw = current.currentDeckLimitsRaw;
    request.cardStateCustomizer = current.cardStateCustomizer;
    request.newCardsIgnoreReviewLimit = current.newCardsIgnoreReviewLimit;
    request.fsrs = current.fsrs;
    request.applyAllParentLimits = current.applyAllParentLimits;
    request.fsrsHealthCheck = current.fsrsHealthCheck;
    return request;
}

} // namespace

bool AnkiBackend::duplicateDeckConfig(qint64 deckId, const QString &name, QString *error)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        if (error) {
            *error = QStringLiteral("请输入新预设名称");
        }
        return false;
    }
    const DeckConfigsForUpdateData current = getDeckConfigsForUpdate(deckId, error);
    if (error && !error->isEmpty()) {
        return false;
    }
    const DeckConfigEntry *config = current.current();
    if (!config) {
        if (error) {
            *error = QStringLiteral("找不到当前调度预设");
        }
        return false;
    }
    const QByteArray frame = ankodec::encodeDeckConfigIdentity(config->raw, 0, trimmed);
    if (frame.isEmpty()) {
        if (error) {
            *error = QStringLiteral("无法读取当前预设");
        }
        return false;
    }
    DeckConfigUpdateRequest request = presetRequestBase(current);
    request.configs.push_back(frame);
    QByteArray ignored;
    return run(ankiapi::kServiceDeckConfig, ankiapi::kDeckConfigUpdate,
               ankodec::encodeUpdateDeckConfigs(deckId, request), &ignored, error);
}

bool AnkiBackend::renameDeckConfig(qint64 deckId, const QString &name, QString *error)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        if (error) {
            *error = QStringLiteral("预设名称不能为空");
        }
        return false;
    }
    const DeckConfigsForUpdateData current = getDeckConfigsForUpdate(deckId, error);
    if (error && !error->isEmpty()) {
        return false;
    }
    const DeckConfigEntry *config = current.current();
    if (!config) {
        if (error) {
            *error = QStringLiteral("找不到当前调度预设");
        }
        return false;
    }
    const QByteArray frame = ankodec::encodeDeckConfigIdentity(config->raw, config->id, trimmed);
    if (frame.isEmpty()) {
        if (error) {
            *error = QStringLiteral("无法读取当前预设");
        }
        return false;
    }
    DeckConfigUpdateRequest request = presetRequestBase(current);
    request.configs.push_back(frame);
    QByteArray ignored;
    return run(ankiapi::kServiceDeckConfig, ankiapi::kDeckConfigUpdate,
               ankodec::encodeUpdateDeckConfigs(deckId, request), &ignored, error);
}

bool AnkiBackend::removeDeckConfig(qint64 deckId, QString *error)
{
    const DeckConfigsForUpdateData current = getDeckConfigsForUpdate(deckId, error);
    if (error && !error->isEmpty()) {
        return false;
    }
    const DeckConfigEntry *config = current.current();
    if (!config) {
        if (error) {
            *error = QStringLiteral("找不到当前调度预设");
        }
        return false;
    }
    if (config->id == 1) {
        if (error) {
            *error = QStringLiteral("不能删除默认预设");
        }
        return false;
    }
    QByteArray defaultRaw;
    for (const DeckConfigEntry &entry : current.configs) {
        if (entry.id == 1) {
            defaultRaw = entry.raw;
            break;
        }
    }
    if (defaultRaw.isEmpty() && current.defaults.id == 1) {
        defaultRaw = current.defaults.raw;
    }
    if (defaultRaw.isEmpty()) {
        if (error) {
            *error = QStringLiteral("找不到默认调度预设");
        }
        return false;
    }
    DeckConfigUpdateRequest request = presetRequestBase(current);
    request.configs.push_back(defaultRaw);
    request.removedConfigIds.push_back(config->id);
    QByteArray ignored;
    return run(ankiapi::kServiceDeckConfig, ankiapi::kDeckConfigUpdate,
               ankodec::encodeUpdateDeckConfigs(deckId, request), &ignored, error);
}

QVector<NotetypeName> AnkiBackend::notetypeNames(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesGetNames, {}, &reply, error)) {
        return {};
    }
    return ankodec::decodeNotetypeNames(reply, error);
}

QStringList AnkiBackend::notetypeFieldNames(qint64 notetypeId, QString *error)
{
    const QByteArray request = ankodec::encodeNewNote(notetypeId); // NotetypeId{ntid=1}
    QByteArray reply;
    if (!run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesGet, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeNotetypeFieldNames(reply, error);
}

ChangeNotetypeInfo AnkiBackend::changeNotetypeInfo(qint64 oldNotetypeId, qint64 newNotetypeId,
                                                  QString *error)
{
    const QByteArray request =
        ankodec::encodeGetChangeNotetypeInfo(oldNotetypeId, newNotetypeId);
    QByteArray reply;
    if (!run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesGetChangeInfo, request, &reply,
             error)) {
        return {};
    }
    return ankodec::decodeChangeNotetypeInfo(reply, error);
}

bool AnkiBackend::changeNotetype(const QVector<qint64> &noteIds, const ChangeNotetypeInfo &info,
                                 QString *error)
{
    const QByteArray request = ankodec::encodeChangeNotetype(noteIds, info);
    QByteArray ignored;
    return run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesChange, request, &ignored, error);
}

QVector<NotetypeUseCount> AnkiBackend::notetypeUseCounts(QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesGetNamesAndCounts, {}, &reply, error)) {
        return {};
    }
    return ankodec::decodeNotetypeUseCounts(reply, error);
}

NotetypeData AnkiBackend::notetype(qint64 notetypeId, QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesGet,
             ankodec::encodeNotetypeId(notetypeId), &reply, error)) {
        return {};
    }
    return ankodec::decodeNotetype(reply, error);
}

qint64 AnkiBackend::addNotetype(const NotetypeData &notetype, QString *error)
{
    QByteArray reply;
    if (!run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesAdd,
             ankodec::encodeNotetype(notetype), &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithId(reply, error);
}

bool AnkiBackend::updateNotetype(const NotetypeData &notetype, QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesUpdate,
               ankodec::encodeNotetype(notetype), &ignored, error);
}

bool AnkiBackend::removeNotetype(qint64 notetypeId, QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesRemove,
               ankodec::encodeNotetypeId(notetypeId), &ignored, error);
}

qint64 AnkiBackend::addStockNotetype(int kind, QString *error)
{
    QByteArray jsonReply;
    if (!run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesGetStockLegacy,
             ankodec::encodeStockNotetype(kind), &jsonReply, error)) {
        return -1;
    }
    const QString json = ankodec::decodeString(jsonReply, error);
    if (error && !error->isEmpty()) {
        return -1;
    }
    QByteArray added;
    if (!run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesAddLegacy,
             ankodec::encodeJson(json.toUtf8()), &added, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithId(added, error);
}

bool AnkiBackend::restoreNotetypeToStock(qint64 notetypeId, int forceKind, QString *error)
{
    QByteArray ignored;
    return run(ankiapi::kServiceNotetypes, ankiapi::kNotetypesRestoreStock,
               ankodec::encodeRestoreNotetypeToStock(notetypeId, forceKind), &ignored, error);
}

GraphsData AnkiBackend::statsGraphs(const QString &search, uint32_t days, QString *error)
{
    const QByteArray request = ankodec::encodeGraphsRequest(search, days);
    QByteArray reply;
    if (!run(ankiapi::kServiceStats, ankiapi::kStatsGraphs, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeGraphsData(reply, error);
}

CardStatsData AnkiBackend::cardStats(qint64 cardId, QString *error)
{
    // cards.CardId { int64 cid = 1; } — same wire shape as the CardIds helper.
    const QByteArray request = ankodec::encodeCardIds(cardId);
    QByteArray reply;
    if (!run(ankiapi::kServiceStats, ankiapi::kStatsCardStats, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeCardStats(reply, error);
}
