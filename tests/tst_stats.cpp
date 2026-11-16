#include <QtTest>

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QString>

#include "anki_backend.h"
#include "api.h"
#include "proto_wire.h"

// B12 · 统计窗口的数据层门。两半：
// ① 真实 anki_cxx.dll 往返——建库 → 写卡 → 答卡 → graphs()/card_stats()，断
//    today/reviews/revlog 的口径与 rslib 一致（learning 档计入 answer_count，
//    True Retention 不计新卡首答）；
// ② 手编 wire fixture——True Retention 与 fixed32/optional 字段在真实数据里拿
//    不到非零值（复习队列受真实时钟限制），用 fixtures 钉解码。

namespace {

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    if (!fromEnv.isEmpty()) {
        return fromEnv;
    }
    return QStringLiteral(ANKI_CXX_DLL_DEFAULT);
}

QString collectionDir(const QString &name)
{
    QString dir = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (dir.isEmpty()) {
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-stats-") + name;
    } else {
        dir += QStringLiteral("-") + name;
    }
    QDir parent(QFileInfo(dir).absolutePath());
    if (parent.exists(dir)) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

/// Opens the real dll on a fresh collection in `dir`.
void startBackend(AnkiBackend &backend, const QString &dir, QString *error)
{
    QVERIFY2(backend.load(dllPath(), error), qPrintable(*error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), error),
             qPrintable(*error));
}

using ankiwire::appendMessage;
using ankiwire::appendTag;
using ankiwire::appendVarint;

void appendFixed32(QByteArray &out, int field, float value)
{
    char bytes[4];
    memcpy(bytes, &value, 4);
    appendTag(out, field, 5);
    out.append(bytes, 4);
}

/// GraphsResponse with two day buckets, a non-zero retention table and the
/// scalar fields the codec consumes. Shape follows proto/anki/stats.proto.
QByteArray encodeGraphsFixture()
{
    QByteArray out;

    QByteArray today;
    appendTag(today, 1, 0); appendVarint(today, 3); // answer_count
    appendTag(today, 2, 0); appendVarint(today, 45000); // answer_millis
    appendTag(today, 3, 0); appendVarint(today, 2); // correct_count
    appendTag(today, 6, 0); appendVarint(today, 1); // learn_count
    appendTag(today, 7, 0); appendVarint(today, 2); // review_count
    appendMessage(out, 4, today);

    auto dayValue = [](int learn, int young, int mature) {
        QByteArray value;
        if (learn) { appendTag(value, 1, 0); appendVarint(value, learn); }
        if (young) { appendTag(value, 3, 0); appendVarint(value, young); }
        if (mature) { appendTag(value, 4, 0); appendVarint(value, mature); }
        return value;
    };
    auto mapEntry = [](qint64 key, const QByteArray &value) {
        QByteArray entry;
        appendTag(entry, 1, 0);
        appendVarint(entry, static_cast<quint64>(key)); // negative int32 sign-extends
        appendMessage(entry, 2, value);
        return entry;
    };
    QByteArray reviews;
    appendMessage(reviews, 1, mapEntry(-3, dayValue(2, 1, 0)));
    // prost omits a map key when it is 0, and day 0 (scheduling today) is
    // exactly the case — the entry then carries only field 2 (the value).
    QByteArray keyless;
    appendMessage(keyless, 2, dayValue(0, 0, 5));
    appendMessage(reviews, 1, keyless);
    appendMessage(out, 9, reviews);

    auto retentionCell = [](int youngPassed, int youngFailed, int maturePassed, int matureFailed) {
        QByteArray cell;
        appendTag(cell, 1, 0); appendVarint(cell, youngPassed);
        appendTag(cell, 2, 0); appendVarint(cell, youngFailed);
        appendTag(cell, 3, 0); appendVarint(cell, maturePassed);
        appendTag(cell, 4, 0); appendVarint(cell, matureFailed);
        return cell;
    };
    QByteArray retention;
    appendMessage(retention, 1, retentionCell(8, 2, 20, 1)); // today
    appendMessage(retention, 6, retentionCell(80, 20, 200, 10)); // all_time
    appendMessage(out, 15, retention);

    appendTag(out, 10, 0); appendVarint(out, 4); // rollover_hour
    appendTag(out, 13, 0); appendVarint(out, 1); // fsrs
    return out;
}

