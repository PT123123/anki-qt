#include <QtTest>

#include <QDir>
#include <QFileInfo>

#include "anki_backend.h"
#include "deck_codec.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B49 gate: deck management (rename / reparent / unbury / per-deck export) and
// filtered-deck classification. Wire codecs first, then the same operations
// against a real collection so the deck names and queue effects are proven end
// to end.

namespace {

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    return fromEnv.isEmpty() ? QStringLiteral(ANKI_CXX_DLL_DEFAULT) : fromEnv;
}

QString freshDir(const QString &name)
{
    QString base = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (base.isEmpty()) {
        base = QDir::tempPath() + QStringLiteral("/anki-qt-decks-collection");
    }
    const QString dir = base + QStringLiteral("/") + name;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

qint64 findNormalNotetype(AnkiBackend &backend, QStringList *fields, QString *error)
{
    const auto notetypes = backend.notetypeNames(error);
    for (const auto &nt : notetypes) {
        const QStringList candidate = backend.notetypeFieldNames(nt.id, error);
        if (!(*error).isEmpty() || candidate.isEmpty()) {
            (*error).clear();
            continue;
        }
        QStringList probe;
        for (int i = 0; i < candidate.size(); ++i) {
            probe << QStringLiteral("probe %1").arg(i);
        }
        probe[0] = QStringLiteral("probe-%1").arg(nt.id);
        if (backend.noteFieldsCheck(nt.id, probe, error) == 0) {
            *fields = candidate;
            return nt.id;
        }
        (*error).clear();
    }
    return 0;
}

bool hasDeckName(const QVector<DeckEntry> &decks, const QString &name)
{
    for (const auto &deck : decks) {
        if (deck.name == name) {
            return true;
        }
    }
    return false;
}

qint64 deckIdByName(const QVector<DeckEntry> &decks, const QString &name)
{
    for (const auto &deck : decks) {
        if (deck.name == name) {
            return deck.id;
        }
    }
    return 0;
}

} // namespace

class TestDecks : public QObject
{
    Q_OBJECT

private slots:
    void codecsEncodeDeckRequests();
    void codecDecodesFilteredDeckKind();
    void backendDeckManagementRoundTrip();
};

void TestDecks::codecsEncodeDeckRequests()
{
    const QByteArray rename = ankodec::encodeRenameDeck(42, QStringLiteral("Renamed"));
    ankiwire::Reader renameReader(rename);
    qint64 id = 0;
    QString name;
    while (!renameReader.atEnd()) {
        const auto tag = renameReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(renameReader.error()));
        if (tag->first == 1 && tag->second == 0) {
            const auto value = renameReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(renameReader.error()));
            id = static_cast<qint64>(*value);
        } else if (tag->first == 2 && tag->second == 2) {
            const auto value = renameReader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(renameReader.error()));
            name = QString::fromUtf8(*value);
        } else {
            QVERIFY2(renameReader.skip(tag->second), qPrintable(renameReader.error()));
        }
    }
    QCOMPARE(id, qint64(42));
    QCOMPARE(name, QStringLiteral("Renamed"));

    const QByteArray reparent =
        ankodec::encodeReparentDecks({3, 9}, 0);
    ankiwire::Reader reparentReader(reparent);
    QVector<qint64> ids;
    qint64 parent = -1;
    while (!reparentReader.atEnd()) {
        const auto tag = reparentReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(reparentReader.error()));
        if (tag->first == 1 && tag->second == 0) {
            const auto value = reparentReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reparentReader.error()));
            ids.push_back(static_cast<qint64>(*value));
        } else if (tag->first == 2 && tag->second == 0) {
            const auto value = reparentReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reparentReader.error()));
            parent = static_cast<qint64>(*value);
        } else {
            QVERIFY2(reparentReader.skip(tag->second), qPrintable(reparentReader.error()));
        }
    }
    QCOMPARE(ids, QVector<qint64>({3, 9}));
    // new_parent 0 is the proto3 default and is elided; the backend reads it
    // as "move to the top level".
    QCOMPARE(parent, qint64(-1));

    const QByteArray unbury = ankodec::encodeUnburyDeckRequest(17, 0);
    ankiwire::Reader unburyReader(unbury);
    qint64 unburyDeck = 0;
    qint64 mode = -1;
    while (!unburyReader.atEnd()) {
        const auto tag = unburyReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(unburyReader.error()));
        if (tag->first == 1 && tag->second == 0) {
            const auto value = unburyReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(unburyReader.error()));
            unburyDeck = static_cast<qint64>(*value);
        } else if (tag->first == 2 && tag->second == 0) {
            const auto value = unburyReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(unburyReader.error()));
            mode = static_cast<qint64>(*value);
        } else {
            QVERIFY2(unburyReader.skip(tag->second), qPrintable(unburyReader.error()));
        }
    }
    QCOMPARE(unburyDeck, qint64(17));
    QCOMPARE(mode, qint64(-1));

    const QByteArray deckId = ankodec::encodeDeckId(5);
    ankiwire::Reader deckReader(deckId);
    qint64 did = 0;
    while (!deckReader.atEnd()) {
        const auto tag = deckReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(deckReader.error()));
        if (tag->first == 1 && tag->second == 0) {
            const auto value = deckReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(deckReader.error()));
            did = static_cast<qint64>(*value);
        } else {
            QVERIFY2(deckReader.skip(tag->second), qPrintable(deckReader.error()));
        }
    }
    QCOMPARE(did, qint64(5));
}

