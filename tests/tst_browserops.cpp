#include <QtTest>

#include <QDir>
#include <QFileInfo>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B51 gate: the browser's card-level batch actions — set flag, move to deck,
// reposition new cards and grade now — proven first on the wire, then against a
// real collection so the card actually changes.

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
        base = QDir::tempPath() + QStringLiteral("/anki-qt-browserops-collection");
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

} // namespace

class TestBrowserOps : public QObject
{
    Q_OBJECT

private slots:
    void codecsEncodeBatchCardRequests();
    void codecDecodesRepositionDefaults();
    void backendBatchCardActionsRoundTrip();
};

void TestBrowserOps::codecsEncodeBatchCardRequests()
{
    const QByteArray setDeck = ankodec::encodeSetDeckRequest({4, 8}, 77);
    ankiwire::Reader deckReader(setDeck);
    QVector<qint64> deckIds;
    qint64 target = 0;
    while (!deckReader.atEnd()) {
        const auto tag = deckReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(deckReader.error()));
        if (tag->first == 1 && tag->second == 0) {
            const auto value = deckReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(deckReader.error()));
            deckIds.push_back(static_cast<qint64>(*value));
        } else if (tag->first == 2 && tag->second == 0) {
            const auto value = deckReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(deckReader.error()));
            target = static_cast<qint64>(*value);
        } else {
            QVERIFY2(deckReader.skip(tag->second), qPrintable(deckReader.error()));
        }
    }
    QCOMPARE(deckIds, QVector<qint64>({4, 8}));
    QCOMPARE(target, qint64(77));

    const QByteArray setFlag = ankodec::encodeSetFlagList({9}, 5);
    ankiwire::Reader flagReader(setFlag);
    qint64 flag = -1;
    while (!flagReader.atEnd()) {
        const auto tag = flagReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(flagReader.error()));
        if (tag->first == 2 && tag->second == 0) {
            const auto value = flagReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(flagReader.error()));
            flag = static_cast<qint64>(*value);
        } else {
            QVERIFY2(flagReader.skip(tag->second), qPrintable(flagReader.error()));
        }
    }
    QCOMPARE(flag, qint64(5));

    // Flag 0 means "clear" and is the proto3 default, so it stays off the wire.
    const QByteArray clearFlag = ankodec::encodeSetFlagList({9}, 0);
    ankiwire::Reader clearReader(clearFlag);
    while (!clearReader.atEnd()) {
        const auto tag = clearReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(clearReader.error()));
        QVERIFY2(tag->first != 2, "zero flag should be elided");
        QVERIFY2(clearReader.skip(tag->second), qPrintable(clearReader.error()));
    }

    const QByteArray grade = ankodec::encodeGradeNowRequest({3, 4}, 3);
    ankiwire::Reader gradeReader(grade);
    qint64 rating = 0;
    while (!gradeReader.atEnd()) {
        const auto tag = gradeReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(gradeReader.error()));
        if (tag->first == 2 && tag->second == 0) {
            const auto value = gradeReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(gradeReader.error()));
            rating = static_cast<qint64>(*value);
        } else {
            QVERIFY2(gradeReader.skip(tag->second), qPrintable(gradeReader.error()));
        }
    }
    QCOMPARE(rating, qint64(3));

    const QByteArray sort = ankodec::encodeSortCardsRequest({6}, 1000, 2, true, false);
    ankiwire::Reader sortReader(sort);
    qint64 from = 0;
    qint64 step = 0;
    bool randomize = false;
    bool shift = false;
    while (!sortReader.atEnd()) {
        const auto tag = sortReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(sortReader.error()));
        if (tag->first == 2 && tag->second == 0) {
            const auto value = sortReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(sortReader.error()));
            from = static_cast<qint64>(*value);
        } else if (tag->first == 3 && tag->second == 0) {
            const auto value = sortReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(sortReader.error()));
            step = static_cast<qint64>(*value);
        } else if (tag->first == 4 && tag->second == 0) {
            const auto value = sortReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(sortReader.error()));
            randomize = *value != 0;
        } else if (tag->first == 5 && tag->second == 0) {
            const auto value = sortReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(sortReader.error()));
            shift = *value != 0;
        } else {
            QVERIFY2(sortReader.skip(tag->second), qPrintable(sortReader.error()));
        }
    }
    QCOMPARE(from, qint64(1000));
    QCOMPARE(step, qint64(2));
    QVERIFY(randomize);
    QVERIFY(!shift);
}

