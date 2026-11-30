#pragma once

#include <cstdint>

// Mirrors backend/src/api.rs. Both sides are checked against
// anki-desktop/out/pylib/anki/_backend_generated.py by tests/tst_api_index.cpp;
// these numbers are wire protocol, not enum values from the .proto files.

namespace ankiapi {

inline constexpr uint32_t kServiceCollection = 3;
inline constexpr uint32_t kCollectionOpen = 0;
inline constexpr uint32_t kCollectionClose = 1;
inline constexpr uint32_t kCollectionLatestProgress = 4;
inline constexpr uint32_t kCollectionSetWantsAbort = 5;
inline constexpr uint32_t kCollectionGetUndoStatus = 7;
inline constexpr uint32_t kCollectionUndo = 8;
inline constexpr uint32_t kCollectionSetLoadBalancerEnabled = 14;

inline constexpr uint32_t kServiceImportExport = 39;
inline constexpr uint32_t kImportExportImportApkg = 2;
inline constexpr uint32_t kImportExportPresets = 3;
inline constexpr uint32_t kImportExportExportApkg = 4;

inline constexpr uint32_t kServiceSearch = 29;
inline constexpr uint32_t kSearchBuildSearchString = 0;
inline constexpr uint32_t kSearchCards = 1;
inline constexpr uint32_t kSearchNotes = 2;
inline constexpr uint32_t kSearchJoinSearchNodes = 3;
inline constexpr uint32_t kBrowserRowForId = 7;
inline constexpr uint32_t kSetActiveBrowserColumns = 8;

inline constexpr uint32_t kServiceDeckConfig = 11;
inline constexpr uint32_t kDeckConfigGetForUpdate = 6;
inline constexpr uint32_t kDeckConfigUpdate = 7;

inline constexpr uint32_t kServiceNotetypes = 23;
inline constexpr uint32_t kNotetypesGet = 6;
inline constexpr uint32_t kNotetypesGetNames = 8;

inline constexpr uint32_t kServiceDecks = 7;
inline constexpr uint32_t kDecksAdd = 1;
inline constexpr uint32_t kDecksGetNames = 13;
inline constexpr uint32_t kDecksRemove = 16;
inline constexpr uint32_t kDecksSetCurrent = 22;

inline constexpr uint32_t kServiceScheduler = 13;
inline constexpr uint32_t kSchedulerGetQueuedCards = 3;
inline constexpr uint32_t kSchedulerAnswerCard = 4;
inline constexpr uint32_t kSchedulerStudiedToday = 6;
inline constexpr uint32_t kSchedulerRestoreBuried = 12;
inline constexpr uint32_t kSchedulerBuryOrSuspend = 14;
inline constexpr uint32_t kSchedulerScheduleCardsAsNew = 17;
inline constexpr uint32_t kSchedulerScheduleCardsAsNewDefaults = 18;
inline constexpr uint32_t kSchedulerSetDueDate = 19;

inline constexpr uint32_t kServiceCards = 5;
inline constexpr uint32_t kCardsGet = 0;
inline constexpr uint32_t kCardsSetFlag = 4;

inline constexpr uint32_t kServiceCardRendering = 27;
inline constexpr uint32_t kCardRenderingAllTtsVoices = 1;
inline constexpr uint32_t kCardRenderingWriteTtsStream = 2;
inline constexpr uint32_t kCardRenderingExtractAvTags = 3;
inline constexpr uint32_t kCardRenderingRenderExistingCard = 6;

inline constexpr uint32_t kServiceNotes = 25;
inline constexpr uint32_t kNotesNewNote = 0;
inline constexpr uint32_t kNotesAdd = 1;
inline constexpr uint32_t kNotesDefaultsForAdding = 3;
inline constexpr uint32_t kNotesUpdateNotes = 5;
inline constexpr uint32_t kNotesGet = 6;
inline constexpr uint32_t kNotesRemoveNotes = 7;

inline constexpr uint32_t kServiceMedia = 41;
inline constexpr uint32_t kMediaAddFile = 2;

inline constexpr uint32_t kServiceTags = 45;
inline constexpr uint32_t kTagsAll = 1;
inline constexpr uint32_t kTagsAddNote = 7;
inline constexpr uint32_t kTagsRemoveNote = 8;

inline constexpr uint32_t kServiceStats = 43;
inline constexpr uint32_t kStatsCardStats = 0;
inline constexpr uint32_t kStatsGetReviewLogs = 1;
inline constexpr uint32_t kStatsGraphs = 2;

inline constexpr uint32_t kServiceConfig = 9;
inline constexpr uint32_t kConfigGetConfigJson = 0;
inline constexpr uint32_t kConfigSetConfigJson = 1;
inline constexpr uint32_t kConfigGetAllConfig = 4;

} // namespace ankiapi
