#include <QtTest>

#include "reviewshortcut.h"

// B33 · 复习器符号快捷键（- 埋卡、= 埋笔记、! 挂笔记、@ 挂卡、* 标记笔记、M 更多菜单）。
//
// 这一层是纯消息层：卡片在 WebView2 里，页面把非输入控件上的按键翻成
// {type:'anki-review-shortcut', action:'...'}，宿主只认这六种 action。真实动作
// 落在 reviewactions 门里已经覆盖；这里钉住解码边界与注入脚本的形状。
class TestReviewShortcut : public QObject
{
    Q_OBJECT

private slots:
    void decodesEachShortcutAction();
    void rejectsForeignMessageTypes();
    void rejectsUnknownAction();
    void rejectsMalformedJson();
    void scriptCarriesTheSixKeysAndSkipsEditors();
    void scriptMapsAudioTransportAndCardInfo();
};

void TestReviewShortcut::decodesEachShortcutAction()
{
    const QVector<QPair<QString, QString>> cases = {
        {QStringLiteral("-"), QStringLiteral("bury-card")},
        {QStringLiteral("="), QStringLiteral("bury-note")},
        {QStringLiteral("!"), QStringLiteral("suspend-note")},
        {QStringLiteral("@"), QStringLiteral("suspend-card")},
        {QStringLiteral("*"), QStringLiteral("mark-note")},
        {QStringLiteral("M"), QStringLiteral("more")},
        {QStringLiteral("5"), QStringLiteral("pause-audio")},
        {QStringLiteral("6"), QStringLiteral("seek-back")},
        {QStringLiteral("7"), QStringLiteral("seek-forward")},
        {QStringLiteral("I"), QStringLiteral("card-info")},
        {QStringLiteral("O"), QStringLiteral("deck-options")},
        {QStringLiteral("Ctrl+Alt+N"), QStringLiteral("forget-card")},
        {QStringLiteral("Ctrl+Alt+E"), QStringLiteral("copy-note")},
        {QStringLiteral("Ctrl+Delete"), QStringLiteral("delete-note")},
        {QStringLiteral("Ctrl+Alt+I"), QStringLiteral("previous-card-info")},
        {QStringLiteral("E"), QStringLiteral("edit-note")},
        {QStringLiteral("Shift+A"), QStringLiteral("toggle-auto-advance")},
        {QStringLiteral("V"), QStringLiteral("record-voice")},
        {QStringLiteral("v"), QStringLiteral("replay-voice")},
    };
    for (const auto &pair : cases) {
        const QString json = QStringLiteral(
                                 R"({"type":"anki-review-shortcut","action":"%1"})")
                                 .arg(pair.second);
        QString action;
        QVERIFY2(decodeReviewShortcutMessage(json, &action),
                 qPrintable(QStringLiteral("should decode %1").arg(pair.first)));
        QCOMPARE(action, pair.second);
    }
}

void TestReviewShortcut::rejectsForeignMessageTypes()
{
    QString action;
    // 音频按钮的消息不能被当成快捷键
    QVERIFY(!decodeReviewShortcutMessage(
        QStringLiteral(R"({"type":"anki-audio","side":"q","index":2})"), &action));
    QVERIFY(!decodeReviewShortcutMessage(
        QStringLiteral(R"({"type":"anki-cardlink","cardId":1234})"), &action));
}

void TestReviewShortcut::rejectsUnknownAction()
{
    QString action;
    QVERIFY(!decodeReviewShortcutMessage(
        QStringLiteral(R"({"type":"anki-review-shortcut","action":"launch-missiles"})"),
        &action));
    QVERIFY(!decodeReviewShortcutMessage(
        QStringLiteral(R"({"type":"anki-review-shortcut"})"), &action));
}

void TestReviewShortcut::rejectsMalformedJson()
{
    QString action;
    QVERIFY(!decodeReviewShortcutMessage(QStringLiteral("not json"), &action));
    QVERIFY(!decodeReviewShortcutMessage(QStringLiteral("[1,2,3]"), &action));
    QVERIFY(!decodeReviewShortcutMessage(QString(), &action));
}