/// CardStatsResponse exercising the optional fields, fixed32 floats and the
/// memory-state submessage the card-info dialog renders.
QByteArray encodeCardStatsFixture()
{
    QByteArray out;

    QByteArray entry;
    appendTag(entry, 1, 0); appendVarint(entry, 1700000000000ull); // time millis
    appendTag(entry, 2, 0); appendVarint(entry, 1); // review_kind REVIEW
    appendTag(entry, 3, 0); appendVarint(entry, 3); // button_chosen good
    appendTag(entry, 4, 0); appendVarint(entry, 86400 * 10); // interval secs
    appendTag(entry, 5, 0); appendVarint(entry, 2350); // ease permill
    appendFixed32(entry, 6, 4.25f); // taken_secs
    appendTag(entry, 8, 0); appendVarint(entry, 86400 * 3); // last_interval secs
    appendMessage(out, 1, entry);

    appendTag(out, 2, 0); appendVarint(out, 1234); // card_id
    appendTag(out, 3, 0); appendVarint(out, 5678); // note_id
    ankiwire::appendString(out, 4, QStringLiteral("日语::探针")); // deck
    appendTag(out, 5, 0); appendVarint(out, 1700000000); // added secs
    appendTag(out, 6, 0); appendVarint(out, 1700000100); // first_review
    appendTag(out, 8, 0); appendVarint(out, 1700100000); // due_date
    appendTag(out, 9, 0); appendVarint(out, 7); // due_position
    appendTag(out, 10, 0); appendVarint(out, 12); // interval days
    appendTag(out, 11, 0); appendVarint(out, 2500); // ease permill
    appendTag(out, 12, 0); appendVarint(out, 7); // reviews
    appendTag(out, 13, 0); appendVarint(out, 1); // lapses
    appendFixed32(out, 14, 3.5f); // average_secs
    appendFixed32(out, 15, 21.0f); // total_secs

    QByteArray memory;
    appendFixed32(memory, 1, 4.5f); // stability
    appendFixed32(memory, 2, 5.25f); // difficulty
    appendMessage(out, 18, memory);

    appendFixed32(out, 19, 0.86f); // fsrs_retrievability
    return out;
}

} // namespace

class TestStats : public QObject
{
    Q_OBJECT

private slots:
    void graphsAndCardStatsRoundTrip();
    void emptyCollectionGraphsAreEmpty();
    void graphsFixtureDecodesRetentionAndBuckets();
    void cardStatsFixtureDecodesOptionalFloats();
};

