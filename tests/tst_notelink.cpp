#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QFileInfo>

#include "anki_backend.h"
#include "card_host.h"
#include "notelink.h"

// 双链（笔记级 wikilink）门：解析与消息解码是纯函数；链路图要过真实
// anki_cxx.dll（出链/回链都靠 Anki 原生搜索解析标题）；卡面脚本要在真实
// WebView2 里点一次，回读 postMessage 的内容。
namespace {

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    if (!fromEnv.isEmpty()) {
        return fromEnv;
    }
    return QStringLiteral(ANKI_CXX_DLL_DEFAULT);
}

QString collectionDir()
{
    QString dir = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (dir.isEmpty()) {
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-notelink-collection");
    }
    QDir parent(QFileInfo(dir).absolutePath());
    if (parent.exists(dir)) {
        // 只删自己的集合目录：删 parent 会把整个构建目录（out/build）抹掉。
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

} // namespace

class TestNoteLink : public QObject
{
    Q_OBJECT

private slots:
    void targetsAreParsedWithAliasesAndDeduped();
    void digitTargetsStayCardLinks();
    void decoderAcceptsOnlyOurMessage();
    void graphResolvesOutgoingAndBacklinksThroughTheRealBackend();
    void faceScriptTurnsTitleLinksIntoClickableAnchors();
};

void TestNoteLink::targetsAreParsedWithAliasesAndDeduped()
{
    QCOMPARE(noteLinkTargets(QStringLiteral("见 [[甲]] 与 [[乙]]")),
             QStringList({QStringLiteral("甲"), QStringLiteral("乙")}));
    // 别名只是显示文字，链接目标仍是标题
    QCOMPARE(noteLinkTargets(QStringLiteral("[[甲|显示文字]]")), QStringList({QStringLiteral("甲")}));
    // 大小写不敏感去重（"甲" 与 "a" 是两个不同目标）
    QCOMPARE(noteLinkTargets(QStringLiteral("[[甲]] [[甲]] [[a]]")),
             QStringList({QStringLiteral("甲"), QStringLiteral("a")}));
    // 多个字段合并
    QCOMPARE(noteLinkTargets(QStringList({QStringLiteral("[[甲]]"), QStringLiteral("[[乙]] [[甲]]")})),
             QStringList({QStringLiteral("甲"), QStringLiteral("乙")}));
    // 未闭合与空目标都不算
    QVERIFY(noteLinkTargets(QStringLiteral("[[未闭合")).isEmpty());
    QVERIFY(noteLinkTargets(QStringLiteral("[[]]")).isEmpty());
    QVERIFY(noteLinkTargets(QStringLiteral("[[   ]]")).isEmpty());
    QVERIFY(noteLinkTargets(QString()).isEmpty());
}

void TestNoteLink::digitTargetsStayCardLinks()
{
    // 纯数字目标是卡片 ID 链接（B16 负责），这里必须原样放过，
    // 否则两条笔记会同时被两种语义抢走。
    QVERIFY(noteLinkTargets(QStringLiteral("[[1793887430884]]")).isEmpty());
    QVERIFY(noteLinkTargets(QStringLiteral("[[42|别名]]")).isEmpty());
    QCOMPARE(noteLinkTargets(QStringLiteral("[[甲]] [[1793887430884]]")),
             QStringList({QStringLiteral("甲")}));
}

void TestNoteLink::decoderAcceptsOnlyOurMessage()
{
    QString title;
    QVERIFY(decodeNoteLinkMessage(QStringLiteral(R"({"type":"anki-notelink","title":"甲"})"), &title));
    QCOMPARE(title, QStringLiteral("甲"));
    // 空格要裁掉
    QVERIFY(decodeNoteLinkMessage(QStringLiteral(R"({"type":"anki-notelink","title":" 甲 "})"), &title));
    QCOMPARE(title, QStringLiteral("甲"));

    QVERIFY(!decodeNoteLinkMessage(QStringLiteral(R"({"type":"anki-cardlink","cardId":"42"})"), &title));
    QVERIFY(!decodeNoteLinkMessage(QStringLiteral(R"({"type":"anki-notelink"})"), &title));
    QVERIFY(!decodeNoteLinkMessage(QStringLiteral(R"({"type":"anki-notelink","title":"  "})"), &title));
    QVERIFY(!decodeNoteLinkMessage(QStringLiteral("not json"), &title));
}

void TestNoteLink::graphResolvesOutgoingAndBacklinksThroughTheRealBackend()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    const QStringList fieldNames = backend.notetypeFieldNames(notetypeId, &error);
    QVERIFY2(error.isEmpty() && fieldNames.size() >= 2, qPrintable(error));
    const auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty() && !decks.isEmpty(), qPrintable(error));
    const qint64 deckId = decks.first().id;

    const auto addNote = [&](const QString &title, const QString &body) {
        QStringList fields;
        fields << title;
        for (int i = 1; i < fieldNames.size(); ++i) {
            fields << (i == 1 ? body : QStringLiteral("占位"));
        }
        return backend.addNote(notetypeId, deckId, fields, &error);
    };

    // 甲 ← 乙 ← 丙：乙指向甲，丙指向乙
    const qint64 jia = addNote(QStringLiteral("双链甲"), QStringLiteral("甲的内容"));
    QVERIFY2(jia > 0, qPrintable(error));
    const qint64 yi = addNote(QStringLiteral("双链乙"), QStringLiteral("乙提到 [[双链甲]]"));
    QVERIFY2(yi > 0, qPrintable(error));
    const qint64 bing = addNote(QStringLiteral("双链丙"), QStringLiteral("丙提到 [[双链乙]]"));
    QVERIFY2(bing > 0, qPrintable(error));

    // 按标题找笔记
    QCOMPARE(noteIdByTitle(&backend, QStringLiteral("双链甲"), &error), jia);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    // 大小写不敏感（中文没有大小写，用一个带拉丁字母的标题验证）
    const qint64 latin = addNote(QStringLiteral("NoteLatin"), QStringLiteral("内容"));
    QVERIFY2(latin > 0, qPrintable(error));
    QCOMPARE(noteIdByTitle(&backend, QStringLiteral("notelatin"), &error), latin);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(noteIdByTitle(&backend, QStringLiteral("不存在的标题"), &error), Q_INT64_C(0));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    // 乙的图谱：出链到甲（乙写了 [[双链甲]]），回链来自丙（丙写了 [[双链乙]]）
    const QVector<NoteLink> graph = noteLinkGraph(&backend, yi, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    bool outgoingToJia = false;
    bool backlinkFromBing = false;
    for (const NoteLink &link : graph) {
        if (link.noteId == jia && link.outgoing) {
            outgoingToJia = true;
            QVERIFY(!link.title.isEmpty());
        }
        if (link.noteId == bing && link.backlink) {
            backlinkFromBing = true;
            QVERIFY(!link.title.isEmpty());
        }
        QVERIFY(link.noteId != yi);
    }
    QVERIFY2(outgoingToJia, "乙没有出链到甲");
    QVERIFY2(backlinkFromBing, "丙没有回链到乙");

    // 甲的图谱：只有回链（来自乙），没有出链
    const QVector<NoteLink> jiaGraph = noteLinkGraph(&backend, jia, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(jiaGraph.size(), 1);
    QCOMPARE(jiaGraph.first().noteId, yi);
    QVERIFY(jiaGraph.first().backlink);
    QVERIFY(!jiaGraph.first().outgoing);

    // 没有双链的笔记图谱是空的
    const qint64 lonely = addNote(QStringLiteral("孤岛笔记"), QStringLiteral("没有链接"));
    QVERIFY2(lonely > 0, qPrintable(error));
    QVERIFY(noteLinkGraph(&backend, lonely, &error).isEmpty());
    QVERIFY2(error.isEmpty(), qPrintable(error));

    backend.shutdown();
}

void TestNoteLink::faceScriptTurnsTitleLinksIntoClickableAnchors()
{
    CardHost host;
    QString failure;
    QObject::connect(&host, &CardHost::failedToInitialize, this,
                     [&failure](const QString &message) { failure = message; });
    host.resize(640, 400);
    host.show();
    QVERIFY2(host.waitUntilReady(90000), qPrintable(failure));

    QString received;
    QObject::connect(&host, &CardHost::webMessageReceived, this,
                     [&received](const QString &json) { received = json; });

    host.setHtml(QStringLiteral(
        "<!doctype html><html><head><meta charset=\"utf-8\"></head><body>"
        "<div id=\"qa\">见 [[双链甲]] 与 [[双链乙|别名乙]]，以及 [[1793887430884]]，还有 [[2026 计划]]</div>"
        "<script>") + noteLinkMarkersScript() + QStringLiteral("</script></body></html>"));

    QString json;
    QString error;
    bool domUp = false;
    for (int attempt = 0; attempt < 300 && !domUp; ++attempt) {
        if (host.evalJs(QStringLiteral("document.querySelectorAll('.qt-notelink').length"), &json, &error)) {
            domUp = (json == QStringLiteral("3"));
        } else {
            QFAIL(qPrintable(QStringLiteral("evalJs failed: %1").arg(error)));
        }
        if (!domUp) {
            QTest::qWait(50);
        }
    }
    QVERIFY2(domUp, qPrintable(QStringLiteral("expected 3 note links, got %1").arg(json)));

    // 标题链接变成可点的锚点，数字链接原样留着（那是卡片 ID 的地盘）
    QVERIFY(host.evalJs(QStringLiteral("document.querySelector('.qt-notelink').textContent"), &json, &error));
    QCOMPARE(json, QStringLiteral("\"双链甲\""));
    QVERIFY(host.evalJs(QStringLiteral("document.querySelectorAll('.qt-notelink')[1].textContent"), &json, &error));
    QCOMPARE(json, QStringLiteral("\"别名乙\""));
    // 以数字开头的标题仍是笔记双链，只有“纯数字”才让给卡片链接。
    QVERIFY(host.evalJs(QStringLiteral("document.querySelectorAll('.qt-notelink')[2].textContent"), &json, &error));
    QCOMPARE(json, QStringLiteral("\"2026 计划\""));
    QVERIFY(host.evalJs(QStringLiteral("document.getElementById('qa').textContent"), &json, &error));
    QVERIFY2(json.contains(QStringLiteral("[[1793887430884]]")), qPrintable(json));

    // 点一下必须把标题原样送回宿主
    QVERIFY(host.evalJs(QStringLiteral("document.querySelector('.qt-notelink').click()"), &json, &error));
    for (int attempt = 0; attempt < 100 && received.isEmpty(); ++attempt) {
        QTest::qWait(50);
    }
    QVERIFY2(!received.isEmpty(), "click produced no web message");
    QString title;
    QVERIFY2(decodeNoteLinkMessage(received, &title), qPrintable(received));
    QCOMPARE(title, QStringLiteral("双链甲"));
}

QTEST_MAIN(TestNoteLink)
#include "tst_notelink.moc"
