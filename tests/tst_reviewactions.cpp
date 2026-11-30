#include <QtTest>

#include <QDir>
#include <QDateTime>
#include <QFileInfo>

#include "anki_backend.h"
#include "reviewactions.h"

// B32 · 复习器笔记级动作门。
//
// 这一层全部要过真实 anki_cxx.dll：标记走集合的 marked 标签，埋藏/挂起/恢复走
// bury_or_suspend_cards 的 note_ids 臂（13/14）和 restore_buried_and_suspended_cards
// （13/12）。所以这里建一次性集合，写一条真笔记，再去后端读回队列状态——
// 手写的 protobuf 必须让 rslib 真的把整条笔记的卡片埋起/挂起。
namespace {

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
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-reviewactions-collection");
    }
    // Only remove this test's own collection dir; deleting the parent would wipe
    // the whole build directory (out/build).
    QDir dirToClean(dir);
    if (dirToClean.exists()) {
        dirToClean.removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

bool openFresh(AnkiBackend &backend, QString &error)
{
    if (!backend.load(dllPath(), &error)) {
        return false;
    }
    const QString dir = collectionDir();
    return backend.start(dir + QStringLiteral("/collection.anki2"),
                         dir + QStringLiteral("/media"),
                         dir + QStringLiteral("/media.db"), &error);
}

// Adds one plain Basic note into its own deck and returns the note id, or 0.
qint64 addProbeNote(AnkiBackend &backend, QString &error, qint64 *outDeckId = nullptr)
{
    const qint64 deckId = backend.addDeck(QStringLiteral("B32 探针"), &error);
    if (deckId <= 0) {
        return 0;
    }
    if (outDeckId) {
        *outDeckId = deckId;
    }
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    if (notetypeId <= 0) {
        return 0;
    }
    return backend.addNote(notetypeId, deckId,
                           {QStringLiteral("笔记级动作正面"), QStringLiteral("笔记级动作背面")},
                           &error);
}

} // namespace

class TestReviewActions : public QObject
{
    Q_OBJECT

private slots:
    void markedTagMatchesOfficialAnki();
    void noteIsMarkedParsesTagsWithoutSubstringMatches();
    void togglingMarkWritesThroughTheCollection();
    void buryingNoteBuriesItsCards();
    void suspendingAndRestoringNoteTogglesAllCards();
    void invalidNoteIsAnErrorNotASilentNoOp();
    void resetsAnsweredCardToNew();
    void removingNoteDeletesItsCards();
};

void TestReviewActions::markedTagMatchesOfficialAnki()
{
    // 标签名改了，浏览器行色 / `marked` 搜索 / 其他客户端就认不出来。
    QCOMPARE(reviewactions::markedTag(), QStringLiteral("marked"));
}

void TestReviewActions::noteIsMarkedParsesTagsWithoutSubstringMatches()
{
    QVERIFY(!reviewactions::noteIsMarked({}));
    QVERIFY(reviewactions::noteIsMarked({QStringLiteral("marked")}));
    QVERIFY(reviewactions::noteIsMarked({QStringLiteral("foo"), QStringLiteral("Marked")}));
    // `unmarked` 或带空格的标签不能因为包含 marked 就被当成已标记。
    QVERIFY(!reviewactions::noteIsMarked({QStringLiteral("unmarked")}));
    QVERIFY(!reviewactions::noteIsMarked({QStringLiteral("marked twice")}));
}

void TestReviewActions::togglingMarkWritesThroughTheCollection()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(openFresh(backend, error), qPrintable(error));

    const qint64 noteId = addProbeNote(backend, error);
    QVERIFY2(noteId > 0, qPrintable(error));

    bool nowMarked = false;
    QVERIFY2(reviewactions::toggleNoteMarked(&backend, noteId, &nowMarked, &error), qPrintable(error));
    QCOMPARE(nowMarked, true);
    const NoteData marked = backend.note(noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(reviewactions::noteIsMarked(marked.tags));

    QVERIFY2(reviewactions::toggleNoteMarked(&backend, noteId, &nowMarked, &error), qPrintable(error));
    QCOMPARE(nowMarked, false);
    const NoteData cleared = backend.note(noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!reviewactions::noteIsMarked(cleared.tags));

    backend.shutdown();
}