void TestDecks::codecDecodesFilteredDeckKind()
{
    QByteArray filteredBody;
    ankiwire::appendString(filteredBody, 1, QStringLiteral("deck:*"));
    QByteArray filtered;
    ankiwire::appendMessage(filtered, 7, filteredBody);

    QString error;
    QVERIFY(ankodec::decodeDeckIsFiltered(filtered, &error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QByteArray normalBody;
    ankiwire::appendInt64(normalBody, 1, 1);
    QByteArray normal;
    ankiwire::appendString(normal, 2, QStringLiteral("Default"));
    ankiwire::appendMessage(normal, 6, normalBody);
    QVERIFY(!ankodec::decodeDeckIsFiltered(normal, &error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    // A truncated filtered submessage must surface as an error, not as "false".
    QByteArray broken;
    ankiwire::appendTag(broken, 7, 2);
    ankiwire::appendVarint(broken, 5);
    broken.append("ab");
    QVERIFY(!ankodec::decodeDeckIsFiltered(broken, &error));
    QVERIFY(!error.isEmpty());
}

void TestDecks::backendDeckManagementRoundTrip()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    const QString dir = freshDir(QStringLiteral("collection"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    QStringList fields;
    const qint64 notetypeId = findNormalNotetype(backend, &fields, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(notetypeId > 0, "no non-cloze note type in the fresh collection");

    auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!decks.isEmpty(), "fresh collection has no deck");
    const qint64 defaultDeck = decks.first().id;

    // The normal default deck must not be classified as filtered.
    QVERIFY(!backend.deckIsFiltered(defaultDeck, &error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    // rename
    const qint64 original = backend.addDeck(QStringLiteral("B49 Original"), &error);
    QVERIFY2(original > 0, qPrintable(error));
    QVERIFY2(backend.renameDeck(original, QStringLiteral("B49 Renamed"), &error),
             qPrintable(error));
    decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(hasDeckName(decks, QStringLiteral("B49 Renamed")), "renamed deck not listed");
    QVERIFY2(!hasDeckName(decks, QStringLiteral("B49 Original")), "old deck name survived");
    const qint64 renamedId = deckIdByName(decks, QStringLiteral("B49 Renamed"));
    QVERIFY(renamedId > 0);

    // reparent under the renamed deck, then back to the top level
    const qint64 child = backend.addDeck(QStringLiteral("B49 Child"), &error);
    QVERIFY2(child > 0, qPrintable(error));
    QVERIFY2(backend.reparentDecks({child}, renamedId, &error) == 1, qPrintable(error));
    decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(hasDeckName(decks, QStringLiteral("B49 Renamed::B49 Child")),
             qPrintable(QStringLiteral("decks: %1").arg([&decks] {
                 QStringList names;
                 for (const auto &deck : decks) names << deck.name;
                 return names.join(QStringLiteral(", "));
             }())));
    const qint64 nestedChild = deckIdByName(decks, QStringLiteral("B49 Renamed::B49 Child"));
    QVERIFY(nestedChild > 0);
    QVERIFY2(backend.reparentDecks({nestedChild}, 0, &error) == 1, qPrintable(error));
    decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(hasDeckName(decks, QStringLiteral("B49 Child")), "deck did not return to top level");

    // Add a card, bury it, then unbury the whole deck and watch the queue.
    QStringList values;
    for (int i = 0; i < fields.size(); ++i) {
        values << QStringLiteral("deck field %1").arg(i);
    }
    values[0] = QStringLiteral("B49 queue marker");
    const qint64 noteId = backend.addNote(notetypeId, defaultDeck, values, &error);
    QVERIFY2(noteId > 0, qPrintable(error));
    QVERIFY2(backend.setCurrentDeck(defaultDeck, &error), qPrintable(error));

    QueuedCards queued = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(queued.newCount, 1u);

    const QVector<qint64> cards = backend.searchCards(QStringLiteral(""), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!cards.isEmpty(), "the new note produced no card");
    QVERIFY2(backend.buryCards({cards.first()}, &error), qPrintable(error));
    queued = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(queued.newCount, 0u);

    QVERIFY2(backend.unburyDeck(defaultDeck, &error), qPrintable(error));
    queued = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(queued.newCount, 1u);

    // Export just the default deck (it owns the note).
    const QString outPath = dir + QStringLiteral("/deck-export.apkg");
    const qint64 exported = backend.exportDeckApkg(outPath, defaultDeck, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(exported >= 1, "per-deck export reported no notes");
    const QFileInfo exportedInfo(outPath);
    QVERIFY2(exportedInfo.exists(), "per-deck export wrote no file");
    QVERIFY2(exportedInfo.size() > 0, "per-deck export produced an empty file");

    backend.shutdown();
}

QTEST_MAIN(TestDecks)
#include "tst_decks.moc"
