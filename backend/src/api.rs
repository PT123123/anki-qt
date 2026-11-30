// Service and method indexes are part of the wire protocol: they come from the
// order of services/methods in proto/anki/*.proto, not from the proto package
// numbers. The authoritative list for this checkout is
// anki-desktop/out/pylib/anki/_backend_generated.py; anki-qt/tests must keep
// these constants in sync with it.

/// anki.collection.BackendCollectionService
pub const SVC_COLLECTION: u32 = 3;
pub const COL_OPEN: u32 = 0;
pub const COL_CLOSE: u32 = 1;
pub const COL_LATEST_PROGRESS: u32 = 4;
pub const COL_SET_WANTS_ABORT: u32 = 5;
pub const COL_GET_UNDO_STATUS: u32 = 7;
pub const COL_UNDO: u32 = 8;
pub const COL_SET_LOAD_BALANCER_ENABLED: u32 = 14;

/// anki.import_export.BackendImportExportService
pub const SVC_IMPORT_EXPORT: u32 = 39;
pub const IMPORT_EXPORT_IMPORT_APKG: u32 = 2;
pub const IMPORT_EXPORT_PRESETS: u32 = 3;
pub const IMPORT_EXPORT_EXPORT_APKG: u32 = 4;

/// anki.search.BackendSearchService
pub const SVC_SEARCH: u32 = 29;
pub const SEARCH_BUILD_SEARCH_STRING: u32 = 0;
pub const SEARCH_CARDS: u32 = 1;
pub const SEARCH_NOTES: u32 = 2;
pub const SEARCH_JOIN_SEARCH_NODES: u32 = 3;
pub const BROWSER_ROW_FOR_ID: u32 = 7;
pub const SET_ACTIVE_BROWSER_COLUMNS: u32 = 8;

/// anki.deckconfig.BackendDeckConfigService
pub const SVC_DECK_CONFIG: u32 = 11;
pub const DECK_CONFIG_GET_FOR_UPDATE: u32 = 6;
pub const DECK_CONFIG_UPDATE: u32 = 7;

/// anki.notetypes.BackendNotetypeService
pub const SVC_NOTETYPES: u32 = 23;
pub const NOTETYPES_GET: u32 = 6;
pub const NOTETYPES_GET_NAMES: u32 = 8;

/// anki.decks.BackendDeckService
pub const SVC_DECKS: u32 = 7;
pub const DECKS_ADD: u32 = 1;
pub const DECKS_GET_NAMES: u32 = 13;
pub const DECKS_REMOVE: u32 = 16;
pub const DECKS_SET_CURRENT: u32 = 22;

/// anki.scheduler.BackendSchedulerService
pub const SVC_SCHEDULER: u32 = 13;
pub const SCHED_GET_QUEUED_CARDS: u32 = 3;
pub const SCHED_ANSWER_CARD: u32 = 4;
pub const SCHED_STUDIED_TODAY: u32 = 6;
pub const SCHED_RESTORE_BURIED: u32 = 12;
pub const SCHED_BURY_OR_SUSPEND: u32 = 14;
pub const SCHED_SET_DUE_DATE: u32 = 19;

/// anki.cards.BackendCardsService
pub const SVC_CARDS: u32 = 5;
pub const CARDS_GET: u32 = 0;
pub const CARDS_SET_FLAG: u32 = 4;

/// anki.card_rendering.BackendCardRenderingService
pub const SVC_CARD_RENDERING: u32 = 27;
pub const CARD_RENDERING_ALL_TTS_VOICES: u32 = 1;
pub const CARD_RENDERING_WRITE_TTS_STREAM: u32 = 2;
pub const CARD_RENDERING_EXTRACT_AV_TAGS: u32 = 3;
pub const CARD_RENDERING_RENDER_EXISTING: u32 = 6;

/// anki.notes.BackendNotesService
pub const SVC_NOTES: u32 = 25;
pub const NOTES_NEW_NOTE: u32 = 0;
pub const NOTES_ADD: u32 = 1;
pub const NOTES_DEFAULTS_FOR_ADDING: u32 = 3;
pub const NOTES_UPDATE_NOTES: u32 = 5;
pub const NOTES_GET: u32 = 6;

/// anki.media.BackendMediaService
pub const SVC_MEDIA: u32 = 41;
pub const MEDIA_ADD_FILE: u32 = 2;

/// anki.tags.BackendTagsService
pub const SVC_TAGS: u32 = 45;
pub const TAGS_ALL: u32 = 1;
pub const TAGS_ADD_NOTE: u32 = 7;
pub const TAGS_REMOVE_NOTE: u32 = 8;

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
