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

QVector<DeckEntry> decodeDeckNames(const QByteArray &reply, QString *error);

// anki.collection.OpChangesWithId { OpChanges changes = 1; int64 id = 2; }
qint64 decodeOpChangesWithId(const QByteArray &reply, QString *error);

} // namespace ankodec