void TestReviewActions::buryingNoteBuriesItsCards()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(openFresh(backend, error), qPrintable(error));

    const qint64 noteId = addProbeNote(backend, error);
    QVERIFY2(noteId > 0, qPrintable(error));
    const QVector<qint64> cardIds = reviewactions::noteCardIds(&backend, noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!cardIds.isEmpty());

    QVERIFY2(reviewactions::buryNote(&backend, noteId, &error), qPrintable(error));
    // The note arm buries the card. -2 = SchedBuried, so this is bury, not suspend
    // (-1). That distinction is the control: a wrong mode would land on -1.
    const CardState buried = backend.cardState(cardIds.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(buried.queue, -2);

    bool suspended = true;
    QVERIFY2(reviewactions::noteIsSuspended(&backend, noteId, &suspended, &error), qPrintable(error));
    QCOMPARE(suspended, false); // buried is not suspended

    QVERIFY2(reviewactions::unsuspendNote(&backend, noteId, &error), qPrintable(error));
    const CardState restored = backend.cardState(cardIds.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(restored.queue, 0); // new again

    backend.shutdown();
}

void TestReviewActions::suspendingAndRestoringNoteTogglesAllCards()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(openFresh(backend, error), qPrintable(error));

    const qint64 noteId = addProbeNote(backend, error);
    QVERIFY2(noteId > 0, qPrintable(error));
    const QVector<qint64> cardIds = reviewactions::noteCardIds(&backend, noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!cardIds.isEmpty());

    QVERIFY2(reviewactions::suspendNote(&backend, noteId, &error), qPrintable(error));
    bool suspended = false;
    QVERIFY2(reviewactions::noteIsSuspended(&backend, noteId, &suspended, &error), qPrintable(error));
    QCOMPARE(suspended, true);
    for (const qint64 cardId : cardIds) {
        const CardState state = backend.cardState(cardId, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(state.queue, -1);
    }

    QVERIFY2(reviewactions::unsuspendNote(&backend, noteId, &error), qPrintable(error));
    QVERIFY2(reviewactions::noteIsSuspended(&backend, noteId, &suspended, &error), qPrintable(error));
    QCOMPARE(suspended, false);
    const CardState restored = backend.cardState(cardIds.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(restored.queue, 0);

    backend.shutdown();
}

void TestReviewActions::invalidNoteIsAnErrorNotASilentNoOp()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(openFresh(backend, error), qPrintable(error));

    bool suspended = true;
    QVERIFY(!reviewactions::noteIsSuspended(&backend, 0, &suspended, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(suspended, false);

    bool nowMarked = true;
    QVERIFY(!reviewactions::toggleNoteMarked(&backend, 0, &nowMarked, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(nowMarked, true); // untouched on failure

    backend.shutdown();
}

void TestReviewActions::resetsAnsweredCardToNew()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(openFresh(backend, error), qPrintable(error));

    qint64 deckId = 0;
    const qint64 noteId = addProbeNote(backend, error, &deckId);
    QVERIFY2(noteId > 0, qPrintable(error));
    QVERIFY2(backend.setCurrentDeck(deckId, &error), qPrintable(error));
    const QVector<qint64> ids =
        backend.searchCards(QStringLiteral("nid:%1").arg(noteId), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(ids.size(), 1);
    const qint64 cardId = ids.first();

    // 先答一次，让它离开「新卡」队列。
    const QueuedCards queued = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!queued.cards.isEmpty());
    QCOMPARE(queued.cards.first().cardId, cardId);
    QVERIFY2(backend.answerCard(cardId, queued.cards.first().states, 2,
                                QDateTime::currentMSecsSinceEpoch(), 0, &error),
             qPrintable(error));
    const CardState answered = backend.cardState(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(answered.queue != 0); // 不再是新卡

    // B37：重置为新卡（scheduler 17/18），应回到 queue=0 并留下撤销记录。
    QVERIFY2(backend.scheduleCardsAsNew(QVector<qint64>{cardId}, &error), qPrintable(error));
    const CardState reset = backend.cardState(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(reset.queue, qint32(0));
    QVERIFY2(!backend.undoStatus(&error).isEmpty(), qPrintable(error));

    // 撤销能把「新卡」状态还回去，证明这是可撤销操作而不是旁路写库。
    QVERIFY2(backend.undo(&error), qPrintable(error));
    const CardState undone = backend.cardState(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(undone.queue != 0);

    backend.shutdown();
}

void TestReviewActions::removingNoteDeletesItsCards()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(openFresh(backend, error), qPrintable(error));

    const qint64 noteId = addProbeNote(backend, error);
    QVERIFY2(noteId > 0, qPrintable(error));
    const QString query = QStringLiteral("nid:%1").arg(noteId);
    const QVector<qint64> before = backend.searchCards(query, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(before.size(), 1);

    // B39：删除笔记连带删卡，且是官方可撤销操作。
    QVERIFY2(backend.removeNotes(QVector<qint64>{noteId}, &error), qPrintable(error));
    const QVector<qint64> gone = backend.searchCards(query, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(gone.isEmpty());
    QVERIFY2(!backend.undoStatus(&error).isEmpty(), qPrintable(error));

    QVERIFY2(backend.undo(&error), qPrintable(error));
    const QVector<qint64> restored = backend.searchCards(query, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(restored.size(), 1);

    backend.shutdown();
}

QTEST_GUILESS_MAIN(TestReviewActions)
#include "tst_reviewactions.moc"
