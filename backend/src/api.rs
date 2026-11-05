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
