#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

struct DeckEntry
{
    qint64 id = 0;
    QString name;
};

/// B59 · anki.decks.Deck.Filtered.SearchTerm. order is the proto enum
/// (0 oldest reviewed, 1 random, 2/3 interval asc/desc, …, 6 due).
struct FilteredSearchTerm
{
    QString search;
    uint32_t limit = 0;
    int order = 0;
};

/// The editable fields of anki.decks.FilteredDeckForUpdate.
struct FilteredDeckUpdate
{
    QString name;
    QVector<FilteredSearchTerm> terms;
    bool reschedule = false;
};

namespace ankodec {

// anki.backend.BackendInit { repeated string preferred_langs = 1; }
QByteArray encodeBackendInit(const QStringList &langs);

// anki.collection.OpenCollectionRequest { string 1; string 2; string 3; }
QByteArray encodeOpenCollection(const QString &collectionPath, const QString &mediaDir, const QString &mediaDb);

// anki.collection.CloseCollectionRequest { bool downgrade_to_schema11 = 1; }
QByteArray encodeCloseCollection(bool downgradeToSchema11);

// anki.decks.GetDeckNamesRequest { bool skip_empty_default = 1; bool include_filtered = 2; }
QByteArray encodeGetDeckNames(bool includeFiltered);

// anki.decks.Deck { string name = 2; oneof kind { Normal normal = 6; } }
QByteArray encodeAddDeck(const QString &name);

// anki.decks.DeckNames { repeated DeckNameId entries = 1; }
// anki.decks.RemoveDecksRequest { repeated int64 deck_ids = 1; }
QByteArray encodeRemoveDecks(qint64 deckId);

// anki.decks.DeckId { int64 did = 1; } — also the request for get_deck and
// the scheduler's filtered-deck rebuild/empty calls.
QByteArray encodeDeckId(qint64 deckId);

// anki.decks.RenameDeckRequest { int64 deck_id = 1; string new_name = 2; }
QByteArray encodeRenameDeck(qint64 deckId, const QString &newName);

// anki.decks.ReparentDecksRequest { repeated int64 deck_ids = 1; int64 new_parent = 2; }
// new_parent 0 moves the decks to the top level.
QByteArray encodeReparentDecks(const QVector<qint64> &deckIds, qint64 newParent);

QVector<DeckEntry> decodeDeckNames(const QByteArray &reply, QString *error);

// anki.decks.Deck { oneof kind { Normal normal = 6; Filtered filtered = 7; } }
// Presence of field 7 is what marks a filtered deck; a normal deck must not be
// offered rebuild/empty actions.
bool decodeDeckIsFiltered(const QByteArray &reply, QString *error);

// anki.collection.OpChangesWithId { OpChanges changes = 1; int64 id = 2; }
qint64 decodeOpChangesWithId(const QByteArray &reply, QString *error);

// anki.decks.FilteredDeckForUpdate { int64 id = 1; string name = 2;
//   Deck.Filtered config = 3; bool allow_empty = 4; } — the request for
// add_or_update_filtered_deck. The template reply carries only id/config; the
// config body is reused verbatim so scheduler defaults survive.
QByteArray encodeFilteredDeckUpdate(const FilteredDeckUpdate &update,
                                    const QByteArray &templateConfigRaw);
bool decodeFilteredDeckTemplate(const QByteArray &reply, QByteArray *configRaw, QString *error);

} // namespace ankodec
