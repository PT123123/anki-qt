// Service and method indexes are part of the wire protocol: they come from the
// order of services/methods in proto/anki/*.proto, not from the proto package
// numbers. The authoritative list for this checkout is
// anki-desktop/out/pylib/anki/_backend_generated.py; anki-qt/tests must keep
// these constants in sync with it.

/// anki.collection.BackendCollectionService
pub const SVC_COLLECTION: u32 = 3;
pub const COL_OPEN: u32 = 0;
pub const COL_CLOSE: u32 = 1;
pub const COL_CREATE_BACKUP: u32 = 2;
pub const COL_AWAIT_BACKUP_COMPLETION: u32 = 3;
pub const COL_LATEST_PROGRESS: u32 = 4;
pub const COL_SET_WANTS_ABORT: u32 = 5;
pub const COL_CHECK_DATABASE: u32 = 6;
pub const COL_GET_UNDO_STATUS: u32 = 7;
pub const COL_UNDO: u32 = 8;
pub const COL_SET_LOAD_BALANCER_ENABLED: u32 = 14;

/// anki.import_export.BackendImportExportService
pub const SVC_IMPORT_EXPORT: u32 = 39;
pub const IMPORT_EXPORT_IMPORT_APKG: u32 = 2;
pub const IMPORT_EXPORT_PRESETS: u32 = 3;
pub const IMPORT_EXPORT_EXPORT_APKG: u32 = 4;
pub const IMPORT_EXPORT_GET_CSV_METADATA: u32 = 5;
pub const IMPORT_EXPORT_IMPORT_CSV: u32 = 6;
pub const IMPORT_EXPORT_EXPORT_NOTE_CSV: u32 = 7;
pub const IMPORT_EXPORT_EXPORT_CARD_CSV: u32 = 8;
pub const IMPORT_EXPORT_IMPORT_JSON: u32 = 9;

/// anki.search.BackendSearchService
pub const SVC_SEARCH: u32 = 29;
pub const SEARCH_BUILD_SEARCH_STRING: u32 = 0;
pub const SEARCH_CARDS: u32 = 1;
pub const SEARCH_NOTES: u32 = 2;
pub const SEARCH_JOIN_SEARCH_NODES: u32 = 3;
pub const SEARCH_FIND_AND_REPLACE: u32 = 5;
pub const BROWSER_ROW_FOR_ID: u32 = 7;
pub const SET_ACTIVE_BROWSER_COLUMNS: u32 = 8;

/// anki.deckconfig.BackendDeckConfigService
pub const SVC_DECK_CONFIG: u32 = 11;
pub const DECK_CONFIG_GET_FOR_UPDATE: u32 = 6;
pub const DECK_CONFIG_UPDATE: u32 = 7;

/// anki.notetypes.BackendNotetypeService
pub const SVC_NOTETYPES: u32 = 23;
pub const NOTETYPES_ADD: u32 = 0;
pub const NOTETYPES_UPDATE: u32 = 1;
pub const NOTETYPES_ADD_LEGACY: u32 = 2;
pub const NOTETYPES_GET_STOCK_LEGACY: u32 = 5;
pub const NOTETYPES_GET: u32 = 6;
pub const NOTETYPES_GET_NAMES: u32 = 8;
pub const NOTETYPES_GET_NAMES_AND_COUNTS: u32 = 9;
pub const NOTETYPES_REMOVE: u32 = 11;
pub const NOTETYPES_GET_CHANGE_INFO: u32 = 14;
pub const NOTETYPES_CHANGE: u32 = 15;
pub const NOTETYPES_RESTORE_STOCK: u32 = 17;

/// anki.image_occlusion.BackendImageOcclusionService
pub const SVC_IMAGE_OCCLUSION: u32 = 37;
pub const IO_GET_NOTE: u32 = 1;
pub const IO_ADD_NOTE: u32 = 4;
pub const IO_UPDATE_NOTE: u32 = 5;

/// anki.decks.BackendDeckService
pub const SVC_DECKS: u32 = 7;
pub const DECKS_ADD: u32 = 1;
pub const DECKS_GET_DECK: u32 = 8;
pub const DECKS_GET_NAMES: u32 = 13;
pub const DECKS_REMOVE: u32 = 16;
pub const DECKS_REPARENT: u32 = 17;
pub const DECKS_RENAME: u32 = 18;
pub const DECKS_GET_OR_CREATE_FILTERED: u32 = 19;
pub const DECKS_ADD_OR_UPDATE_FILTERED: u32 = 20;
pub const DECKS_SET_CURRENT: u32 = 22;

