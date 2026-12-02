#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>

#include "anki_backend.h"
#include "card_host.h"
#include "proto_wire.h"
#include "sched_codec.h"
#include "typeanswer.h"

// B55 gate: the typing-answer shell logic (marker parsing, question/answer
// substitution, page-message contract) plus the two rslib services it depends
// on, exercised through the real dll.

namespace {

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    return fromEnv.isEmpty() ? QStringLiteral(ANKI_CXX_DLL_DEFAULT) : fromEnv;
}

QString collectionDir()
{
    QString dir = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (dir.isEmpty()) {
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-typeanswer-collection");
    }
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

QMap<int, QByteArray> readFields(const QByteArray &message)
{
    QMap<int, QByteArray> fields;
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                break;
            }
            fields.insert(tag->first, *value);
        } else if (!reader.skip(tag->second)) {
            break;
        }
    }
    return fields;
}

bool containsVarintField(const QByteArray &message, int field)
{
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (tag->first == field && tag->second == 0) {
            return reader.readVarint().has_value();
        }
        if (!reader.skip(tag->second)) {
            return false;
        }
    }
    return false;
}

quint64 varintField(const QByteArray &message, int field)
{
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return 0;
        }
        if (tag->first == field && tag->second == 0) {
            const auto value = reader.readVarint();
            return value ? *value : 0;
        }
        if (!reader.skip(tag->second)) {
            return 0;
        }
    }
    return 0;
}

} // namespace

class TestTypeAnswer : public QObject
{
    Q_OBJECT

private slots:
    void markerParsingAndMessageContract();
    void questionAndAnswerSubstitution();
    void flagShortcutKeysAndScriptGuards();
    void wireEncodesCompareAndCloze();
    void backendComparesAnswerAndExtractsCloze();
};

void TestTypeAnswer::markerParsingAndMessageContract()
{
    const TypeAnswerSpec plain = parseTypeAnswerMarker(QStringLiteral("a [[type:Front]] b"));
    QVERIFY(plain.present);
    QVERIFY(!plain.cloze);
    QVERIFY(plain.combining);
    QCOMPARE(plain.fieldName, QStringLiteral("Front"));

    const TypeAnswerSpec cloze = parseTypeAnswerMarker(QStringLiteral("[[type:cloze:Text]]"));
    QVERIFY(cloze.present);
    QVERIFY(cloze.cloze);
    QVERIFY(cloze.combining);
    QCOMPARE(cloze.fieldName, QStringLiteral("Text"));

    const TypeAnswerSpec nc = parseTypeAnswerMarker(QStringLiteral("[[type:nc:Text]]"));
    QVERIFY(nc.present);
    QVERIFY(!nc.cloze);
    QVERIFY(!nc.combining);
    QCOMPARE(nc.fieldName, QStringLiteral("Text"));

    QVERIFY(!parseTypeAnswerMarker(QStringLiteral("no marker here")).present);

    QString action;
    QString value;
    QVERIFY(decodeTypeAnswerMessage(
        QStringLiteral(R"({"type":"anki-type-answer","action":"focus"})"), &action, &value));
    QCOMPARE(action, QStringLiteral("focus"));
    QVERIFY(decodeTypeAnswerMessage(
        QStringLiteral(R"({"type":"anki-type-answer","action":"input","value":"abc"})"),
        &action, &value));
    QCOMPARE(action, QStringLiteral("input"));
    QCOMPARE(value, QStringLiteral("abc"));
    QVERIFY(decodeTypeAnswerMessage(
        QStringLiteral(R"({"type":"anki-type-answer","action":"submit","value":""})"),
        &action, &value));
    QCOMPARE(action, QStringLiteral("submit"));
    QVERIFY(value.isEmpty());

    // Anything else the page posts must stay out of this channel.
    QVERIFY(!decodeTypeAnswerMessage(
        QStringLiteral(R"({"type":"anki-audio","side":"q","index":0})"), &action, &value));
    QVERIFY(!decodeTypeAnswerMessage(
        QStringLiteral(R"({"type":"anki-type-answer","action":"launch"})"), &action, &value));
    QVERIFY(!decodeTypeAnswerMessage(QStringLiteral("not json"), &action, &value));

    const QString script = typeAnswerScript();
    QVERIFY(script.contains(QStringLiteral("'typeans'")));
    QVERIFY(script.contains(QStringLiteral("focusin")));
    QVERIFY(script.contains(QStringLiteral("Enter")));
    const QString clozeScript = clozeRevealScript();
    QVERIFY(clozeScript.contains(QStringLiteral("data-cloze")));
    QVERIFY(clozeScript.contains(QStringLiteral("cloze-revealed")));
}

