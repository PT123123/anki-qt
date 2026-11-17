// B17-B22 · add-on decision logic. Pure functions, no window, no collection:
// the real-window legs (auto reveal, frozen-field连续添加, find&replace,
// formatting) live in window_e2e.
#include <QtTest>

#include "addons.h"

class tst_Addons : public QObject
{
    Q_OBJECT
private slots:
    void speedFocusDisabledIsInert();
    void speedFocusQuestionLimit();
    void speedFocusAnswerLimit();
    void speedFocusFacesAreIndependent();
    void countdownLabels();
    void recentRatingsFiltersAndCaps();
    void recentRatingsEmptyCases();
    void frozenKeysArePerNotetypeAndField();
    void replacePlainCountsAndCase();
    void replaceRegexAndInvalid();
    void averageTakenFiltersAndCaps();
    void etaBoundaries();
    void wrapAndClozeSelections();
};

void tst_Addons::speedFocusDisabledIsInert()
{
    addons::SpeedFocusPolicy policy; // enabled = false
    policy.autoAnswer = true;
    QCOMPARE(addons::speedFocusAction(policy, false, 10 * 60 * 1000, 0),
             addons::SpeedFocusAction::None);
    QCOMPARE(addons::speedFocusAction(policy, true, 0, 10 * 60 * 1000),
             addons::SpeedFocusAction::None);
}

void tst_Addons::speedFocusQuestionLimit()
{
    addons::SpeedFocusPolicy policy;
    policy.enabled = true;
    policy.questionSecs = 30;
    QCOMPARE(addons::speedFocusAction(policy, false, 29999, 0), addons::SpeedFocusAction::None);
    QCOMPARE(addons::speedFocusAction(policy, false, 30000, 0), addons::SpeedFocusAction::RevealAnswer);
    QCOMPARE(addons::speedFocusAction(policy, false, 30001, 0), addons::SpeedFocusAction::RevealAnswer);
}

void tst_Addons::speedFocusAnswerLimit()
{
    addons::SpeedFocusPolicy policy;
    policy.enabled = true;
    policy.answerSecs = 10;
    QCOMPARE(addons::speedFocusAction(policy, true, 0, 9999), addons::SpeedFocusAction::None);
    QCOMPARE(addons::speedFocusAction(policy, true, 0, 10000), addons::SpeedFocusAction::AnswerTimeout);
    policy.autoAnswer = true;
    QCOMPARE(addons::speedFocusAction(policy, true, 0, 10000), addons::SpeedFocusAction::AutoAnswer);
}

void tst_Addons::speedFocusFacesAreIndependent()
{
    addons::SpeedFocusPolicy policy;
    policy.enabled = true;
    policy.questionSecs = 5;
    policy.answerSecs = 60;
    // question ran long ago, but the answer face just started: no action
    QCOMPARE(addons::speedFocusAction(policy, true, 60000, 1000), addons::SpeedFocusAction::None);
    // answer elapsed must not leak into the question face either
    QCOMPARE(addons::speedFocusAction(policy, false, 1000, 60000), addons::SpeedFocusAction::None);
}

void tst_Addons::countdownLabels()
{
    addons::SpeedFocusPolicy policy;
    policy.enabled = true;
    policy.questionSecs = 30;
    policy.answerSecs = 10;
    QCOMPARE(addons::speedFocusCountdownLabel(policy, false, 5000, 0), QStringLiteral("剩余 25 秒"));
    QCOMPARE(addons::speedFocusCountdownLabel(policy, false, 31000, 0), QStringLiteral("问题超时"));
    QCOMPARE(addons::speedFocusCountdownLabel(policy, true, 60000, 3000), QStringLiteral("剩余 7 秒"));
    QCOMPARE(addons::speedFocusCountdownLabel(policy, true, 60000, 12000), QStringLiteral("答题超时"));
    policy.enabled = false;
    QVERIFY(addons::speedFocusCountdownLabel(policy, false, 5000, 0).isEmpty());
}

void tst_Addons::recentRatingsFiltersAndCaps()
{
    QVector<CardRevlogEntry> revlog;
    auto add = [&revlog](int kind, uint32_t button) {
        CardRevlogEntry entry;
        entry.reviewKind = kind;
        entry.buttonChosen = button;
        revlog.push_back(entry);
    };
    add(1, 3); // 良好
    add(0, 1); // 忘记 (learning)
    add(4, 2); // manual scheduling — not a rating
    add(5, 4); // reschedule — not a rating
    add(2, 2); // 困难 (relearning)
    add(1, 0); // no button — skipped
    add(1, 4); // 简单
    add(1, 3); // 良好
    add(1, 1); // 忘记
    // eligible chronological: 3 1 2 4 3 1 → last five: 1 2 4 3 1
    QCOMPARE(addons::recentRatingsLabel(revlog), QStringLiteral("忘记 困难 简单 良好 忘记"));
    QCOMPARE(addons::recentRatingsLabel(revlog, 2), QStringLiteral("良好 忘记"));
    QCOMPARE(addons::recentRatingsLabel(revlog, 99), QStringLiteral("良好 忘记 困难 简单 良好 忘记"));
}

