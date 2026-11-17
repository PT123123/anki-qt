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

} // namespace addons