void TestTypeAnswer::questionAndAnswerSubstitution()
{
    const QString question =
        typeAnswerQuestionHtml(QStringLiteral("before [[type:Front]] after"),
                               QStringLiteral("Noto O'Brien"), 22);
    QVERIFY(!question.contains(QStringLiteral("[[type:")));
    QVERIFY(question.contains(QStringLiteral("id=\"typeans\"")));
    QVERIFY(question.contains(QStringLiteral("font-size:22px")));
    // Apostrophes in a note-type font name must not break out of the attribute.
    QVERIFY(question.contains(QStringLiteral("O&#39;Brien")) || question.contains(QStringLiteral("O'Brien")));

    QCOMPARE(removeTypeAnswerMarker(QStringLiteral("a [[type:Front]] b")), QStringLiteral("a  b"));

    const QString comparison =
        QStringLiteral("<code id=typeans><span class=typeGood>12</span>"
                       "<span class=typeBad>3</span></code>");
    const QString answer = typeAnswerAnswerHtml(
        QStringLiteral("front<hr id=answer><div>[[type:Front]]</div>"), comparison,
        QStringLiteral("Arial"), 20);
    QVERIFY(!answer.contains(QStringLiteral("[[type:")));
    QVERIFY(answer.contains(QStringLiteral("id=typeans")));
    QVERIFY(answer.contains(QStringLiteral("<hr id=answer>")));
    QVERIFY(answer.indexOf(QStringLiteral("<hr id=answer>"))
            < answer.indexOf(QStringLiteral("id=typeans")));

    // The marker lived only in {{FrontSide}}; aqt keeps the original instead of
    // duplicating the diff after the separator.
    const QString frontSideOnly = QStringLiteral("front<hr id=answer>back");
    QCOMPARE(typeAnswerAnswerHtml(frontSideOnly, comparison, QStringLiteral("Arial"), 20),
             frontSideOnly);
}

void TestTypeAnswer::flagShortcutKeysAndScriptGuards()
{
    // Ctrl+digit sets a flag; 0 clears it. The numpad must behave like the
    // main row — the bridge is the only place that can see those key codes.
    for (int digit = 0; digit <= 7; ++digit) {
        QCOMPARE(flagShortcutForKey('0' + digit, true, false, false), digit);
        QCOMPARE(flagShortcutForKey(0x60 + digit, true, false, false), digit);
    }
    QCOMPARE(flagShortcutForKey('8', true, false, false), -1);
    QCOMPARE(flagShortcutForKey('1', false, false, false), -1);
    // Ctrl+Shift+digit is browser zoom; Ctrl+Alt+digit belongs to the shell.
    QCOMPARE(flagShortcutForKey('1', true, false, true), -1);
    QCOMPARE(flagShortcutForKey('1', true, true, false), -1);
    QCOMPARE(flagShortcutForKey(0x74, true, false, false), -1); // F5

    const QString script = typeAnswerScript();
    // IME: Enter that confirms a candidate (isComposing / legacy keyCode 229)
    // must not be treated as "submit the answer".
    QVERIFY(script.contains(QStringLiteral("isComposing")));
    QVERIFY(script.contains(QStringLiteral("229")));
    // Escape blurs the field so focusout re-enables the shell shortcuts.
    QVERIFY(script.contains(QStringLiteral("Escape")));
    QVERIFY(script.contains(QStringLiteral("blur")));

    // Every marker on the face is replaced, not only the first occurrence.
    const QString twice = typeAnswerQuestionHtml(
        QStringLiteral("[[type:Front]] and [[type:Front]]"), QString(), 0);
    QVERIFY(!twice.contains(QStringLiteral("[[type:")));
    QCOMPARE(twice.count(QStringLiteral("id=\"typeans\"")), 2);
}

void TestTypeAnswer::wireEncodesCompareAndCloze()
{
    // An empty provided answer is meaningful ("typed nothing"), so field 2 must
    // stay on the wire instead of being elided like an unset proto3 string.
    const QByteArray compare = ankodec::encodeCompareAnswer(
        QStringLiteral("expected"), QString(), false);
    const auto compareFields = readFields(compare);
    QCOMPARE(compareFields.value(1), QByteArray("expected"));
    QVERIFY(compareFields.contains(2));
    QCOMPARE(compareFields.value(2), QByteArray());
    QVERIFY(!compareFields.contains(3));

    const QByteArray withCombining = ankodec::encodeCompareAnswer(
        QStringLiteral("e"), QStringLiteral("p"), true);
    QVERIFY(containsVarintField(withCombining, 3));

    const QByteArray cloze = ankodec::encodeExtractClozeForTyping(
        QStringLiteral("a {{c1::b}} c"), 2);
    const auto clozeFields = readFields(cloze);
    QCOMPARE(clozeFields.value(1), QByteArray("a {{c1::b}} c"));
    QCOMPARE(varintField(cloze, 2), 2ULL);
}

void TestTypeAnswer::backendComparesAnswerAndExtractsCloze()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll),
             qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    const QString diff = backend.compareAnswer(QStringLiteral("123"),
                                               QStringLiteral("12x"), true, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(diff.contains(QStringLiteral("id=typeans")), qPrintable(diff));
    QVERIFY2(diff.contains(QStringLiteral("typeGood")), qPrintable(diff));
    QVERIFY2(diff.contains(QStringLiteral("typeBad")), qPrintable(diff));

    const QString cloze = backend.extractClozeForTyping(
        QStringLiteral("before {{c1::middle}} after"), 1, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(cloze, QStringLiteral("middle"));

    const QString missing = backend.extractClozeForTyping(
        QStringLiteral("before {{c1::middle}} after"), 2, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(missing.isEmpty(), qPrintable(missing));

    backend.shutdown();
}

QTEST_MAIN(TestTypeAnswer)
#include "tst_typeanswer.moc"