/// anki.scheduler.BackendSchedulerService
pub const SVC_SCHEDULER: u32 = 13;
pub const SCHED_GET_QUEUED_CARDS: u32 = 3;
pub const SCHED_ANSWER_CARD: u32 = 4;
pub const SCHED_STUDIED_TODAY: u32 = 6;
pub const SCHED_RESTORE_BURIED: u32 = 12;
pub const SCHED_UNBURY_DECK: u32 = 13;
pub const SCHED_BURY_OR_SUSPEND: u32 = 14;
pub const SCHED_EMPTY_FILTERED: u32 = 15;
pub const SCHED_REBUILD_FILTERED: u32 = 16;
pub const SCHED_SCHEDULE_CARDS_AS_NEW: u32 = 17;
pub const SCHED_SCHEDULE_CARDS_AS_NEW_DEFAULTS: u32 = 18;
pub const SCHED_SET_DUE_DATE: u32 = 19;
pub const SCHED_GRADE_NOW: u32 = 20;
pub const SCHED_SORT_CARDS: u32 = 21;
pub const SCHED_CUSTOM_STUDY: u32 = 27;
pub const SCHED_CUSTOM_STUDY_DEFAULTS: u32 = 28;
pub const SCHED_REPOSITION_DEFAULTS: u32 = 29;
pub const SCHED_COMPUTE_FSRS_PARAMS: u32 = 30;
pub const SCHED_SIMULATE_FSRS_REVIEW: u32 = 33;
pub const SCHED_SIMULATE_FSRS_WORKLOAD: u32 = 34;

/// anki.cards.BackendCardsService
pub const SVC_CARDS: u32 = 5;
pub const CARDS_GET: u32 = 0;
pub const CARDS_REMOVE: u32 = 2;
pub const CARDS_SET_DECK: u32 = 3;
pub const CARDS_SET_FLAG: u32 = 4;

/// anki.card_rendering.BackendCardRenderingService
pub const SVC_CARD_RENDERING: u32 = 27;
pub const CARD_RENDERING_ALL_TTS_VOICES: u32 = 1;
pub const CARD_RENDERING_WRITE_TTS_STREAM: u32 = 2;
pub const CARD_RENDERING_EXTRACT_AV_TAGS: u32 = 3;
pub const CARD_RENDERING_GET_EMPTY_CARDS: u32 = 5;
pub const CARD_RENDERING_RENDER_EXISTING: u32 = 6;
pub const CARD_RENDERING_COMPARE_ANSWER: u32 = 15;
pub const CARD_RENDERING_EXTRACT_CLOZE_FOR_TYPING: u32 = 16;

/// anki.notes.BackendNotesService
pub const SVC_NOTES: u32 = 25;
pub const NOTES_NEW_NOTE: u32 = 0;
pub const NOTES_ADD: u32 = 1;
pub const NOTES_DEFAULTS_FOR_ADDING: u32 = 3;
pub const NOTES_UPDATE_NOTES: u32 = 5;
pub const NOTES_GET: u32 = 6;

/// anki.media.BackendMediaService
pub const SVC_MEDIA: u32 = 41;
pub const MEDIA_CHECK: u32 = 1;
pub const MEDIA_ADD_FILE: u32 = 2;
pub const MEDIA_ADD_FROM_PATH: u32 = 3;
pub const MEDIA_TRASH_FILES: u32 = 4;
pub const MEDIA_EMPTY_TRASH: u32 = 5;
pub const MEDIA_RESTORE_TRASH: u32 = 6;

/// anki.notes field validation
pub const NOTES_FIELDS_CHECK: u32 = 11;

/// anki.tags tag completion
pub const TAGS_COMPLETE_TAG: u32 = 10;

/// anki.tags.BackendTagsService
pub const SVC_TAGS: u32 = 45;
pub const TAGS_CLEAR_UNUSED: u32 = 0;
pub const TAGS_ALL: u32 = 1;
pub const TAGS_SET_COLLAPSED: u32 = 3;
pub const TAGS_TAG_TREE: u32 = 4;
pub const TAGS_REPARENT: u32 = 5;
pub const TAGS_RENAME: u32 = 6;
pub const TAGS_ADD_NOTE: u32 = 7;
pub const TAGS_REMOVE_NOTE: u32 = 8;
pub const TAGS_FIND_AND_REPLACE: u32 = 9;

/// anki.stats.BackendStatsService
pub const SVC_STATS: u32 = 43;
pub const STATS_CARD_STATS: u32 = 0;
pub const STATS_GET_REVIEW_LOGS: u32 = 1;
pub const STATS_GRAPHS: u32 = 2;

/// anki.config.BackendConfigService
pub const SVC_CONFIG: u32 = 9;
pub const CONFIG_GET_CONFIG_JSON: u32 = 0;
pub const CONFIG_SET_CONFIG_JSON: u32 = 1;
pub const CONFIG_GET_ALL_CONFIG: u32 = 4;
