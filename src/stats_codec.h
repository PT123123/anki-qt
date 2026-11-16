#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QVector>

#include <cstdint>
#include <optional>

// Stats service (B12, porting the Review-Heatmap / True-Retention add-ons as
// built-ins). Wire shapes come from proto/anki/stats.proto; the day keys keep
// rslib's semantics (stats/graphs/reviews.rs): day = (revlog_secs -
// next_day_start) / 86400, so 0 is the current scheduling day and negative
// days are the past — no collection-creation stamp is needed to map to dates.

/// One day's review counts from GraphsResponse.reviews.count.
struct StatDayReviews
{
    uint32_t learn = 0;
    uint32_t relearn = 0;
    uint32_t young = 0;
    uint32_t mature = 0;
    uint32_t filtered = 0;

    uint32_t total() const { return learn + relearn + young + mature + filtered; }
};

/// anki.stats.GraphsResponse.TrueRetentionStats.TrueRetention. Only reviews of
/// kind Review (or with a previous interval ≥ 1 day) are counted, so a brand
/// new card's first answer never lands here.
struct TrueRetentionCell
{
    uint32_t youngPassed = 0;
    uint32_t youngFailed = 0;
    uint32_t maturePassed = 0;
    uint32_t matureFailed = 0;

    uint32_t youngTotal() const { return youngPassed + youngFailed; }
    uint32_t matureTotal() const { return maturePassed + matureFailed; }
    uint32_t total() const { return youngTotal() + matureTotal(); }
};

/// anki.stats.GraphsResponse.TrueRetentionStats — periods per retention.rs:
/// today / yesterday / week(7d) / month(30d) / year(365d) / all_time.
struct TrueRetentionTable
{
    TrueRetentionCell today;
    TrueRetentionCell yesterday;
    TrueRetentionCell week;
    TrueRetentionCell month;
    TrueRetentionCell year;
    TrueRetentionCell allTime;
};

/// anki.stats.GraphsResponse.Today. answerCount includes every scheduling-day
/// answer (learning steps included); correctCount is button > 1.
struct StatsToday
{
    uint32_t answerCount = 0;
    uint32_t answerMillis = 0;
    uint32_t correctCount = 0;
    uint32_t matureCorrect = 0;
    uint32_t matureCount = 0;
    uint32_t learnCount = 0;
    uint32_t reviewCount = 0;
    uint32_t relearnCount = 0;
    uint32_t earlyReviewCount = 0;
};

/// The slice of anki.stats.GraphsResponse the stats window consumes.
struct GraphsData
{
    QMap<int, StatDayReviews> reviews; // key: day relative to scheduling today
    TrueRetentionTable trueRetention;
    StatsToday today;
    uint32_t rolloverHour = 0;
    bool fsrs = false;
};

/// One anki.stats.CardStatsResponse.StatsRevlogEntry. time is epoch seconds
/// (rslib card.rs converts the millis revlog id); intervals are seconds with
/// learning steps as their wall-clock length and reviews as days*86400.
struct CardRevlogEntry
{
    qint64 time = 0;    // epoch seconds
    int reviewKind = 0; // 0 learning 1 review 2 relearning 3 filtered 4 manual 5 rescheduled
    uint32_t buttonChosen = 0; // 1-4, again..easy (DB convention)
    uint32_t intervalSecs = 0;
    uint32_t easePermill = 0;
    float takenSecs = 0.0f;
    uint32_t lastIntervalSecs = 0;
};

/// The slice of anki.stats.CardStatsResponse the card-info dialog consumes.
struct CardStatsData
{
    qint64 cardId = 0;
    qint64 noteId = 0;
    QString deck;
    QString notetype;
    QString cardType;
    qint64 added = 0; // epoch secs
    std::optional<qint64> firstReview;
    std::optional<qint64> latestReview;
    std::optional<qint64> dueDate;
    std::optional<qint32> duePosition;
    uint32_t intervalDays = 0;
    uint32_t easePermill = 0;
    uint32_t reviews = 0;
    uint32_t lapses = 0;
    float averageSecs = 0.0f;
    float totalSecs = 0.0f;
    std::optional<float> retrievability; // 0..1, FSRS only
    std::optional<float> stability;      // FsrsMemoryState.stability
    std::optional<float> difficulty;     // FsrsMemoryState.difficulty
    QVector<CardRevlogEntry> revlog;
};

namespace ankodec {

// anki.stats.GraphsRequest { string search = 1; uint32 days = 2; } — days 0
// means "no cutoff": rslib gathers the whole revlog (graphs/mod.rs).
QByteArray encodeGraphsRequest(const QString &search, uint32_t days);

GraphsData decodeGraphsData(const QByteArray &reply, QString *error);

// anki.stats.CardStatsResponse — request is cards.CardId, whose wire shape
// (int64 field 1) is shared with the existing encodeCardIds helper.
CardStatsData decodeCardStats(const QByteArray &reply, QString *error);

/// Human label for a revlog-style interval in seconds: "10分钟" / "1.5 小时" /
/// "3 天". Zero (not yet scheduled) renders as "—". Shared by the card-info
/// dialog and the reviewer's current-card line.
QString intervalLabel(quint32 secs);

} // namespace ankodec