void tst_Addons::recentRatingsEmptyCases()
{
    QVERIFY(addons::recentRatingsLabel({}).isEmpty());
    QVector<CardRevlogEntry> manualOnly(2);
    manualOnly[0].reviewKind = 4;
    manualOnly[0].buttonChosen = 3;
    manualOnly[1].reviewKind = 5;
    manualOnly[1].buttonChosen = 2;
    QVERIFY(addons::recentRatingsLabel(manualOnly).isEmpty());
    QVector<CardRevlogEntry> one(1);
    one[0].reviewKind = 1;
    one[0].buttonChosen = 3;
    QVERIFY(addons::recentRatingsLabel(one, 0).isEmpty());
    QCOMPARE(addons::recentRatingsLabel(one), QStringLiteral("良好"));
}

void tst_Addons::frozenKeysArePerNotetypeAndField()
{
    QCOMPARE(addons::frozenFieldKey(123, QStringLiteral("Front")),
             QStringLiteral("editor/frozen/123/Front"));
    QCOMPARE(addons::frozenValueKey(123, QStringLiteral("Front")),
             QStringLiteral("editor/frozenValue/123/Front"));
    QVERIFY(addons::frozenFieldKey(123, QStringLiteral("Front"))
            != addons::frozenFieldKey(123, QStringLiteral("Back")));
    QVERIFY(addons::frozenFieldKey(123, QStringLiteral("Front"))
            != addons::frozenFieldKey(456, QStringLiteral("Front")));
    QVERIFY(addons::frozenFieldKey(123, QStringLiteral("Front"))
            != addons::frozenValueKey(123, QStringLiteral("Front")));
}

void tst_Addons::replacePlainCountsAndCase()
{
    addons::ReplaceQuery query;
    query.find = QStringLiteral("cat");
    query.replace = QStringLiteral("bird");
    auto result = addons::replaceInText(QStringLiteral("cat cat dog"), query);
    QCOMPARE(result.text, QStringLiteral("bird bird dog"));
    QCOMPARE(result.count, 2);

    query.caseSensitive = true;
    result = addons::replaceInText(QStringLiteral("Cat cat"), query);
    QCOMPARE(result.text, QStringLiteral("Cat bird"));
    QCOMPARE(result.count, 1);
    query.caseSensitive = false;
    result = addons::replaceInText(QStringLiteral("Cat cat"), query);
    QCOMPARE(result.text, QStringLiteral("bird bird"));
    QCOMPARE(result.count, 2);

    // inert cases: empty find, no match
    query.find.clear();
    result = addons::replaceInText(QStringLiteral("cat"), query);
    QCOMPARE(result.text, QStringLiteral("cat"));
    QCOMPARE(result.count, 0);
    query.find = QStringLiteral("fish");
    result = addons::replaceInText(QStringLiteral("cat cat"), query);
    QCOMPARE(result.text, QStringLiteral("cat cat"));
    QCOMPARE(result.count, 0);

    // empty replacement deletes; replacement containing the find is single-pass
    query.find = QStringLiteral("a");
    query.replace.clear();
    QCOMPARE(addons::replaceInText(QStringLiteral("banana"), query).text, QStringLiteral("bnn"));
    query.replace = QStringLiteral("aa");
    result = addons::replaceInText(QStringLiteral("aa"), query);
    QCOMPARE(result.text, QStringLiteral("aaaa"));
    QCOMPARE(result.count, 2);
}

void tst_Addons::replaceRegexAndInvalid()
{
    addons::ReplaceQuery query;
    query.regex = true;
    query.find = QStringLiteral("\\d+");
    query.replace = QStringLiteral("N");
    auto result = addons::replaceInText(QStringLiteral("a1 b22 c333"), query);
    QCOMPARE(result.text, QStringLiteral("aN bN cN"));
    QCOMPARE(result.count, 3);

    query.find = QStringLiteral("cat");
    query.replace = QStringLiteral("bird");
    result = addons::replaceInText(QStringLiteral("Cat cat"), query);
    QCOMPARE(result.text, QStringLiteral("bird bird"));
    QCOMPARE(result.count, 2);
    query.caseSensitive = true;
    result = addons::replaceInText(QStringLiteral("Cat cat"), query);
    QCOMPARE(result.text, QStringLiteral("Cat bird"));
    QCOMPARE(result.count, 1);

    query.find = QStringLiteral("[");
    result = addons::replaceInText(QStringLiteral("[abc]"), query);
    QCOMPARE(result.text, QStringLiteral("[abc]"));
    QCOMPARE(result.count, 0);

    query.caseSensitive = false;
    query.find = QStringLiteral("(\\w+)@(\\w+)");
    query.replace = QStringLiteral("\\2 at \\1");
    result = addons::replaceInText(QStringLiteral("foo@bar"), query);
    QCOMPARE(result.text, QStringLiteral("bar at foo"));
    QCOMPARE(result.count, 1);
}

