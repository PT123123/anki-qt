// B17-B19 · add-on decision logic. Pure functions, no window, no collection:
// the real-window legs (auto reveal, frozen-field连续添加) live in window_e2e.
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

QTEST_GUILESS_MAIN(tst_Addons)
#include "tst_addons.moc"