#include "addons.h"

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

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

ReplaceResult replaceInText(const QString &input, const ReplaceQuery &query)
{
    ReplaceResult result{input, 0};
    if (query.find.isEmpty()) {
        return result;
    }
    if (query.regex) {
        const QRegularExpression re(query.find,
                                    query.caseSensitive ? QRegularExpression::NoPatternOption
                                                        : QRegularExpression::CaseInsensitiveOption);
        if (!re.isValid()) {
            return result;
        }
        int count = 0;
        auto it = re.globalMatch(input);
        while (it.hasNext()) {
            it.next();
            ++count;
        }
        if (count == 0) {
            return result;
        }
        result.text = QString(input).replace(re, query.replace);
        result.count = count;
        return result;
    }
    const Qt::CaseSensitivity cs = query.caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    int count = 0;
    int pos = 0;
    while ((pos = input.indexOf(query.find, pos, cs)) != -1) {
        ++count;
        pos += query.find.size();
    }
    if (count == 0) {
        return result;
    }
    result.text = QString(input).replace(query.find, query.replace, cs);
    result.count = count;
    return result;
}

double averageTakenSecs(const QVector<CardRevlogEntry> &revlog, int maxEntries)
{
    QVector<CardRevlogEntry> usable;
    for (const CardRevlogEntry &entry : revlog) {
        if (entry.reviewKind == 4 || entry.reviewKind == 5 || entry.takenSecs <= 0.0f) {
            continue;
        }
        usable.push_back(entry);
    }
    if (usable.isEmpty() || maxEntries <= 0) {
        return 0.0;
    }
    std::sort(usable.begin(), usable.end(),
              [](const CardRevlogEntry &a, const CardRevlogEntry &b) { return a.time < b.time; });
    const int start = qMax(0, int(usable.size()) - maxEntries);
    double sum = 0.0;
    for (int i = start; i < usable.size(); ++i) {
        sum += usable.at(i).takenSecs;
    }
    return sum / (usable.size() - start);
}

QString etaLabel(int remainingCards, double avgSecs)
{
    if (remainingCards <= 0 || avgSecs <= 0.0) {
        return QString();
    }
    const qint64 total = qRound64(remainingCards * avgSecs);
    if (total < 60) {
        return QStringLiteral("预计还需 %1 秒").arg(total);
    }
    if (total < 3600) {
        return QStringLiteral("预计还需 %1 分").arg(qMax<qint64>(1, total / 60));
    }
    return QStringLiteral("预计还需 %1 小时 %2 分").arg(total / 3600).arg((total % 3600) / 60);
}

WrapResult wrapSelection(const QString &text, int selStart, int selLength,
                         const QString &openTag, const QString &closeTag)
{
    const int start = qBound(0, selStart, text.size());
    const int length = qBound(0, selLength, text.size() - start);
    WrapResult result;
    result.text = text.left(start) + openTag + text.mid(start, length) + closeTag + text.mid(start + length);
    result.selectionStart = start + openTag.size();
    result.selectionLength = length;
    return result;
}

WrapResult clozeSelection(const QString &text, int selStart, int selLength, int clozeNumber)
{
    return wrapSelection(text, selStart, selLength,
                         QStringLiteral("{{c%1::").arg(clozeNumber), QStringLiteral("}}"));
}

int nextClozeNumber(const QString &text)
{
    const QRegularExpression re(QStringLiteral("\\{\\{c(\\d+)::"));
    int highest = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        highest = qMax(highest, it.next().captured(1).toInt());
    }
    return highest + 1;
}

} // namespace addons