void tst_Addons::averageTakenFiltersAndCaps()
{
    QCOMPARE(addons::averageTakenSecs({}), 0.0);

    QVector<CardRevlogEntry> revlog;
    for (int i = 1; i <= 25; ++i) {
        CardRevlogEntry entry;
        entry.time = i;
        entry.reviewKind = 1;
        entry.takenSecs = float(i);
        revlog.push_back(entry);
    }
    // newest 20 of 1..25 → 6..25, mean 15.5
    QCOMPARE(addons::averageTakenSecs(revlog), 15.5);
    QCOMPARE(addons::averageTakenSecs(revlog, 3), 24.0);

    // manual/reschedule and zero-time samples never count
    QVector<CardRevlogEntry> dirty;
    auto add = [&dirty](qint64 time, int kind, float taken) {
        CardRevlogEntry entry;
        entry.time = time;
        entry.reviewKind = kind;
        entry.takenSecs = taken;
        dirty.push_back(entry);
    };
    add(1, 4, 100.0f); // manual
    add(2, 5, 100.0f); // reschedule
    add(3, 1, 0.0f);   // no timing
    add(4, 1, 10.0f);
    add(5, 0, 20.0f);  // learning counts
    QCOMPARE(addons::averageTakenSecs(dirty), 15.0);
    dirty.removeLast();
    dirty.removeLast();
    QCOMPARE(addons::averageTakenSecs(dirty), 0.0);
}

void tst_Addons::etaBoundaries()
{
    QVERIFY(addons::etaLabel(0, 10.0).isEmpty());
    QVERIFY(addons::etaLabel(5, 0.0).isEmpty());
    QCOMPARE(addons::etaLabel(3, 10.0), QStringLiteral("预计还需 30 秒"));
    QCOMPARE(addons::etaLabel(2, 0.4), QStringLiteral("预计还需 1 秒"));
    QCOMPARE(addons::etaLabel(1, 59.4), QStringLiteral("预计还需 59 秒"));
    QCOMPARE(addons::etaLabel(1, 59.6), QStringLiteral("预计还需 1 分"));
    QCOMPARE(addons::etaLabel(10, 30.0), QStringLiteral("预计还需 5 分"));
    QCOMPARE(addons::etaLabel(100, 60.0), QStringLiteral("预计还需 1 小时 40 分"));
}

void tst_Addons::wrapAndClozeSelections()
{
    auto wrapped = addons::wrapSelection(QStringLiteral("hello world"), 6, 5,
                                         QStringLiteral("<b>"), QStringLiteral("</b>"));
    QCOMPARE(wrapped.text, QStringLiteral("hello <b>world</b>"));
    QCOMPARE(wrapped.selectionStart, 9);
    QCOMPARE(wrapped.selectionLength, 5);

    // empty selection lands the caret between the tags, ready for typing
    wrapped = addons::wrapSelection(QStringLiteral("abc"), 1, 0,
                                    QStringLiteral("<i>"), QStringLiteral("</i>"));
    QCOMPARE(wrapped.text, QStringLiteral("a<i></i>bc"));
    QCOMPARE(wrapped.selectionStart, 4);
    QCOMPARE(wrapped.selectionLength, 0);

    // out-of-range selection clamps to the text
    wrapped = addons::wrapSelection(QStringLiteral("abc"), -2, 99,
                                    QStringLiteral("["), QStringLiteral("]"));
    QCOMPARE(wrapped.text, QStringLiteral("[abc]"));
    QCOMPARE(wrapped.selectionStart, 1);
    QCOMPARE(wrapped.selectionLength, 3);

    wrapped = addons::clozeSelection(QStringLiteral("abc"), 0, 3, 2);
    QCOMPARE(wrapped.text, QStringLiteral("{{c2::abc}}"));
    QCOMPARE(wrapped.selectionStart, 6);
    QCOMPARE(wrapped.selectionLength, 3);

    QCOMPARE(addons::nextClozeNumber(QString()), 1);
    QCOMPARE(addons::nextClozeNumber(QStringLiteral("plain text")), 1);
    QCOMPARE(addons::nextClozeNumber(QStringLiteral("{{c1::x}} {{c3::y}}")), 4);
    QCOMPARE(addons::nextClozeNumber(QStringLiteral("{{c12::z}}")), 13);
}

QTEST_GUILESS_MAIN(tst_Addons)
#include "tst_addons.moc"