void TestReviewShortcut::scriptCarriesTheSixKeysAndSkipsEditors()
{
    const QString script = reviewShortcutScript();
    QVERIFY(!script.isEmpty());
    QVERIFY(script.contains(QStringLiteral("anki-review-shortcut")));
    QVERIFY(script.contains(QStringLiteral("'bury-card'")));
    QVERIFY(script.contains(QStringLiteral("'bury-note'")));
    QVERIFY(script.contains(QStringLiteral("'suspend-card'")));
    QVERIFY(script.contains(QStringLiteral("'suspend-note'")));
    QVERIFY(script.contains(QStringLiteral("'mark-note'")));
    QVERIFY(script.contains(QStringLiteral("'more'")));
    // 输入控件里不能抢键，否则 type-answer 没法打字
    QVERIFY(script.contains(QStringLiteral("isContentEditable")));
    QVERIFY(script.contains(QStringLiteral("INPUT")));
    QVERIFY(script.contains(QStringLiteral("TEXTAREA")));
    // 必须走 WebView2 的 postMessage 回宿主
    QVERIFY(script.contains(QStringLiteral("window.chrome.webview.postMessage")));
    // 对象必须直接交给 postMessage：先 JSON.stringify 会让 WebView2 把整条
    // 消息当成 JSON 字符串，宿主的对象形状解码器会拒收（B55 实测）。
    QVERIFY(!script.contains(QStringLiteral("JSON.stringify")));
}

void TestReviewShortcut::scriptMapsAudioTransportAndCardInfo()
{
    const QString script = reviewShortcutScript();
    // 5 暂停/继续音频，6/7 后退/前进 5 秒，I 卡片信息。
    QVERIFY(script.contains(QStringLiteral("'5': 'pause-audio'")));
    QVERIFY(script.contains(QStringLiteral("'6': 'seek-back'")));
    QVERIFY(script.contains(QStringLiteral("'7': 'seek-forward'")));
    QVERIFY(script.contains(QStringLiteral("'i': 'card-info'")));
    QVERIFY(script.contains(QStringLiteral("'I': 'card-info'")));
    // O 打开当前牌组的选项面板。
    QVERIFY(script.contains(QStringLiteral("'o': 'deck-options'")));
    QVERIFY(script.contains(QStringLiteral("'O': 'deck-options'")));
    // Ctrl+Alt+N 忘记当前卡（重置为新卡）。
    QVERIFY(script.contains(QStringLiteral("'forget-card'")));
    QVERIFY(script.contains(QStringLiteral("event.ctrlKey && event.altKey")));
    // Ctrl+Alt+E 复制当前笔记到新增笔记编辑器。
    QVERIFY(script.contains(QStringLiteral("'copy-note'")));
    // Ctrl+Delete 删除当前笔记。
    QVERIFY(script.contains(QStringLiteral("'delete-note'")));
    QVERIFY(script.contains(QStringLiteral("event.key === 'Delete'")));
    // Ctrl+Alt+I 上一张卡信息。
    QVERIFY(script.contains(QStringLiteral("'previous-card-info'")));
    // E 编辑当前笔记。
    QVERIFY(script.contains(QStringLiteral("'e': 'edit-note'")));
    QVERIFY(script.contains(QStringLiteral("'E': 'edit-note'")));
    // Shift+A 切换自动前进（预设驱动的翻面/评分）。
    QVERIFY(script.contains(QStringLiteral("'A': 'toggle-auto-advance'")));
    // V 重播最近录音，Shift+V 录制/停止并回放。
    QVERIFY(script.contains(QStringLiteral("'v': 'replay-voice'")));
    QVERIFY(script.contains(QStringLiteral("'V': 'record-voice'")));
    // 这些键同样必须在输入控件里让位给 type-answer。
    QVERIFY(script.contains(QStringLiteral("isContentEditable")));
}

QTEST_GUILESS_MAIN(TestReviewShortcut)
#include "tst_reviewshortcut.moc"
