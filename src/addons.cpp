#include "addons.h"

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>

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

// ---------------------------------------------------------------------------
// B23-B28 · second add-on wave (pure decision logic).
// ---------------------------------------------------------------------------

QString ttsPlainText(const QString &html)
{
    // Field content is HTML. Strip tags, collapse entities the TTS engine
    // would otherwise read out ("&nbsp;"), keep whitespace between blocks.
    QString text(html);
    text.replace(QRegularExpression(QStringLiteral("<br\\s*/?>")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("</(?:div|p|li)>")), QStringLiteral(" "));
    text.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    text.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
    text.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    text.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    text.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return text.trimmed();
}

QString ttsMediaName(const QString &plainText, qint64 noteId, int maxChars)
{
    // A stable, filesystem-safe name: the note id prevents collisions, the
    // slug keeps it human-readable. Re-run on the same note is idempotent.
    QString slug = plainText.toLower();
    slug.remove(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")));
    const int limit = qMax(8, maxChars);
    if (slug.size() > limit) {
        slug.truncate(limit);
    }
    if (slug.isEmpty()) {
        slug = QStringLiteral("tts");
    }
    return QStringLiteral("tts_%1_%2.mp3").arg(noteId).arg(slug);
}

QString ttsSoundTag(const QString &mediaName)
{
    return mediaName.isEmpty() ? QString() : QStringLiteral("[sound:%1]").arg(mediaName);
}

QStringList ttsChunks(const QString &plainText, int maxChars)
{
    QStringList chunks;
    const QString text = plainText.trimmed();
    if (text.isEmpty() || maxChars <= 0) {
        return chunks;
    }
    int start = 0;
    while (start < text.size()) {
        if (text.size() - start <= maxChars) {
            chunks.push_back(text.mid(start));
            break;
        }
        int split = start + maxChars;
        // Prefer the last whitespace in the window so words stay whole.
        const int space = text.lastIndexOf(QLatin1Char(' '), split - 1);
        if (space > start) {
            split = space;
        }
        chunks.push_back(text.mid(start, split - start).trimmed());
        start = split;
        while (start < text.size() && text.at(start) == QLatin1Char(' ')) {
            ++start;
        }
    }
    return chunks;
}

int parseDueOffset(const QString &text, bool *ok)
{
    static const QRegularExpression re(QStringLiteral("^([+-]?)(\\d+)([dwmy])?$"));
    const QRegularExpressionMatch match = re.match(text.trimmed());
    if (!match.hasMatch()) {
        if (ok) *ok = false;
        return 0;
    }
    const int value = match.captured(2).toInt();
    const int factor = match.captured(3) == QLatin1String("w")   ? 7
                       : match.captured(3) == QLatin1String("m") ? 30
                       : match.captured(3) == QLatin1String("y") ? 365
                                                                 : 1;
    if (ok) *ok = true;
    return (match.captured(1) == QLatin1String("-") ? -value : value) * factor;
}

QVector<int> dueOffsets(const QVector<int> &currentDue, int offsetDays, bool allowPast)
{
    QVector<int> result;
    result.reserve(currentDue.size());
    for (int due : currentDue) {
        const int shifted = qMax(allowPast ? -365 : 0, due + offsetDays);
        result.push_back(shifted);
    }
    return result;
}

QVector<int> loadBalancePlan(int totalCards, int days)
{
    QVector<int> plan;
    if (totalCards <= 0 || days <= 0) {
        return plan;
    }
    plan.reserve(days);
    const int base = totalCards / days;
    const int remainder = totalCards % days;
    for (int i = 0; i < days; ++i) {
        plan.push_back(base + (i < remainder ? 1 : 0));
    }
    return plan;
}

QVector<double> easyDayPercentages(int weekdaysOff, double reduction)
{
    QVector<double> result(7, 1.0);
    if (weekdaysOff <= 0 || weekdaysOff >= 7) {
        return result;
    }
    const double r = qBound(0.0, reduction, 1.0);
    for (int i = 0; i < qMin(weekdaysOff, 7); ++i) {
        result[i] = 1.0 - r;
    }
    return result;
}

bool cornerDue(const CornerPolicy &policy, int hour, int shownToday, bool normalReviewActive)
{
    if (!policy.enabled || normalReviewActive || shownToday >= policy.maxPerDay) {
        return false;
    }
    return hour >= policy.activeFromHour && hour < policy.activeToHour;
}

QString cornerCountdownLabel(int secondsRemaining)
{
    if (secondsRemaining <= 0) {
        return QStringLiteral("即将弹出");
    }
    if (secondsRemaining < 60) {
        return QStringLiteral("%1 秒后复习").arg(secondsRemaining);
    }
    return QStringLiteral("%1 分钟后复习").arg(secondsRemaining / 60);
}

ExamPlan examPlan(int pendingNew, int daysUntilExam, int studyDaysPerWeek)
{
    ExamPlan plan;
    if (pendingNew <= 0 || daysUntilExam <= 0 || studyDaysPerWeek < 1 || studyDaysPerWeek > 7) {
        return plan;
    }
    // Study days are spread uniformly across the calendar window: 7-day weeks
    // give studyDaysPerWeek sessions each.
    const double weeks = double(daysUntilExam) / 7.0;
    const int sessions = qMax(1, int(std::ceil(weeks * studyDaysPerWeek)));
    plan.studyDays = sessions;
    plan.dailyNew = (pendingNew + sessions - 1) / sessions;
    plan.viable = sessions <= daysUntilExam;
    return plan;
}

QString examPlanLabel(const ExamPlan &plan)
{
    if (!plan.viable) {
        return QStringLiteral("计划不可行：剩余天数不足");
    }
    return QStringLiteral("每天 %1 张新卡，共 %2 个学习日").arg(plan.dailyNew).arg(plan.studyDays);
}

QStringList advancedBrowserColumns()
{
    // Backend keys from rslib/src/browser_table.rs — no Rust change needed.
    return {QStringLiteral("cardReps"), QStringLiteral("cardLapses"),
            QStringLiteral("cardIvl"), QStringLiteral("noteTags"),
            QStringLiteral("cardEase")};
}

QVector<TagLink> tagLinks(const QStringList &tags)
{
    QVector<TagLink> links;
    for (const QString &tag : tags) {
        if (tag.trimmed().isEmpty()) {
            continue;
        }
        links.append({tag, tagSearchQuery(tag)});
    }
    return links;
}

QString tagSearchQuery(const QString &tag)
{
    // Quote the whole value: spaces and regex characters are data here, not
    // operators (same lesson as the cardlink re: fix in B16).
    QString escaped = tag;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QStringLiteral("tag:\"%1\"").arg(escaped);
}

} // namespace addons