void TestStats::graphsAndCardStatsRoundTrip()
{
    const QString probeDeck = QStringLiteral("统计探针");
    AnkiBackend backend;
    QString error;
    startBackend(backend, collectionDir(QStringLiteral("roundtrip")), &error);

    const qint64 deckId = backend.addDeck(probeDeck, &error);
    QVERIFY2(deckId > 0, qPrintable(error));
    QVERIFY2(backend.setCurrentDeck(deckId, &error), qPrintable(error));

    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    const QStringList fieldNames = backend.notetypeFieldNames(notetypeId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList fields;
    for (int i = 0; i < fieldNames.size(); ++i) {
        fields << (i == 0 ? QStringLiteral("统计探针正面") : QStringLiteral("占位"));
    }
    QVERIFY2(backend.addNote(notetypeId, deckId, fields, &error) > 0, qPrintable(error));

    const auto queued = backend.getQueuedCards(1, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(queued.cards.size(), 1);
    const auto card = queued.cards.first();

    QVERIFY2(backend.answerCard(card.cardId, card.states, 2, // GOOD
                                QDateTime::currentMSecsSinceEpoch(), 5000, &error),
             qPrintable(error));

    const auto graphs = backend.statsGraphs(QString(), 0, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(graphs.today.answerCount, 1u);
    QCOMPARE(graphs.today.correctCount, 1u);
    QCOMPARE(graphs.today.learnCount, 1u);
    QCOMPARE(graphs.today.reviewCount, 0u);
    QVERIFY(graphs.reviews.contains(0));
    QCOMPARE(graphs.reviews.value(0).total(), 1u);
    QCOMPARE(graphs.reviews.value(0).learn, 1u);
    // True Retention never counts a new card's first answer (retention.rs
    // requires kind Review or a previous interval ≥ 1 day).
    QCOMPARE(graphs.trueRetention.today.total(), 0u);

    // a deck-scoped search still finds it, an unknown deck finds nothing
    const auto scoped = backend.statsGraphs(QStringLiteral("deck:\"统计探针\""), 0, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(scoped.reviews.contains(0));
    const auto none = backend.statsGraphs(QStringLiteral("deck:无此牌组xyz"), 0, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(none.reviews.isEmpty());

    const auto stats = backend.cardStats(card.cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(stats.cardId, card.cardId);
    QCOMPARE(stats.reviews, 1u);
    QCOMPARE(stats.revlog.size(), 1);
    // revlog button_chosen follows the DB convention 1-4 (again=1…easy=4), so
    // the CardAnswer rating GOOD(2) lands as 3.
    QCOMPARE(stats.revlog.first().buttonChosen, 3u);
    QCOMPARE(stats.deck, probeDeck);
    QVERIFY(!stats.notetype.isEmpty());
    QVERIFY(stats.added > 0);
    QVERIFY(stats.firstReview.has_value());
    // the card is still in its first learning step, so the DB ease is 0 until
    // graduation; the ease decode itself is pinned by the fixture slot.
    QCOMPARE(stats.easePermill, 0u);

    backend.shutdown();
}

void TestStats::emptyCollectionGraphsAreEmpty()
{
    AnkiBackend backend;
    QString error;
    startBackend(backend, collectionDir(QStringLiteral("empty")), &error);

    const auto graphs = backend.statsGraphs(QString(), 0, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(graphs.reviews.isEmpty());
    QCOMPARE(graphs.today.answerCount, 0u);
    QCOMPARE(graphs.trueRetention.allTime.total(), 0u);

    backend.shutdown();
}

void TestStats::graphsFixtureDecodesRetentionAndBuckets()
{
    QString error;
    const auto data = ankodec::decodeGraphsData(encodeGraphsFixture(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QCOMPARE(data.reviews.size(), 2);
    QCOMPARE(data.reviews.value(-3).learn, 2u);
    QCOMPARE(data.reviews.value(-3).young, 1u);
    QCOMPARE(data.reviews.value(-3).total(), 3u);
    QCOMPARE(data.reviews.value(0).mature, 5u);
    QCOMPARE(data.reviews.value(0).total(), 5u);
    QVERIFY(!data.reviews.contains(-2));

    QCOMPARE(data.today.answerCount, 3u);
    QCOMPARE(data.today.answerMillis, 45000u);
    QCOMPARE(data.today.correctCount, 2u);
    QCOMPARE(data.today.learnCount, 1u);
    QCOMPARE(data.today.reviewCount, 2u);

    QCOMPARE(data.trueRetention.today.youngPassed, 8u);
    QCOMPARE(data.trueRetention.today.youngFailed, 2u);
    QCOMPARE(data.trueRetention.today.maturePassed, 20u);
    QCOMPARE(data.trueRetention.today.matureFailed, 1u);
    QCOMPARE(data.trueRetention.allTime.youngPassed, 80u);
    QCOMPARE(data.trueRetention.allTime.matureFailed, 10u);
    QCOMPARE(data.trueRetention.allTime.total(), 310u);
    QCOMPARE(data.trueRetention.yesterday.total(), 0u);

    QCOMPARE(data.rolloverHour, 4u);
    QVERIFY(data.fsrs);
}

void TestStats::cardStatsFixtureDecodesOptionalFloats()
{
    QString error;
    const auto stats = ankodec::decodeCardStats(encodeCardStatsFixture(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QCOMPARE(stats.cardId, 1234);
    QCOMPARE(stats.noteId, 5678);
    QCOMPARE(stats.deck, QStringLiteral("日语::探针"));
    QCOMPARE(stats.added, 1700000000);
    QVERIFY(stats.firstReview.has_value());
    QCOMPARE(*stats.firstReview, 1700000100);
    QVERIFY(!stats.latestReview.has_value());
    QVERIFY(stats.dueDate.has_value());
    QCOMPARE(*stats.dueDate, 1700100000);
    QVERIFY(stats.duePosition.has_value());
    QCOMPARE(*stats.duePosition, 7);
    QCOMPARE(stats.intervalDays, 12u);
    QCOMPARE(stats.easePermill, 2500u);
    QCOMPARE(stats.reviews, 7u);
    QCOMPARE(stats.lapses, 1u);
    QCOMPARE(stats.averageSecs, 3.5f);
    QCOMPARE(stats.totalSecs, 21.0f);
    QVERIFY(stats.stability.has_value());
    QCOMPARE(*stats.stability, 4.5f);
    QVERIFY(stats.difficulty.has_value());
    QCOMPARE(*stats.difficulty, 5.25f);
    QVERIFY(stats.retrievability.has_value());
    QCOMPARE(*stats.retrievability, 0.86f);

    QCOMPARE(stats.revlog.size(), 1);
    const auto &entry = stats.revlog.first();
    QCOMPARE(entry.time, qint64(1700000000000ull));
    QCOMPARE(entry.reviewKind, 1);
    QCOMPARE(entry.buttonChosen, 3u);
    QCOMPARE(entry.intervalSecs, 86400u * 10);
    QCOMPARE(entry.easePermill, 2350u);
    QCOMPARE(entry.takenSecs, 4.25f);
    QCOMPARE(entry.lastIntervalSecs, 86400u * 3);
}

QTEST_APPLESS_MAIN(TestStats)
#include "tst_stats.moc"
