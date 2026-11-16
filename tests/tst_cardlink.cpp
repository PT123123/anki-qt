#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

#include "anki_backend.h"
#include "card_host.h"
#include "cardlink.h"

// B16 gate: the [[cardId]] wikilink. Three layers, all real where it matters:
// the message decoder and search-query builder as pure functions, the backlink
// query against the real anki_cxx.dll, and the face script inside a real
// WebView2 (DOM read back through ExecuteScript, click through postMessage).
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
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-cardlink-collection");
    }
    QDir parent(QFileInfo(dir).absolutePath());
    if (parent.exists(dir)) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

} // namespace

class TestCardLink : public QObject
{
    Q_OBJECT

private slots:
    void decodeAcceptsStringAndExactNumberIds();
    void decodeRejectsForeignAndMalformedMessages();
    void linkTextAndSearchQueryShape();
    void searchQueryMatchesIdAndAliasButNotLongerIds();
    void plainFieldLabelStripsHtmlAndTruncates();
    void backlinksRoundTripThroughTheRealBackend();
    void faceScriptTurnsIdLinksIntoClickableAnchors();
};

void TestCardLink::decodeAcceptsStringAndExactNumberIds()
{
    qint64 id = 0;
    QVERIFY(decodeCardLinkMessage(QStringLiteral(R"({"type":"anki-cardlink","cardId":"1793887430884"})"), &id));
    QCOMPARE(id, Q_INT64_C(1793887430884));
    QVERIFY(decodeCardLinkMessage(QStringLiteral(R"({"type":"anki-cardlink","cardId":42})"), &id));
    QCOMPARE(id, Q_INT64_C(42));
}

void TestCardLink::decodeRejectsForeignAndMalformedMessages()
{
    qint64 id = -1;
    const QStringList rejected = {
        QStringLiteral("not json"),
        QStringLiteral(R"([1,2,3])"),
        QStringLiteral(R"({"type":"anki-audio","side":"q","index":0})"),
        QStringLiteral(R"({"type":"anki-cardlink"})"),
        QStringLiteral(R"({"type":"anki-cardlink","cardId":"abc"})"),
        QStringLiteral(R"({"type":"anki-cardlink","cardId":"0"})"),
        QStringLiteral(R"({"type":"anki-cardlink","cardId":"-5"})"),
        QStringLiteral(R"({"type":"anki-cardlink","cardId":1.5})"),
        QStringLiteral(R"({"type":"anki-cardlink","cardId":null})"),
    };
    for (const QString &json : rejected) {
        QVERIFY2(!decodeCardLinkMessage(json, &id), qPrintable(json));
    }
}

void TestCardLink::linkTextAndSearchQueryShape()
{
    QCOMPARE(cardLinkText(Q_INT64_C(123)), QStringLiteral("[[123]]"));
    QCOMPARE(cardLinkSearchQuery(Q_INT64_C(123)),
             QStringLiteral("re:\"\\[\\[123(\\|[^\\]]*)?\\]\\]\""));
}

void TestCardLink::searchQueryMatchesIdAndAliasButNotLongerIds()
{
    // control: the regex must accept the plain and aliased forms…
    QString pattern = cardLinkSearchQuery(Q_INT64_C(123));
    pattern = pattern.mid(4); // strip re:"
    pattern.chop(1); // strip closing quote
    QRegularExpression re(pattern);
    QVERIFY(re.isValid());
    QVERIFY(re.match(QStringLiteral("参见 [[123]] 谢谢")).hasMatch());
    QVERIFY(re.match(QStringLiteral("[[123|别名]]")).hasMatch());
    // …and reject longer ids, prefixed ids and other cards
    QVERIFY(!re.match(QStringLiteral("[[1234]]")).hasMatch());
    QVERIFY(!re.match(QStringLiteral("[[x123]]")).hasMatch());
    QVERIFY(!re.match(QStringLiteral("[[124]]")).hasMatch());
}

void TestCardLink::plainFieldLabelStripsHtmlAndTruncates()
{
    QCOMPARE(plainFieldLabel(QStringLiteral("<b>私</b>&nbsp;わたし<br>我")),
             QStringLiteral("私 わたし 我"));
    QCOMPARE(plainFieldLabel(QStringLiteral("a&amp;b")), QStringLiteral("a&b"));
    const QString longText = QStringLiteral("字").repeated(60);
    const QString label = plainFieldLabel(longText);
    QCOMPARE(label.size(), 41); // 40 chars + ellipsis
    QVERIFY(label.endsWith(QStringLiteral("…")));
}

