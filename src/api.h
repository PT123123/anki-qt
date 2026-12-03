#pragma once

#include <cstdint>

// Mirrors backend/src/api.rs. Both sides are checked against
// anki-desktop/out/pylib/anki/_backend_generated.py by tests/tst_api_index.cpp;
// these numbers are wire protocol, not enum values from the .proto files.

namespace ankiapi {

inline constexpr uint32_t kServiceCollection = 3;
inline constexpr uint32_t kCollectionOpen = 0;
inline constexpr uint32_t kCollectionClose = 1;
inline constexpr uint32_t kCollectionCreateBackup = 2;
inline constexpr uint32_t kCollectionAwaitBackupCompletion = 3;
inline constexpr uint32_t kCollectionLatestProgress = 4;
inline constexpr uint32_t kCollectionSetWantsAbort = 5;
inline constexpr uint32_t kCollectionCheckDatabase = 6;
inline constexpr uint32_t kCollectionGetUndoStatus = 7;
inline constexpr uint32_t kCollectionUndo = 8;
inline constexpr uint32_t kCollectionSetLoadBalancerEnabled = 14;

inline constexpr uint32_t kServiceImportExport = 39;
inline constexpr uint32_t kImportExportImportApkg = 2;
inline constexpr uint32_t kImportExportPresets = 3;
inline constexpr uint32_t kImportExportExportApkg = 4;
inline constexpr uint32_t kImportExportGetCsvMetadata = 5;
inline constexpr uint32_t kImportExportImportCsv = 6;
inline constexpr uint32_t kImportExportExportNoteCsv = 7;
inline constexpr uint32_t kImportExportExportCardCsv = 8;
inline constexpr uint32_t kImportExportImportJson = 9;

inline constexpr uint32_t kServiceSearch = 29;
inline constexpr uint32_t kSearchBuildSearchString = 0;
inline constexpr uint32_t kSearchCards = 1;
inline constexpr uint32_t kSearchNotes = 2;
inline constexpr uint32_t kSearchJoinSearchNodes = 3;
inline constexpr uint32_t kSearchFindAndReplace = 5;
inline constexpr uint32_t kBrowserRowForId = 7;
inline constexpr uint32_t kSetActiveBrowserColumns = 8;

inline constexpr uint32_t kServiceDeckConfig = 11;
inline constexpr uint32_t kDeckConfigGetForUpdate = 6;
inline constexpr uint32_t kDeckConfigUpdate = 7;

inline constexpr uint32_t kServiceNotetypes = 23;
inline constexpr uint32_t kNotetypesAdd = 0;
inline constexpr uint32_t kNotetypesUpdate = 1;
inline constexpr uint32_t kNotetypesAddLegacy = 2;
inline constexpr uint32_t kNotetypesGetStockLegacy = 5;
inline constexpr uint32_t kNotetypesGet = 6;
inline constexpr uint32_t kNotetypesGetNames = 8;
inline constexpr uint32_t kNotetypesGetNamesAndCounts = 9;
inline constexpr uint32_t kNotetypesRemove = 11;
inline constexpr uint32_t kNotetypesGetChangeInfo = 14;
inline constexpr uint32_t kNotetypesChange = 15;
inline constexpr uint32_t kNotetypesRestoreStock = 17;

inline constexpr uint32_t kServiceImageOcclusion = 37;
inline constexpr uint32_t kImageOcclusionGetNote = 1;
inline constexpr uint32_t kImageOcclusionAddNote = 4;
inline constexpr uint32_t kImageOcclusionUpdateNote = 5;

inline constexpr uint32_t kServiceDecks = 7;
inline constexpr uint32_t kDecksAdd = 1;
inline constexpr uint32_t kDecksGetDeck = 8;
inline constexpr uint32_t kDecksGetNames = 13;
inline constexpr uint32_t kDecksRemove = 16;
inline constexpr uint32_t kDecksReparent = 17;
inline constexpr uint32_t kDecksRename = 18;
inline constexpr uint32_t kDecksGetOrCreateFiltered = 19;
inline constexpr uint32_t kDecksAddOrUpdateFiltered = 20;
inline constexpr uint32_t kDecksSetCurrent = 22;

inline constexpr uint32_t kServiceScheduler = 13;
inline constexpr uint32_t kSchedulerGetQueuedCards = 3;
inline constexpr uint32_t kSchedulerAnswerCard = 4;
inline constexpr uint32_t kSchedulerStudiedToday = 6;
inline constexpr uint32_t kSchedulerRestoreBuried = 12;
inline constexpr uint32_t kSchedulerUnburyDeck = 13;
inline constexpr uint32_t kSchedulerBuryOrSuspend = 14;
inline constexpr uint32_t kSchedulerEmptyFiltered = 15;
inline constexpr uint32_t kSchedulerRebuildFiltered = 16;
inline constexpr uint32_t kSchedulerScheduleCardsAsNew = 17;
inline constexpr uint32_t kSchedulerScheduleCardsAsNewDefaults = 18;
inline constexpr uint32_t kSchedulerSetDueDate = 19;
inline constexpr uint32_t kSchedulerGradeNow = 20;
inline constexpr uint32_t kSchedulerSortCards = 21;
inline constexpr uint32_t kSchedulerCustomStudy = 27;
inline constexpr uint32_t kSchedulerCustomStudyDefaults = 28;
inline constexpr uint32_t kSchedulerRepositionDefaults = 29;
inline constexpr uint32_t kSchedulerComputeFsrsParams = 30;
inline constexpr uint32_t kSchedulerSimulateFsrsReview = 33;
inline constexpr uint32_t kSchedulerSimulateFsrsWorkload = 34;

inline constexpr uint32_t kServiceCards = 5;
inline constexpr uint32_t kCardsGet = 0;
inline constexpr uint32_t kCardsRemove = 2;
inline constexpr uint32_t kCardsSetDeck = 3;
inline constexpr uint32_t kCardsSetFlag = 4;

inline constexpr uint32_t kServiceCardRendering = 27;
inline constexpr uint32_t kCardRenderingAllTtsVoices = 1;
inline constexpr uint32_t kCardRenderingWriteTtsStream = 2;
inline constexpr uint32_t kCardRenderingExtractAvTags = 3;
inline constexpr uint32_t kCardRenderingGetEmptyCards = 5;
inline constexpr uint32_t kCardRenderingRenderExistingCard = 6;
inline constexpr uint32_t kCardRenderingCompareAnswer = 15;
inline constexpr uint32_t kCardRenderingExtractClozeForTyping = 16;

inline constexpr uint32_t kServiceNotes = 25;
inline constexpr uint32_t kNotesNewNote = 0;
inline constexpr uint32_t kNotesAdd = 1;
inline constexpr uint32_t kNotesDefaultsForAdding = 3;
inline constexpr uint32_t kNotesUpdateNotes = 5;
inline constexpr uint32_t kNotesGet = 6;
inline constexpr uint32_t kNotesRemoveNotes = 7;
inline constexpr uint32_t kNotesFieldsCheck = 11;

inline constexpr uint32_t kServiceMedia = 41;
inline constexpr uint32_t kMediaCheck = 1;
inline constexpr uint32_t kMediaAddFile = 2;
inline constexpr uint32_t kMediaAddFromPath = 3;
inline constexpr uint32_t kMediaTrashFiles = 4;
inline constexpr uint32_t kMediaEmptyTrash = 5;
inline constexpr uint32_t kMediaRestoreTrash = 6;

inline constexpr uint32_t kServiceTags = 45;
inline constexpr uint32_t kTagsClearUnused = 0;
inline constexpr uint32_t kTagsAll = 1;
inline constexpr uint32_t kTagsSetCollapsed = 3;
inline constexpr uint32_t kTagsTagTree = 4;
inline constexpr uint32_t kTagsReparent = 5;
inline constexpr uint32_t kTagsRename = 6;
inline constexpr uint32_t kTagsAddNote = 7;
inline constexpr uint32_t kTagsRemoveNote = 8;
inline constexpr uint32_t kTagsFindAndReplace = 9;
inline constexpr uint32_t kTagsCompleteTag = 10;

inline constexpr uint32_t kServiceStats = 43;
inline constexpr uint32_t kStatsCardStats = 0;
inline constexpr uint32_t kStatsGetReviewLogs = 1;
inline constexpr uint32_t kStatsGraphs = 2;

inline constexpr uint32_t kServiceConfig = 9;
inline constexpr uint32_t kConfigGetConfigJson = 0;
inline constexpr uint32_t kConfigSetConfigJson = 1;
inline constexpr uint32_t kConfigGetAllConfig = 4;

} // namespace ankiapi
