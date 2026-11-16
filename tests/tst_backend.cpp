#include <QtTest>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

#include "anki_backend.h"

// Drives the real anki_cxx.dll: fresh collection -> add deck -> read it back,
// then reopen and read it again. Fails loudly when the DLL is missing rather
// than skipping, so a green run always means the bridge actually loaded.
namespace {

const char *kProbeDeck = "Qt\xe5\xa3\xb3\xe6\x8e\xa2\xe9\x92\x88"; // Qt壳探针

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    if (!fromEnv.isEmpty()) {
        return fromEnv;
    }
    return QStringLiteral(ANKI_CXX_DLL_DEFAULT);
}

QString collectionDir()
{
    QString dir = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (dir.isEmpty()) {
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-test-collection");
    }
    QDir parent(QFileInfo(dir).absolutePath());
    if (parent.exists(dir)) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

bool containsDeck(const QVector<DeckEntry> &decks, const QString &name, qint64 *id = nullptr)
{
    for (const auto &deck : decks) {
        if (deck.name == name) {
            if (id) {
                *id = deck.id;
            }
            return true;
        }
    }
    return false;
}

} // namespace

class TestBackend : public QObject
{
    Q_OBJECT

private slots:
    void bridgeRoundTripsADeck();
    void removeDeckRoundTrips();
    void schedulerAndRenderRoundTrip();
    void apkgExportImportRoundTrip();
    void browserSearchAndRows();
    void deckConfigRoundTrip();
    void notetypeNamesAndFields();
    void buryRoundTrip();
    void ttsSynthesizesWavThroughTheRealBackend();
};

void TestBackend::bridgeRoundTripsADeck()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    QVERIFY2(!backend.buildhash().isEmpty(), "anki_buildhash returned nothing");

    const QString buildhashFile = QStringLiteral(ANKI_DESKTOP_ROOT) + QStringLiteral("/out/buildhash");
    QFile file(buildhashFile);
    QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(QStringLiteral("cannot read %1").arg(buildhashFile)));
    const QString expectedHash = QString::fromUtf8(file.readAll()).trimmed();
    QCOMPARE(backend.buildhash(), expectedHash);

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const auto before = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList beforeNames;
    for (const auto &deck : before) {
        beforeNames << QStringLiteral("%1:%2").arg(deck.id).arg(deck.name);
    }
    qDebug() << "fresh collection decks:" << beforeNames;
    // The default deck's name follows BackendInit's preferred_langs, so this
    // asserts on presence rather than on the literal "Default".
    QVERIFY2(!before.isEmpty(), "a fresh collection should already carry the default deck");
    QVERIFY2(!containsDeck(before, probeName), "probe deck already present — the collection was not fresh");

    const qint64 id = backend.addDeck(probeName, &error);
    QVERIFY2(id > 0, qPrintable(error.isEmpty() ? QStringLiteral("addDeck returned %1").arg(id) : error));

    const auto after = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    qint64 listedId = 0;
    QVERIFY2(containsDeck(after, probeName, &listedId), qPrintable(QStringLiteral("%1 not listed after add").arg(probeName)));
    QCOMPARE(listedId, id);

    backend.shutdown();

    AnkiBackend reopened;
    QVERIFY2(reopened.load(dll, &error), qPrintable(error));
    QVERIFY2(reopened.start(dir + QStringLiteral("/collection.anki2"),
                             dir + QStringLiteral("/media"),
                             dir + QStringLiteral("/media.db"),
                             &error),
             qPrintable(error));
    const auto reread = reopened.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(containsDeck(reread, probeName), "deck did not survive close/reopen");
    reopened.shutdown();
}

void TestBackend::removeDeckRoundTrips()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const qint64 id = backend.addDeck(probeName, &error);
    QVERIFY2(id > 0, qPrintable(error.isEmpty() ? QStringLiteral("addDeck returned %1").arg(id) : error));

    const auto afterAdd = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(containsDeck(afterAdd, probeName), "deck missing right after add");

    QVERIFY2(backend.removeDeck(id, &error), qPrintable(error));

    const auto afterRemove = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!containsDeck(afterRemove, probeName), "deck still listed after remove");

    backend.shutdown();
}