void TestBrowserOps::codecDecodesRepositionDefaults()
{
    QByteArray reply;
    ankiwire::appendBool(reply, 1, true);
    ankiwire::appendBool(reply, 2, true);
    QString error;
    const ankodec::RepositionDefaults defaults =
        ankodec::decodeRepositionDefaults(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(defaults.random);
    QVERIFY(defaults.shift);

    QByteArray broken;
    ankiwire::appendTag(broken, 1, 2);
    ankiwire::appendVarint(broken, 5);
    broken.append("ab");
    ankodec::decodeRepositionDefaults(broken, &error);
    QVERIFY(!error.isEmpty());
}

void TestBrowserOps::backendBatchCardActionsRoundTrip()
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
    const auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!decks.isEmpty(), "fresh collection has no deck");
    const qint64 defaultDeck = decks.first().id;

    QStringList values;
    for (int i = 0; i < fields.size(); ++i) {
        values << QStringLiteral("browser op field %1").arg(i);
    }
    values[0] = QStringLiteral("B51 browser op marker");
    const qint64 noteId = backend.addNote(notetypeId, defaultDeck, values, &error);
    QVERIFY2(noteId > 0, qPrintable(error));
    const QVector<qint64> cards = backend.searchCards(QStringLiteral(""), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!cards.isEmpty(), "the new note produced no card");
    const qint64 cardId = cards.first();

    CardFullData card = backend.cardFull(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(card.queue, 0); // new
    QCOMPARE(card.flags, 0u);
    const qint64 originalDeck = card.deckId;

    // batch flag set, then clear
    QVERIFY2(backend.setFlags({cardId}, 5, &error), qPrintable(error));
    card = backend.cardFull(cardId, &error);
    QCOMPARE(card.flags, 5u);
    QVERIFY2(backend.setFlags({cardId}, 0, &error), qPrintable(error));
    card = backend.cardFull(cardId, &error);
    QCOMPARE(card.flags, 0u);

    // move to another deck
    const qint64 otherDeck = backend.addDeck(QStringLiteral("B51 Target"), &error);
    QVERIFY2(otherDeck > 0, qPrintable(error));
    QVERIFY2(backend.setCardDeck({cardId}, otherDeck, &error) == 1, qPrintable(error));
    card = backend.cardFull(cardId, &error);
    QCOMPARE(card.deckId, otherDeck);

    // reposition the new card; due should become the requested starting position
    QVERIFY2(backend.sortCards({cardId}, 1000, 1, false, true, &error) == 1, qPrintable(error));
    card = backend.cardFull(cardId, &error);
    QCOMPARE(card.due, 1000);

    // grade now (GOOD) turns it into a non-new card with at least one rep
    QVERIFY2(backend.gradeNow({cardId}, 3, &error), qPrintable(error));
    card = backend.cardFull(cardId, &error);
    QVERIFY2(card.queue != 0 || card.reps >= 1, "grade_now left the card new");

    // set an absolute due day on the now-review card
    QVERIFY2(backend.setDueDate({cardId}, QStringLiteral("5"), &error), qPrintable(error));

    // forget: schedule as new again
    QVERIFY2(backend.scheduleCardsAsNew({cardId}, &error), qPrintable(error));
    card = backend.cardFull(cardId, &error);
    QCOMPARE(card.queue, 0); // new again

    const ankodec::RepositionDefaults defaults = backend.repositionDefaults(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    Q_UNUSED(defaults);

    // restore the original deck so the helper's cleanup sees a stable shape
    QVERIFY2(backend.setCardDeck({cardId}, originalDeck, &error) == 1, qPrintable(error));

    backend.shutdown();
}

QTEST_MAIN(TestBrowserOps)
#include "tst_browserops.moc"
