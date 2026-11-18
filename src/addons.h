#pragma once

#include <QString>
#include <QVector>

#include "stats_codec.h"

// Add-on ports B17-B19: the decision logic lives here as pure functions so a
// fast offscreen gate can cover it; the reviewer/editor only wire it up.
namespace addons {

// B17 · Speed Focus Mode. Limits are per face: the question countdown starts
// with the card, the answer countdown starts when the answer is revealed.
struct SpeedFocusPolicy
{
    bool enabled = false;
    int questionSecs = 30;
    int answerSecs = 30;
    bool autoAnswer = false;
    int autoRating = 1; // DB convention 1-4 (again..easy)
};

enum class SpeedFocusAction
{
    None,
    RevealAnswer,  // question time ran out
    AutoAnswer,    // answer time ran out and auto-answer is on
    AnswerTimeout, // answer time ran out, alert only
};

SpeedFocusAction speedFocusAction(const SpeedFocusPolicy &policy, bool showingAnswer,
                                  qint64 questionElapsedMs, qint64 answerElapsedMs);

/// Countdown text for the reviewer meta row. Negative remaining means the
/// face timed out; the caller decides what to do about it.
QString speedFocusCountdownLabel(const SpeedFocusPolicy &policy, bool showingAnswer,
                                 qint64 questionElapsedMs, qint64 answerElapsedMs);

// B19 · See Previous Card Ratings. Newest entries last; manual scheduling and
// reschedules are not user ratings and are skipped. Empty when no rating
// survives the filter.
QString recentRatingsLabel(const QVector<CardRevlogEntry> &revlog, int maxEntries = 5);

// B18 · Frozen Fields. Settings keys are per notetype + field name so pins
// follow the field across decks.
QString frozenFieldKey(qint64 notetypeId, const QString &fieldName);
QString frozenValueKey(qint64 notetypeId, const QString &fieldName);

// B20 · Find & Replace. Plain or regex, case sensitivity optional. An empty
// find or an invalid regex leaves the text untouched (count 0).
struct ReplaceQuery
{
    QString find;
    QString replace;
    bool caseSensitive = false;
    bool regex = false;
};

struct ReplaceResult
{
    QString text;
    int count = 0;
};

ReplaceResult replaceInText(const QString &input, const ReplaceQuery &query);

// B21 · Review ETA. Average of the newest takenSecs samples (manual
// reschedules excluded); 0 when nothing usable remains.
double averageTakenSecs(const QVector<CardRevlogEntry> &revlog, int maxEntries = 20);

/// "预计还需 …" for remainingCards at avgSecs each; empty when either is 0.
QString etaLabel(int remainingCards, double avgSecs);

// B22 · Editor quick formatting: wrap the selection in an HTML tag pair, or
// build a cloze. Returns the new field text and the selection to restore.
struct WrapResult
{
    QString text;
    int selectionStart = 0;
    int selectionLength = 0;
};

WrapResult wrapSelection(const QString &text, int selStart, int selLength,
                         const QString &openTag, const QString &closeTag);
WrapResult clozeSelection(const QString &text, int selStart, int selLength, int clozeNumber);

/// One past the highest {{cN:: already in the text; 1 when there is none.
int nextClozeNumber(const QString &text);

// ---------------------------------------------------------------------------
// B23-B28 · second add-on wave. Still pure functions: every decision is
// testable offscreen; the collection/network work stays in the shell.
// ---------------------------------------------------------------------------

// B23 · TTS batch generation. Turn a plain-text field into a safe media
// basename and the [sound:...] tag to append. HTML is stripped before synthesis.
QString ttsPlainText(const QString &html);
QString ttsMediaName(const QString &plainText, qint64 noteId, int maxChars);
QString ttsSoundTag(const QString &mediaName);
/// Splits text into synthesis chunks no longer than maxChars, on whitespace
/// boundaries where possible. Empty/blank input yields no chunks.
QStringList ttsChunks(const QString &plainText, int maxChars);

// B24 · FSRS Helper scheduling tools.
/// "+3d"/"-1d" style relative offset to an absolute day delta; invalid input
/// yields 0 and sets *ok=false. Bare integers are treated as days.
int parseDueOffset(const QString &text, bool *ok);
/// Postpone/advance a batch: offset days from today, clamped so due never goes
/// before today unless allowPast. Returns the new due keys (days relative to today).
QVector<int> dueOffsets(const QVector<int> &currentDue, int offsetDays, bool allowPast);
/// Distribute N reviews over D days as evenly as possible: front days get the
/// remainder. Zero/negative inputs yield an empty plan.
QVector<int> loadBalancePlan(int totalCards, int days);
/// Weekday percentages (0=Sun..6=Sat) for "easy days"; the array sums to
/// days*7 via base + one less on the chosen weekdays.
QVector<double> easyDayPercentages(int weekdaysOff, double reduction);

// B25 · Corner Review timer. Which review a corner popup should surface next:
/// it respects the configured active hours and pauses during normal review.
struct CornerPolicy
{
    bool enabled = false;
    int intervalMin = 10;
    int activeFromHour = 8;
    int activeToHour = 22;
    int maxPerDay = 20;
};
bool cornerDue(const CornerPolicy &policy, int hour, int shownToday, bool normalReviewActive);
QString cornerCountdownLabel(int secondsRemaining);

// B26 · Exam Planner. Given pending new cards, study days/week and calendar
/// days until the exam, how many new cards per day; and the last viable day.
struct ExamPlan
{
    int dailyNew = 0;
    bool viable = false;
    int studyDays = 0;
};
ExamPlan examPlan(int pendingNew, int daysUntilExam, int studyDaysPerWeek);
QString examPlanLabel(const ExamPlan &plan);

// B27 · Advanced browser columns: the extra backend column keys to install.
QStringList advancedBrowserColumns();

// B28 · Clickable tags: turn a note's tag list into display labels and the
/// browser search query each one opens. HTML-escaped for safe label rendering.
struct TagLink
{
    QString label;
    QString search; // full query, e.g. tag:"foo bar"
};
QVector<TagLink> tagLinks(const QStringList &tags);
QString tagSearchQuery(const QString &tag);

} // namespace addons