// B13 · bury_or_suspend_cards with mode BURY: the card must leave today's
// queue entirely and come back as a new card after restore_buried_and_suspended_cards.
void TestBackend::buryRoundTrip()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const qint64 deckId = backend.addDeck(probeName, &error);
    QVERIFY2(deckId > 0, qPrintable(error.isEmpty() ? QStringLiteral("addDeck returned %1").arg(deckId) : error));
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("埋卡探针正面"), QStringLiteral("埋卡探针背面")},
                             &error) > 0,
             qPrintable(error));
    QVERIFY2(backend.setCurrentDeck(deckId, &error), qPrintable(error));

    const QueuedCards queued = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(queued.cards.size(), 1);
    const qint64 cardId = queued.cards.first().cardId;

    QVERIFY2(backend.buryCard(cardId, &error), qPrintable(error));
    const CardState buried = backend.cardState(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    // Measured against this build: the bury_or_suspend_cards service records
    // SchedBuried(-2), not the reviewer's UserBuried(-3); either way the card
    // is out of today's queue and restore brings it back.
    QCOMPARE(buried.queue, -2);

    const QueuedCards afterBury = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(afterBury.cards.size(), 0);

    QVERIFY2(backend.unsuspendCard(cardId, &error), qPrintable(error)); // restore_buried…
    const CardState restored = backend.cardState(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(restored.queue, 0); // new again

    backend.shutdown();
}

// Full study loop against the real DLL: new_note -> add_note -> set_current_deck
// -> get_queued_cards -> render_existing_card -> answer_card -> queue drains.
void TestBackend::schedulerAndRenderRoundTrip()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const qint64 deckId = backend.addDeck(probeName, &error);
    QVERIFY2(deckId > 0, qPrintable(error.isEmpty() ? QStringLiteral("addDeck returned %1").arg(deckId) : error));

    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));

    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("cppqt6 正面内容"), QStringLiteral("cppqt6 背面内容")},
                             &error) > 0,
             qPrintable(error));

    QVERIFY2(backend.setCurrentDeck(deckId, &error), qPrintable(error));

    const QueuedCards queued = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(queued.cards.size(), 1);
    const QueuedCardEntry card = queued.cards.first();
    QVERIFY2(card.cardId > 0, "queued card must carry its id");
    QVERIFY2(!card.states.isEmpty(), "queued card must carry SchedulingStates");
    QVERIFY2(queued.newCount >= 1, "the fresh note should be counted as new");

    const RenderedCard rendered = backend.renderExistingCard(card.cardId, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(rendered.questionHtml.contains(QStringLiteral("cppqt6 正面内容")),
             qPrintable(QStringLiteral("question html was: %1").arg(rendered.questionHtml)));
    QVERIFY2(rendered.answerHtml.contains(QStringLiteral("cppqt6 背面内容")),
             qPrintable(QStringLiteral("answer html was: %1").arg(rendered.answerHtml)));
    QVERIFY2(!rendered.css.isEmpty(), "the default notetype ships css");

    // The states body round-trips verbatim: extract the GOOD slot, label it,
    // answer the card with it, and the queue must drain (learning card is not
    // due again right away).
    QVERIFY2(!ankodec::schedulingStateSlot(card.states, 1).isEmpty(), "current state missing");
    const QByteArray goodState = ankodec::schedulingStateSlot(card.states, 4);
    QVERIFY2(!goodState.isEmpty(), "good state missing");
    qDebug() << "good interval label:" << ankodec::schedulingIntervalLabel(goodState);

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVERIFY2(backend.answerCard(card.cardId, card.states, 2, now, 5000, &error), qPrintable(error));

    // The schedule advanced New -> Learning. The card stays in the queue (its
    // 10-minute step falls inside the 20-minute learn-ahead window and the main
    // queue is empty), but it must no longer be a new card.
    const QueuedCards after = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(after.cards.size(), 1);
    QCOMPARE(after.cards.first().cardId, card.cardId);
    QCOMPARE(after.cards.first().queue, QueueLearning);
    QCOMPARE(after.newCount, 0u);

    // studied_today: backend-localized string, non-empty once something was
    // answered.
    const QString today = backend.studiedToday(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!today.isEmpty(), "studied_today should report the answered card");

    // Undo the answer: the card must return to the new queue.
    QVERIFY2(backend.undo(&error), qPrintable(error));
    const QString undoName = backend.undoStatus(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const QueuedCards undone = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(undone.cards.size(), 1);
    QCOMPARE(undone.cards.first().cardId, card.cardId);
    QCOMPARE(undone.cards.first().queue, QueueNew);
    QCOMPARE(undone.newCount, 1u);
    qDebug() << "studied_today:" << today << "| undo name after undo:" << undoName;

    // Flag and suspend round-trip on the same card.
    QVERIFY2(backend.setFlag(card.cardId, 1, &error), qPrintable(error));
    CardState state = backend.cardState(card.cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(state.flags, 1u);
    QVERIFY2(backend.suspendCard(card.cardId, &error), qPrintable(error));
    state = backend.cardState(card.cardId, &error);
    QCOMPARE(state.queue, qint32(-1));
    QVERIFY2(backend.unsuspendCard(card.cardId, &error), qPrintable(error));
    state = backend.cardState(card.cardId, &error);
    QVERIFY2(state.queue != -1, "card must not stay suspended");

    backend.shutdown();
}

// B10: build content -> export .apkg -> move to a fresh collection -> import ->
// read the card back out of the queue. Exercises the whole 39 service.
void TestBackend::apkgExportImportRoundTrip()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const qint64 deckId = backend.addDeck(probeName, &error);
    QVERIFY2(deckId > 0, qPrintable(error));
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("cppqt6 导出正面"), QStringLiteral("cppqt6 导出背面")},
                             &error) > 0,
             qPrintable(error));

    const QString apkgPath = QDir::tempPath() + QStringLiteral("/anki-qt-test-export.apkg");
    QFile::remove(apkgPath);
    const qint64 exported = backend.exportApkg(apkgPath, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(exported >= 1, qPrintable(QStringLiteral("expected >=1 exported note, got %1").arg(exported)));
    QVERIFY2(QFileInfo::exists(apkgPath), "apkg file was not written");
    // The progress cell keeps the last operation's text (it is not reset when
    // the job ends), so idle here still reports the finished export.
    qDebug() << "progress after export:" << backend.latestProgress(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    backend.shutdown();

    // Fresh, empty collection as the import target.
    const QString freshDir = collectionDir();
    QVERIFY2(backend.start(freshDir + QStringLiteral("/collection.anki2"),
                           freshDir + QStringLiteral("/media"),
                           freshDir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QByteArray options = backend.importApkgPresets(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const ImportLogCounts counts = backend.importApkg(apkgPath, options, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(counts.newNotes >= 1, qPrintable(QStringLiteral("import log: new=%1 updated=%2 dup=%3")
                                                  .arg(counts.newNotes)
                                                  .arg(counts.updated)
                                                  .arg(counts.duplicate)));

    // The imported deck's id may differ; find it by name and study it.
    const auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    qint64 importedDeckId = 0;
    QVERIFY2(containsDeck(decks, probeName, &importedDeckId), "imported deck missing");
    QVERIFY2(backend.setCurrentDeck(importedDeckId, &error), qPrintable(error));

    const QueuedCards queued = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(queued.cards.size(), 1);
    const RenderedCard rendered = backend.renderExistingCard(queued.cards.first().cardId, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(rendered.questionHtml.contains(QStringLiteral("cppqt6 导出正面")),
             qPrintable(QStringLiteral("imported card question was: %1").arg(rendered.questionHtml)));
    QVERIFY2(rendered.answerHtml.contains(QStringLiteral("cppqt6 导出背面")),
             qPrintable(QStringLiteral("imported card answer was: %1").arg(rendered.answerHtml)));

    QFile::remove(apkgPath);
    backend.shutdown();
}

// B6: columns -> search -> preformatted browser row with the note text and
// the deck name in the expected cells.
void TestBackend::browserSearchAndRows()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const qint64 deckId = backend.addDeck(probeName, &error);
    QVERIFY2(deckId > 0, qPrintable(error));
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("cppqt6 浏览正面"), QStringLiteral("cppqt6 浏览背面")},
                             &error) > 0,
             qPrintable(error));

    // browser_row_for_id rejects requests until the column set is installed.
    QVERIFY2(backend.setActiveBrowserColumns(
                 {QStringLiteral("noteFld"), QStringLiteral("template"),
                  QStringLiteral("cardDue"), QStringLiteral("deck")},
                 &error),
             qPrintable(error));

    for (const QString &query : {QStringLiteral("deck:*"), QStringLiteral("*"),
                                 QStringLiteral("浏览正面"), QStringLiteral("deck:Qt壳探针"),
                                 QStringLiteral("is:due")}) {
        QString probeError;
        const auto hits = backend.searchCards(query, &probeError);
        qDebug() << "search" << query << "->" << hits.size() << "err:" << probeError;
    }

    const QVector<qint64> ids = backend.searchCards(QStringLiteral("deck:*"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!ids.isEmpty(), "deck:* must find the probe card");
    qDebug() << "deck:* found" << ids.size() << "cards";

    const BrowserRowData row = backend.browserRowForId(ids.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(row.cells.size(), 4);
    QVERIFY2(row.cells.at(0).contains(QStringLiteral("浏览正面")),
             qPrintable(QStringLiteral("sort-field cell was: %1").arg(row.cells.at(0))));
    QVERIFY2(row.cells.at(3).contains(probeName),
             qPrintable(QStringLiteral("deck cell was: %1").arg(row.cells.at(3))));
    QCOMPARE(row.color, 0);

    // Text search over note fields finds the same card.
    const QVector<qint64> textHits = backend.searchCards(QStringLiteral("浏览正面"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(textHits.contains(ids.first()), "field text search must match the probe card");

    backend.shutdown();
}

// B9: read the deck's config, edit limits/steps, save, read back. Verifies the
// pass-through re-encode keeps the untouched config fields alive.
void TestBackend::deckConfigRoundTrip()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const qint64 deckId = backend.addDeck(probeName, &error);
    QVERIFY2(deckId > 0, qPrintable(error));

    const DeckConfigsForUpdateData before = backend.getDeckConfigsForUpdate(deckId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(before.deckName, probeName);
    const DeckConfigEntry *config = before.current();
    QVERIFY2(config != nullptr, "current deck must reference a config");
    QCOMPARE(config->newPerDay, 20u);   // anki default
    QCOMPARE(config->reviewsPerDay, 200u);
    QVERIFY2(config->learnSteps.size() >= 2, "default learning steps [1,10]");
    const float originalEase = config->initialEase;

    const QByteArray newConfig = ankodec::encodeEditedConfig(
        config->configRaw, 99, 123, {1.0f, 15.0f}, {10.0f}, originalEase);
    QVERIFY2(!newConfig.isEmpty(), "edited config must re-encode");
    const QByteArray wrapped = ankodec::wrapDeckConfig(config->raw, newConfig);
    QVERIFY2(!wrapped.isEmpty(), "wrapped config must re-encode");
    QVERIFY2(backend.updateDeckConfigs(deckId, wrapped, &error), qPrintable(error));

    const DeckConfigsForUpdateData after = backend.getDeckConfigsForUpdate(deckId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const DeckConfigEntry *afterConfig = after.current();
    QVERIFY2(afterConfig != nullptr, "config still attached after update");
    QCOMPARE(afterConfig->newPerDay, 99u);
    QCOMPARE(afterConfig->reviewsPerDay, 123u);
    QCOMPARE(afterConfig->learnSteps.size(), 2);
    QCOMPARE(afterConfig->learnSteps.at(1), 15.0f);
    QCOMPARE(afterConfig->relearnSteps.size(), 1);
    QCOMPARE(afterConfig->relearnSteps.at(0), 10.0f);
    QCOMPARE(afterConfig->initialEase, originalEase);

    backend.shutdown();
}

// B5: notetype names and field names for the add-note dialog.
void TestBackend::notetypeNamesAndFields()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const auto names = backend.notetypeNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!names.isEmpty(), "fresh collection must carry at least one notetype");
    qint64 basicId = 0;
    QStringList nameList;
    for (const auto &notetype : names) {
        nameList << notetype.name;
        if (basicId == 0) {
            basicId = notetype.id;
        }
    }
    qDebug() << "notetypes:" << nameList;

    const QStringList fields = backend.notetypeFieldNames(basicId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(fields.size() >= 2, qPrintable(QStringLiteral("expected >=2 fields, got %1").arg(fields.size())));
    QVERIFY2(!fields.first().isEmpty(), "field names must be non-empty");
    qDebug() << "fields of first notetype:" << fields;

    backend.shutdown();
}

// The reviewer's TTS leg goes through the real backend: voice enumeration, then
// synthesis to a WAV file. Skips only when the machine really has no voices, so
// a green run on a normal Windows box means WinRT speech actually produced audio.
void TestBackend::ttsSynthesizesWavThroughTheRealBackend()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QVector<TtsVoice> voices = backend.allTtsVoices(false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!voices.isEmpty(), "this machine reports no TTS voices");
    for (const TtsVoice &voice : voices) {
        qDebug() << "tts voice:" << voice.id << voice.name << voice.language << voice.available;
    }

    const TtsVoice *chosen = nullptr;
    for (const TtsVoice &voice : voices) {
        if (voice.available && voice.language.startsWith(QStringLiteral("zh"), Qt::CaseInsensitive)) {
            chosen = &voice;
            break;
        }
    }
    if (chosen == nullptr && voices.first().available) {
        chosen = &voices.first();
    }
    QVERIFY2(chosen != nullptr, "every reported voice is unavailable");

    const QString wav = dir + QStringLiteral("/tts-probe.wav");
    QFile::remove(wav);
    QVERIFY2(backend.writeTtsStream(wav, chosen->id, 1.0f,
                                    QString::fromUtf8("发音测试"), &error), qPrintable(error));

    const QFileInfo info(wav);
    QVERIFY2(info.isFile(), qPrintable(QStringLiteral("no wav at %1").arg(wav)));
    QVERIFY2(info.size() > 44, qPrintable(QStringLiteral("wav is empty, size=%1").arg(info.size())));

    QFile file(wav);
    QVERIFY2(file.open(QIODevice::ReadOnly), "synthesized wav must be readable");
    const QByteArray head = file.read(12);
    QCOMPARE(head.left(4), QByteArrayLiteral("RIFF"));
    QCOMPARE(head.mid(8, 4), QByteArrayLiteral("WAVE"));
    qDebug() << "tts wav bytes:" << info.size() << "voice:" << chosen->id;

    backend.shutdown();
}

QTEST_GUILESS_MAIN(TestBackend)
#include "tst_backend.moc"
