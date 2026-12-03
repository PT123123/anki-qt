#include <QtTest>

#include <QFile>
#include <QMap>
#include <QRegularExpression>
#include <QString>

#include "api.h"

// Service/method indexes are wire protocol, and they are duplicated in three
// places: anki's generated python bridge (the authority for this checkout),
// backend/src/api.rs, and src/api.h. This test reconciles all three.

namespace {

QString readAll(const QString &path, bool *ok)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *ok = false;
        return QString();
    }
    *ok = true;
    return QString::fromUtf8(file.readAll());
}

QMap<QString, QPair<int, int>> parseGeneratedPython(const QString &path, int *total)
{
    QMap<QString, QPair<int, int>> out;
    bool ok = false;
    const QString text = readAll(path, &ok);
    if (!ok) {
        return out;
    }

    // Some generated raw methods carry a docstring between the signature and
    // the return statement, so allow arbitrary text in between (DOTALL).
    QRegularExpression re(
        QStringLiteral(R"(def (\w+)_raw\(self, message: bytes\) -> bytes:.*?return self\._run_command\((\d+), (\d+), message)"));
    re.setPatternOptions(QRegularExpression::DotMatchesEverythingOption);
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        *total += 1;
        out.insert(match.captured(1), qMakePair(match.captured(2).toInt(), match.captured(3).toInt()));
    }
    return out;
}

QMap<QString, int> parseRustApi(const QString &path)
{
    QMap<QString, int> out;
    bool ok = false;
    const QString text = readAll(path, &ok);
    if (!ok) {
        return out;
    }
    const QRegularExpression re(QStringLiteral(R"(pub const (\w+): u32 = (\d+);)"));
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        out.insert(match.captured(1), match.captured(2).toInt());
    }
    return out;
}

} // namespace

class TestApiIndex : public QObject
{
    Q_OBJECT

private slots:
    void indexesMatchAcrossPythonRustAndCpp();
};