void TestCardLink::backlinksRoundTripThroughTheRealBackend()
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
    QVERIFY2(error.isEmpty() && !fieldNames.isEmpty(), qPrintable(error));
    const auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty() && !decks.isEmpty(), qPrintable(error));
    const qint64 deckId = decks.first().id;

    const auto addNote = [&](const QString &label, const QString &link) {
        QStringList fields;
        for (int i = 0; i < fieldNames.size(); ++i) {
            fields << (i == 0 ? label : QStringLiteral("占位"));
        }
        if (!link.isEmpty()) {
            fields[fieldNames.size() > 1 ? 1 : 0] += QStringLiteral(" ") + link;
        }
        return backend.addNote(notetypeId, deckId, fields, &error);
    };

    const qint64 targetNote = addNote(QStringLiteral("目标正面"), QString());
    QVERIFY2(targetNote > 0, qPrintable(error));
    const auto targetCards = backend.searchCards(QStringLiteral("nid:%1").arg(targetNote), &error);
    QVERIFY2(error.isEmpty() && targetCards.size() == 1, qPrintable(error));
    const qint64 targetCard = targetCards.first();

    const qint64 plainLinker = addNote(QStringLiteral("plain 链接者"),
                                       QStringLiteral("参见 [[%1]]").arg(targetCard));
    const qint64 aliasLinker = addNote(QStringLiteral("别名链接者"),
                                       QStringLiteral("[[%1|目标]]").arg(targetCard));
    // %19 would be parsed as placeholder 19 by QString::arg — build the longer id explicitly
    const qint64 longerId = addNote(QStringLiteral("更长 id"),
                                    QStringLiteral("[[%1]]").arg(QString::number(targetCard) + QLatin1Char('9')));
    QVERIFY2(plainLinker > 0 && aliasLinker > 0 && longerId > 0, qPrintable(error));

    const QVector<CardBacklink> links = cardBacklinks(&backend, targetCard, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(links.size(), 2);
    QVector<qint64> linkedNotes;
    for (const CardBacklink &entry : links) {
        QVERIFY(entry.cardId > 0);
        QVERIFY(!entry.label.isEmpty());
        linkedNotes << backend.cardFull(entry.cardId, &error).noteId;
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }
    QVERIFY(linkedNotes.contains(plainLinker));
    QVERIFY(linkedNotes.contains(aliasLinker));
    QVERIFY(!linkedNotes.contains(longerId));

    // control: a card nobody links to has no backlinks
    const auto longerCards = backend.searchCards(QStringLiteral("nid:%1").arg(longerId), &error);
    QVERIFY2(error.isEmpty() && longerCards.size() == 1, qPrintable(error));
    QVERIFY(cardBacklinks(&backend, longerCards.first(), &error).isEmpty());
    QVERIFY2(error.isEmpty(), qPrintable(error));

    backend.shutdown();
}

void TestCardLink::faceScriptTurnsIdLinksIntoClickableAnchors()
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
        "<div id=\"qa\">见 [[1793887430884]] 与 [[42|别名]]，以及 [[非数字标题]]</div>"
        "<script>") + cardLinkMarkersScript() + QStringLiteral("</script></body></html>"));

    QString json;
    QString error;
    bool domUp = false;
    for (int attempt = 0; attempt < 300 && !domUp; ++attempt) {
        if (host.evalJs(QStringLiteral("document.querySelectorAll('.qt-cardlink').length"), &json, &error)) {
            domUp = (json == QStringLiteral("2"));
        } else {
            QFAIL(qPrintable(QStringLiteral("evalJs failed: %1").arg(error)));
        }
        if (!domUp) {
            QTest::qWait(50);
        }
    }
    QVERIFY2(domUp, qPrintable(QStringLiteral("expected 2 card links, got %1").arg(json)));

    // the raw id markup is gone from the text; the non-numeric title is untouched
    QVERIFY(host.evalJs(QStringLiteral("document.getElementById('qa').textContent"), &json, &error));
    QVERIFY2(!json.contains(QStringLiteral("[[1793887430884]]")), qPrintable(json));
    QVERIFY2(json.contains(QStringLiteral("[[非数字标题]]")), qPrintable(json));
    QVERIFY(host.evalJs(QStringLiteral("document.querySelector('.qt-cardlink').textContent"), &json, &error));
    QCOMPARE(json, QStringLiteral("\"卡片 1793887430884\""));
    QVERIFY(host.evalJs(QStringLiteral("document.querySelectorAll('.qt-cardlink')[1].textContent"), &json, &error));
    QCOMPARE(json, QStringLiteral("\"别名\""));

    // a real click on the first anchor must post the exact 64-bit id back
    QVERIFY(host.evalJs(QStringLiteral("document.querySelector('.qt-cardlink').click()"), &json, &error));
    for (int attempt = 0; attempt < 100 && received.isEmpty(); ++attempt) {
        QTest::qWait(50);
    }
    QVERIFY2(!received.isEmpty(), "click produced no web message");
    qint64 id = 0;
    QVERIFY2(decodeCardLinkMessage(received, &id), qPrintable(received));
    QCOMPARE(id, Q_INT64_C(1793887430884));
}

QTEST_MAIN(TestCardLink)
#include "tst_cardlink.moc"