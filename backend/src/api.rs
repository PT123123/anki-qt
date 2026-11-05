// Service and method indexes are part of the wire protocol: they come from the
// order of services/methods in proto/anki/*.proto, not from the proto package
// numbers. The authoritative list for this checkout is
// anki-desktop/out/pylib/anki/_backend_generated.py; anki-qt/tests must keep
// these constants in sync with it.

/// anki.collection.BackendCollectionService
pub const SVC_COLLECTION: u32 = 3;
pub const COL_OPEN: u32 = 0;
pub const COL_CLOSE: u32 = 1;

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

/// anki.card_rendering.BackendCardRenderingService
pub const SVC_CARD_RENDERING: u32 = 27;
pub const CARD_RENDERING_RENDER_EXISTING: u32 = 6;

/// anki.notes.BackendNotesService
pub const SVC_NOTES: u32 = 25;
pub const NOTES_NEW_NOTE: u32 = 0;
pub const NOTES_ADD: u32 = 1;
pub const NOTES_DEFAULTS_FOR_ADDING: u32 = 3;