void TestApiIndex::indexesMatchAcrossPythonRustAndCpp()
{
    const QString generated = QStringLiteral(ANKI_DESKTOP_ROOT) + QStringLiteral("/out/pylib/anki/_backend_generated.py");
    const QString rustApi = QStringLiteral(ANKI_API_RS_PATH);

    int total = 0;
    const auto python = parseGeneratedPython(generated, &total);
    QVERIFY2(total > 100,
             qPrintable(QStringLiteral("only %1 generated methods parsed from %2 — the parser or the file is wrong")
                            .arg(total)
                            .arg(generated)));

    const auto rust = parseRustApi(rustApi);
    QVERIFY2(rust.size() >= 34,
             qPrintable(QStringLiteral("only %1 constants parsed from %2").arg(rust.size()).arg(rustApi)));

    struct Expectation
    {
        const char *pythonName;
        const char *rustService;
        const char *rustMethod;
        uint32_t cppService;
        uint32_t cppMethod;
    };

    const Expectation expectations[] = {
        {"open_collection", "SVC_COLLECTION", "COL_OPEN", ankiapi::kServiceCollection, ankiapi::kCollectionOpen},
        {"close_collection", "SVC_COLLECTION", "COL_CLOSE", ankiapi::kServiceCollection, ankiapi::kCollectionClose},
        {"add_deck", "SVC_DECKS", "DECKS_ADD", ankiapi::kServiceDecks, ankiapi::kDecksAdd},
        {"get_deck_names", "SVC_DECKS", "DECKS_GET_NAMES", ankiapi::kServiceDecks, ankiapi::kDecksGetNames},
        {"remove_decks", "SVC_DECKS", "DECKS_REMOVE", ankiapi::kServiceDecks, ankiapi::kDecksRemove},
        {"set_current_deck", "SVC_DECKS", "DECKS_SET_CURRENT", ankiapi::kServiceDecks, ankiapi::kDecksSetCurrent},
        {"get_queued_cards", "SVC_SCHEDULER", "SCHED_GET_QUEUED_CARDS", ankiapi::kServiceScheduler, ankiapi::kSchedulerGetQueuedCards},
        {"answer_card", "SVC_SCHEDULER", "SCHED_ANSWER_CARD", ankiapi::kServiceScheduler, ankiapi::kSchedulerAnswerCard},
        {"render_existing_card", "SVC_CARD_RENDERING", "CARD_RENDERING_RENDER_EXISTING", ankiapi::kServiceCardRendering, ankiapi::kCardRenderingRenderExistingCard},
        {"all_tts_voices", "SVC_CARD_RENDERING", "CARD_RENDERING_ALL_TTS_VOICES", ankiapi::kServiceCardRendering, ankiapi::kCardRenderingAllTtsVoices},
        {"write_tts_stream", "SVC_CARD_RENDERING", "CARD_RENDERING_WRITE_TTS_STREAM", ankiapi::kServiceCardRendering, ankiapi::kCardRenderingWriteTtsStream},
        {"extract_av_tags", "SVC_CARD_RENDERING", "CARD_RENDERING_EXTRACT_AV_TAGS", ankiapi::kServiceCardRendering, ankiapi::kCardRenderingExtractAvTags},
        {"new_note", "SVC_NOTES", "NOTES_NEW_NOTE", ankiapi::kServiceNotes, ankiapi::kNotesNewNote},
        {"add_note", "SVC_NOTES", "NOTES_ADD", ankiapi::kServiceNotes, ankiapi::kNotesAdd},
        {"defaults_for_adding", "SVC_NOTES", "NOTES_DEFAULTS_FOR_ADDING", ankiapi::kServiceNotes, ankiapi::kNotesDefaultsForAdding},
        {"get_undo_status", "SVC_COLLECTION", "COL_GET_UNDO_STATUS", ankiapi::kServiceCollection, ankiapi::kCollectionGetUndoStatus},
        {"undo", "SVC_COLLECTION", "COL_UNDO", ankiapi::kServiceCollection, ankiapi::kCollectionUndo},
        {"studied_today", "SVC_SCHEDULER", "SCHED_STUDIED_TODAY", ankiapi::kServiceScheduler, ankiapi::kSchedulerStudiedToday},
        {"restore_buried_and_suspended_cards", "SVC_SCHEDULER", "SCHED_RESTORE_BURIED", ankiapi::kServiceScheduler, ankiapi::kSchedulerRestoreBuried},
        {"bury_or_suspend_cards", "SVC_SCHEDULER", "SCHED_BURY_OR_SUSPEND", ankiapi::kServiceScheduler, ankiapi::kSchedulerBuryOrSuspend},
        {"get_card", "SVC_CARDS", "CARDS_GET", ankiapi::kServiceCards, ankiapi::kCardsGet},
        {"set_flag", "SVC_CARDS", "CARDS_SET_FLAG", ankiapi::kServiceCards, ankiapi::kCardsSetFlag},
        {"latest_progress", "SVC_COLLECTION", "COL_LATEST_PROGRESS", ankiapi::kServiceCollection, ankiapi::kCollectionLatestProgress},
        {"set_wants_abort", "SVC_COLLECTION", "COL_SET_WANTS_ABORT", ankiapi::kServiceCollection, ankiapi::kCollectionSetWantsAbort},
        {"import_anki_package", "SVC_IMPORT_EXPORT", "IMPORT_EXPORT_IMPORT_APKG", ankiapi::kServiceImportExport, ankiapi::kImportExportImportApkg},
        {"get_import_anki_package_presets", "SVC_IMPORT_EXPORT", "IMPORT_EXPORT_PRESETS", ankiapi::kServiceImportExport, ankiapi::kImportExportPresets},
        {"export_anki_package", "SVC_IMPORT_EXPORT", "IMPORT_EXPORT_EXPORT_APKG", ankiapi::kServiceImportExport, ankiapi::kImportExportExportApkg},
        {"get_csv_metadata", "SVC_IMPORT_EXPORT", "IMPORT_EXPORT_GET_CSV_METADATA", ankiapi::kServiceImportExport, ankiapi::kImportExportGetCsvMetadata},
        {"import_csv", "SVC_IMPORT_EXPORT", "IMPORT_EXPORT_IMPORT_CSV", ankiapi::kServiceImportExport, ankiapi::kImportExportImportCsv},
        {"export_note_csv", "SVC_IMPORT_EXPORT", "IMPORT_EXPORT_EXPORT_NOTE_CSV", ankiapi::kServiceImportExport, ankiapi::kImportExportExportNoteCsv},
        {"export_card_csv", "SVC_IMPORT_EXPORT", "IMPORT_EXPORT_EXPORT_CARD_CSV", ankiapi::kServiceImportExport, ankiapi::kImportExportExportCardCsv},
        {"search_cards", "SVC_SEARCH", "SEARCH_CARDS", ankiapi::kServiceSearch, ankiapi::kSearchCards},
        {"browser_row_for_id", "SVC_SEARCH", "BROWSER_ROW_FOR_ID", ankiapi::kServiceSearch, ankiapi::kBrowserRowForId},
        {"set_active_browser_columns", "SVC_SEARCH", "SET_ACTIVE_BROWSER_COLUMNS", ankiapi::kServiceSearch, ankiapi::kSetActiveBrowserColumns},
        {"get_deck_configs_for_update", "SVC_DECK_CONFIG", "DECK_CONFIG_GET_FOR_UPDATE", ankiapi::kServiceDeckConfig, ankiapi::kDeckConfigGetForUpdate},
        {"update_deck_configs", "SVC_DECK_CONFIG", "DECK_CONFIG_UPDATE", ankiapi::kServiceDeckConfig, ankiapi::kDeckConfigUpdate},
        {"get_notetype", "SVC_NOTETYPES", "NOTETYPES_GET", ankiapi::kServiceNotetypes, ankiapi::kNotetypesGet},
        {"get_notetype_names", "SVC_NOTETYPES", "NOTETYPES_GET_NAMES", ankiapi::kServiceNotetypes, ankiapi::kNotetypesGetNames},
        {"card_stats", "SVC_STATS", "STATS_CARD_STATS", ankiapi::kServiceStats, ankiapi::kStatsCardStats},
        {"get_review_logs", "SVC_STATS", "STATS_GET_REVIEW_LOGS", ankiapi::kServiceStats, ankiapi::kStatsGetReviewLogs},
        {"graphs", "SVC_STATS", "STATS_GRAPHS", ankiapi::kServiceStats, ankiapi::kStatsGraphs},
        {"search_notes", "SVC_SEARCH", "SEARCH_NOTES", ankiapi::kServiceSearch, ankiapi::kSearchNotes},
        {"get_note", "SVC_NOTES", "NOTES_GET", ankiapi::kServiceNotes, ankiapi::kNotesGet},
        {"update_notes", "SVC_NOTES", "NOTES_UPDATE_NOTES", ankiapi::kServiceNotes, ankiapi::kNotesUpdateNotes},
        {"all_tags", "SVC_TAGS", "TAGS_ALL", ankiapi::kServiceTags, ankiapi::kTagsAll},
        {"add_note_tags", "SVC_TAGS", "TAGS_ADD_NOTE", ankiapi::kServiceTags, ankiapi::kTagsAddNote},
        {"remove_note_tags", "SVC_TAGS", "TAGS_REMOVE_NOTE", ankiapi::kServiceTags, ankiapi::kTagsRemoveNote},
        {"add_media_file", "SVC_MEDIA", "MEDIA_ADD_FILE", ankiapi::kServiceMedia, ankiapi::kMediaAddFile},
        {"add_media_from_path", "SVC_MEDIA", "MEDIA_ADD_FROM_PATH", ankiapi::kServiceMedia, ankiapi::kMediaAddFromPath},
        {"note_fields_check", "SVC_NOTES", "NOTES_FIELDS_CHECK", ankiapi::kServiceNotes, ankiapi::kNotesFieldsCheck},
        {"complete_tag", "SVC_TAGS", "TAGS_COMPLETE_TAG", ankiapi::kServiceTags, ankiapi::kTagsCompleteTag},
        {"set_due_date", "SVC_SCHEDULER", "SCHED_SET_DUE_DATE", ankiapi::kServiceScheduler, ankiapi::kSchedulerSetDueDate},
        {"set_load_balancer_enabled", "SVC_COLLECTION", "COL_SET_LOAD_BALANCER_ENABLED", ankiapi::kServiceCollection, ankiapi::kCollectionSetLoadBalancerEnabled},
        {"get_config_json", "SVC_CONFIG", "CONFIG_GET_CONFIG_JSON", ankiapi::kServiceConfig, ankiapi::kConfigGetConfigJson},
        {"set_config_json", "SVC_CONFIG", "CONFIG_SET_CONFIG_JSON", ankiapi::kServiceConfig, ankiapi::kConfigSetConfigJson},
        {"get_all_config", "SVC_CONFIG", "CONFIG_GET_ALL_CONFIG", ankiapi::kServiceConfig, ankiapi::kConfigGetAllConfig},
        {"build_search_string", "SVC_SEARCH", "SEARCH_BUILD_SEARCH_STRING", ankiapi::kServiceSearch, ankiapi::kSearchBuildSearchString},
        {"join_search_nodes", "SVC_SEARCH", "SEARCH_JOIN_SEARCH_NODES", ankiapi::kServiceSearch, ankiapi::kSearchJoinSearchNodes},
        {"create_backup", "SVC_COLLECTION", "COL_CREATE_BACKUP", ankiapi::kServiceCollection, ankiapi::kCollectionCreateBackup},
        {"await_backup_completion", "SVC_COLLECTION", "COL_AWAIT_BACKUP_COMPLETION", ankiapi::kServiceCollection, ankiapi::kCollectionAwaitBackupCompletion},
        {"check_database", "SVC_COLLECTION", "COL_CHECK_DATABASE", ankiapi::kServiceCollection, ankiapi::kCollectionCheckDatabase},
        {"remove_cards", "SVC_CARDS", "CARDS_REMOVE", ankiapi::kServiceCards, ankiapi::kCardsRemove},
        {"get_empty_cards", "SVC_CARD_RENDERING", "CARD_RENDERING_GET_EMPTY_CARDS", ankiapi::kServiceCardRendering, ankiapi::kCardRenderingGetEmptyCards},
        {"compare_answer", "SVC_CARD_RENDERING", "CARD_RENDERING_COMPARE_ANSWER", ankiapi::kServiceCardRendering, ankiapi::kCardRenderingCompareAnswer},
        {"extract_cloze_for_typing", "SVC_CARD_RENDERING", "CARD_RENDERING_EXTRACT_CLOZE_FOR_TYPING", ankiapi::kServiceCardRendering, ankiapi::kCardRenderingExtractClozeForTyping},
        {"check_media", "SVC_MEDIA", "MEDIA_CHECK", ankiapi::kServiceMedia, ankiapi::kMediaCheck},
        {"trash_media_files", "SVC_MEDIA", "MEDIA_TRASH_FILES", ankiapi::kServiceMedia, ankiapi::kMediaTrashFiles},
        {"empty_trash", "SVC_MEDIA", "MEDIA_EMPTY_TRASH", ankiapi::kServiceMedia, ankiapi::kMediaEmptyTrash},
        {"restore_trash", "SVC_MEDIA", "MEDIA_RESTORE_TRASH", ankiapi::kServiceMedia, ankiapi::kMediaRestoreTrash},
        {"clear_unused_tags", "SVC_TAGS", "TAGS_CLEAR_UNUSED", ankiapi::kServiceTags, ankiapi::kTagsClearUnused},
        {"set_tag_collapsed", "SVC_TAGS", "TAGS_SET_COLLAPSED", ankiapi::kServiceTags, ankiapi::kTagsSetCollapsed},
        {"tag_tree", "SVC_TAGS", "TAGS_TAG_TREE", ankiapi::kServiceTags, ankiapi::kTagsTagTree},
        {"reparent_tags", "SVC_TAGS", "TAGS_REPARENT", ankiapi::kServiceTags, ankiapi::kTagsReparent},
        {"rename_tags", "SVC_TAGS", "TAGS_RENAME", ankiapi::kServiceTags, ankiapi::kTagsRename},
        {"get_deck", "SVC_DECKS", "DECKS_GET_DECK", ankiapi::kServiceDecks, ankiapi::kDecksGetDeck},
        {"reparent_decks", "SVC_DECKS", "DECKS_REPARENT", ankiapi::kServiceDecks, ankiapi::kDecksReparent},
        {"rename_deck", "SVC_DECKS", "DECKS_RENAME", ankiapi::kServiceDecks, ankiapi::kDecksRename},
        {"unbury_deck", "SVC_SCHEDULER", "SCHED_UNBURY_DECK", ankiapi::kServiceScheduler, ankiapi::kSchedulerUnburyDeck},
        {"empty_filtered_deck", "SVC_SCHEDULER", "SCHED_EMPTY_FILTERED", ankiapi::kServiceScheduler, ankiapi::kSchedulerEmptyFiltered},
        {"rebuild_filtered_deck", "SVC_SCHEDULER", "SCHED_REBUILD_FILTERED", ankiapi::kServiceScheduler, ankiapi::kSchedulerRebuildFiltered},
        {"find_and_replace", "SVC_SEARCH", "SEARCH_FIND_AND_REPLACE", ankiapi::kServiceSearch, ankiapi::kSearchFindAndReplace},
        {"find_and_replace_tag", "SVC_TAGS", "TAGS_FIND_AND_REPLACE", ankiapi::kServiceTags, ankiapi::kTagsFindAndReplace},
        {"set_deck", "SVC_CARDS", "CARDS_SET_DECK", ankiapi::kServiceCards, ankiapi::kCardsSetDeck},
        {"grade_now", "SVC_SCHEDULER", "SCHED_GRADE_NOW", ankiapi::kServiceScheduler, ankiapi::kSchedulerGradeNow},
        {"sort_cards", "SVC_SCHEDULER", "SCHED_SORT_CARDS", ankiapi::kServiceScheduler, ankiapi::kSchedulerSortCards},
        {"reposition_defaults", "SVC_SCHEDULER", "SCHED_REPOSITION_DEFAULTS", ankiapi::kServiceScheduler, ankiapi::kSchedulerRepositionDefaults},
        {"schedule_cards_as_new", "SVC_SCHEDULER", "SCHED_SCHEDULE_CARDS_AS_NEW", ankiapi::kServiceScheduler, ankiapi::kSchedulerScheduleCardsAsNew},
        {"get_change_notetype_info", "SVC_NOTETYPES", "NOTETYPES_GET_CHANGE_INFO", ankiapi::kServiceNotetypes, ankiapi::kNotetypesGetChangeInfo},
        {"change_notetype", "SVC_NOTETYPES", "NOTETYPES_CHANGE", ankiapi::kServiceNotetypes, ankiapi::kNotetypesChange},
        {"import_json_file", "SVC_IMPORT_EXPORT", "IMPORT_EXPORT_IMPORT_JSON", ankiapi::kServiceImportExport, ankiapi::kImportExportImportJson},
        {"add_image_occlusion_note", "SVC_IMAGE_OCCLUSION", "IO_ADD_NOTE", ankiapi::kServiceImageOcclusion, ankiapi::kImageOcclusionAddNote},
        {"get_image_occlusion_note", "SVC_IMAGE_OCCLUSION", "IO_GET_NOTE", ankiapi::kServiceImageOcclusion, ankiapi::kImageOcclusionGetNote},
        {"update_image_occlusion_note", "SVC_IMAGE_OCCLUSION", "IO_UPDATE_NOTE", ankiapi::kServiceImageOcclusion, ankiapi::kImageOcclusionUpdateNote},
    };

    for (const auto &want : expectations) {
        const QString name = QString::fromLatin1(want.pythonName);
        QVERIFY2(python.contains(name), qPrintable(QStringLiteral("%1 missing from generated python").arg(name)));
        const auto pair = python.value(name);
        QCOMPARE(pair.first, static_cast<int>(want.cppService));
        QCOMPARE(pair.second, static_cast<int>(want.cppMethod));

        QVERIFY2(rust.contains(want.rustService), want.rustService);
        QVERIFY2(rust.contains(want.rustMethod), want.rustMethod);
        QCOMPARE(rust.value(want.rustService), static_cast<int>(want.cppService));
        QCOMPARE(rust.value(want.rustMethod), static_cast<int>(want.cppMethod));
    }

    // control: these constants are not all zero, so a silently-empty parse
    // could not pass the comparisons above by accident.
    QVERIFY(ankiapi::kDecksAdd != 0);
    QVERIFY(ankiapi::kServiceDecks != ankiapi::kServiceCollection);
}

QTEST_APPLESS_MAIN(TestApiIndex)
#include "tst_api_index.moc"
