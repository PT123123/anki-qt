#include "addons.h"

#include <QStringList>

namespace addons {

SpeedFocusAction speedFocusAction(const SpeedFocusPolicy &policy, bool showingAnswer,
                                  qint64 questionElapsedMs, qint64 answerElapsedMs)
{
    if (!policy.enabled) {
        return SpeedFocusAction::None;
    }
    if (!showingAnswer) {
        return questionElapsedMs >= qint64(policy.questionSecs) * 1000
            ? SpeedFocusAction::RevealAnswer
            : SpeedFocusAction::None;
    }
    if (answerElapsedMs < qint64(policy.answerSecs) * 1000) {
        return SpeedFocusAction::None;
    }
    return policy.autoAnswer ? SpeedFocusAction::AutoAnswer : SpeedFocusAction::AnswerTimeout;
}

QString speedFocusCountdownLabel(const SpeedFocusPolicy &policy, bool showingAnswer,
                                 qint64 questionElapsedMs, qint64 answerElapsedMs)
{
    if (!policy.enabled) {
        return QString();
    }
    const int limit = showingAnswer ? policy.answerSecs : policy.questionSecs;
    const qint64 elapsed = showingAnswer ? answerElapsedMs : questionElapsedMs;
    const qint64 remaining = limit - elapsed / 1000;
    if (remaining > 0) {
        return QStringLiteral("剩余 %1 秒").arg(remaining);
    }
    return showingAnswer ? QStringLiteral("答题超时") : QStringLiteral("问题超时");
}

QString recentRatingsLabel(const QVector<CardRevlogEntry> &revlog, int maxEntries)
{
    // DB button convention: 1 again .. 4 easy. Keep in sync with the
    // reviewer's ease buttons.
    static const char *const kNames[4] = {"忘记", "困难", "良好", "简单"};
    QVector<int> buttons;
    for (const CardRevlogEntry &entry : revlog) {
        // 4 = manual scheduling, 5 = reschedule: not a user rating.
        if (entry.reviewKind == 4 || entry.reviewKind == 5) {
            continue;
        }
        if (entry.buttonChosen < 1 || entry.buttonChosen > 4) {
            continue;
        }
        buttons.push_back(int(entry.buttonChosen));
    }
    if (buttons.isEmpty() || maxEntries <= 0) {
        return QString();
    }
    const int start = qMax(0, int(buttons.size()) - maxEntries);
    QStringList parts;
    for (int i = start; i < buttons.size(); ++i) {
        parts.push_back(QString::fromUtf8(kNames[buttons.at(i) - 1]));
    }
    return parts.join(QLatin1Char(' '));
}

QString frozenFieldKey(qint64 notetypeId, const QString &fieldName)
{
    return QStringLiteral("editor/frozen/%1/%2").arg(notetypeId).arg(fieldName);
}

QString frozenValueKey(qint64 notetypeId, const QString &fieldName)
{
    return QStringLiteral("editor/frozenValue/%1/%2").arg(notetypeId).arg(fieldName);
}

} // namespace addons