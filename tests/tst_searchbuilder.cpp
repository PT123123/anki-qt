#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>

#include "anki_backend.h"
#include "searchbuilder.h"

// B31 · 搜索构造器门。
//
// 条件 → JSON 树是纯函数，不需要后端；JSON 树 → 搜索串这一步必须过真实
// anki_cxx.dll：手写的 JSON 要真的变成官方 SearchNode，再由 rslib 的
// build_search_string 生成字符串。字段通配符转义、旗标「任意 = NOT flag:0」
// 这些规则都在 rslib 里，这里只确认我们喂进去的树走到了那条通路。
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
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-searchbuilder-collection");
    }
    // 只删自己的集合目录：删 parent 会把整个构建目录（out/build）抹掉。
    QDir dirToClean(dir);
    if (dirToClean.exists()) {
        dirToClean.removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

bool startBackend(AnkiBackend &backend, QString *error)
{
    const QString dll = dllPath();
    if (!QFileInfo::exists(dll)) {
        if (error) {
            *error = QStringLiteral("backend dll not built: %1").arg(dll);
        }
        return false;
    }
    if (!backend.load(dll, error)) {
        return false;
    }
    const QString dir = collectionDir();
    return backend.start(dir + QStringLiteral("/collection.anki2"),
                         dir + QStringLiteral("/media"),
                         dir + QStringLiteral("/media.db"), error);
}

QString buildQuery(AnkiBackend &backend, const QVector<SearchCondition> &conditions, QString *error)
{
    return backend.buildSearchString(searchTreeFromConditions(conditions), error);
}

SearchCondition condition(SearchCondition::Kind kind)
{
    SearchCondition c;
    c.kind = kind;
    return c;
}

} // namespace

class TestSearchBuilder : public QObject
{
    Q_OBJECT

private slots:
    void emptyConditionListHasNoTree();
    void textConditionBecomesParsableTextNode();
    void nameConditionsKeepTheirKindAndName();
    void stateAndFlagConditionsMapToEnums();
    void ratedAndDateConditionsCarryTheirNumbers();
    void fieldConditionMapsModeAndName();
    void negatedConditionWrapsChild();
    void orJoinSplitsIntoGroups();
    void rslibBuildsTheStringForSimpleConditions();
    void rslibEscapesFieldWildcards();
    void rslibNegatesWithMinus();
};

void TestSearchBuilder::emptyConditionListHasNoTree()
{
    QVERIFY(searchTreeFromConditions({}).isEmpty());
}

void TestSearchBuilder::textConditionBecomesParsableTextNode()
{
    SearchCondition c = condition(SearchCondition::Kind::Text);
    c.text = QStringLiteral("is:due prop:ivl>21");
    const QJsonObject node = c.toJson();
    QCOMPARE(node.value(QStringLiteral("kind")).toString(), QStringLiteral("text"));
    QCOMPARE(node.value(QStringLiteral("text")).toString(), c.text);
}

void TestSearchBuilder::nameConditionsKeepTheirKindAndName()
{
    const QVector<QPair<SearchCondition::Kind, QString>> cases = {
        {SearchCondition::Kind::Tag, QStringLiteral("tag")},
        {SearchCondition::Kind::Deck, QStringLiteral("deck")},
        {SearchCondition::Kind::Notetype, QStringLiteral("notetype")},
    };
    for (const auto &pair : cases) {
        SearchCondition c = condition(pair.first);
        c.text = QStringLiteral("Default");
        const QJsonObject node = c.toJson();
        QCOMPARE(node.value(QStringLiteral("kind")).toString(), pair.second);
        QCOMPARE(node.value(QStringLiteral("name")).toString(), QStringLiteral("Default"));
    }
}

void TestSearchBuilder::stateAndFlagConditionsMapToEnums()
{
    for (int i = 0; i < 6; ++i) {
        SearchCondition c = condition(SearchCondition::Kind::State);
        c.number = i;
        const QJsonObject node = c.toJson();
        QCOMPARE(node.value(QStringLiteral("kind")).toString(), QStringLiteral("state"));
        QVERIFY(node.value(QStringLiteral("state")).isString());
        QVERIFY(!node.value(QStringLiteral("state")).toString().isEmpty());
    }

    SearchCondition f = condition(SearchCondition::Kind::Flag);
    f.number = 2;
    const QJsonObject flagNode = f.toJson();
    QCOMPARE(flagNode.value(QStringLiteral("kind")).toString(), QStringLiteral("flag"));
    QCOMPARE(flagNode.value(QStringLiteral("flag")).toInt(), 2);
}

void TestSearchBuilder::ratedAndDateConditionsCarryTheirNumbers()
{
    SearchCondition rated = condition(SearchCondition::Kind::Rated);
    rated.number = 30;
    rated.secondary = QStringLiteral("3");
    const QJsonObject ratedNode = rated.toJson();
    QCOMPARE(ratedNode.value(QStringLiteral("kind")).toString(), QStringLiteral("rated"));
    QCOMPARE(ratedNode.value(QStringLiteral("days")).toInt(), 30);
    QCOMPARE(ratedNode.value(QStringLiteral("rating")).toInt(), 3);

    const QVector<QPair<SearchCondition::Kind, QString>> dated = {
        {SearchCondition::Kind::Added, QStringLiteral("added")},
        {SearchCondition::Kind::Edited, QStringLiteral("edited")},
        {SearchCondition::Kind::Introduced, QStringLiteral("introduced")},
        {SearchCondition::Kind::DueInDays, QStringLiteral("dueInDays")},
    };
    for (const auto &pair : dated) {
        SearchCondition c = condition(pair.first);
        c.number = 7;
        const QJsonObject node = c.toJson();
        QCOMPARE(node.value(QStringLiteral("kind")).toString(), pair.second);
        QCOMPARE(node.value(QStringLiteral("days")).toInt(), 7);
    }

    SearchCondition dueOnDay = condition(SearchCondition::Kind::DueOnDay);
    dueOnDay.number = -1;
    const QJsonObject dueNode = dueOnDay.toJson();
    QCOMPARE(dueNode.value(QStringLiteral("kind")).toString(), QStringLiteral("dueOnDay"));
    QCOMPARE(dueNode.value(QStringLiteral("day")).toInt(), -1);
}

void TestSearchBuilder::fieldConditionMapsModeAndName()
{
    const QVector<QPair<int, QString>> modes = {
        {0, QStringLiteral("normal")},
        {1, QStringLiteral("regex")},
        {2, QStringLiteral("nocombining")},
    };
    for (const auto &pair : modes) {
        SearchCondition c = condition(SearchCondition::Kind::Field);
        c.secondary = QStringLiteral("Front");
        c.text = QStringLiteral("cat");
        c.mode = pair.first;
        const QJsonObject node = c.toJson();
        QCOMPARE(node.value(QStringLiteral("kind")).toString(), QStringLiteral("field"));
        QCOMPARE(node.value(QStringLiteral("name")).toString(), QStringLiteral("Front"));
        QCOMPARE(node.value(QStringLiteral("text")).toString(), QStringLiteral("cat"));
        QCOMPARE(node.value(QStringLiteral("mode")).toString(), pair.second);
    }
}

void TestSearchBuilder::negatedConditionWrapsChild()
{
    SearchCondition c = condition(SearchCondition::Kind::Deck);
    c.text = QStringLiteral("Default");
    c.negate = true;
    const QJsonObject root = searchTreeFromConditions({c});
    QCOMPARE(root.value(QStringLiteral("kind")).toString(), QStringLiteral("negated"));
    const QJsonObject child = root.value(QStringLiteral("child")).toObject();
    QCOMPARE(child.value(QStringLiteral("kind")).toString(), QStringLiteral("deck"));
    QCOMPARE(child.value(QStringLiteral("name")).toString(), QStringLiteral("Default"));
}

void TestSearchBuilder::orJoinSplitsIntoGroups()
{
    // A AND B OR C AND D  →  (A and B) or (C and D)
    SearchCondition a = condition(SearchCondition::Kind::Tag);
    a.text = QStringLiteral("a");
    SearchCondition b = condition(SearchCondition::Kind::Tag);
    b.text = QStringLiteral("b");
    SearchCondition c = condition(SearchCondition::Kind::Tag);
    c.text = QStringLiteral("c");
    c.orJoin = true;
    SearchCondition d = condition(SearchCondition::Kind::Tag);
    d.text = QStringLiteral("d");

    const QJsonObject root = searchTreeFromConditions({a, b, c, d});
    QCOMPARE(root.value(QStringLiteral("kind")).toString(), QStringLiteral("group"));
    QCOMPARE(root.value(QStringLiteral("joiner")).toString(), QStringLiteral("or"));
    const QJsonArray segments = root.value(QStringLiteral("children")).toArray();
    QCOMPARE(segments.size(), 2);
    for (const QJsonValue &segment : segments) {
        const QJsonObject group = segment.toObject();
        QCOMPARE(group.value(QStringLiteral("kind")).toString(), QStringLiteral("group"));
        QCOMPARE(group.value(QStringLiteral("joiner")).toString(), QStringLiteral("and"));
        QCOMPARE(group.value(QStringLiteral("children")).toArray().size(), 2);
    }
}

void TestSearchBuilder::rslibBuildsTheStringForSimpleConditions()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(startBackend(backend, &error), qPrintable(error));

    // 纯文本原样透传（rslib 负责解析）
    SearchCondition text = condition(SearchCondition::Kind::Text);
    text.text = QStringLiteral("is:due");
    const QString textQuery = buildQuery(backend, {text}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(textQuery, QStringLiteral("is:due"));

    // 牌组
    SearchCondition deck = condition(SearchCondition::Kind::Deck);
    deck.text = QStringLiteral("Default");
    const QString deckQuery = buildQuery(backend, {deck}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(deckQuery, QStringLiteral("deck:Default"));

    // 标签
    SearchCondition tag = condition(SearchCondition::Kind::Tag);
    tag.text = QStringLiteral("todo");
    const QString tagQuery = buildQuery(backend, {tag}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(tagQuery, QStringLiteral("tag:todo"));

    // 状态：到期 → is:due
    SearchCondition due = condition(SearchCondition::Kind::State);
    due.number = 0;
    const QString dueQuery = buildQuery(backend, {due}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(dueQuery, QStringLiteral("is:due"));

    backend.shutdown();
}

void TestSearchBuilder::rslibEscapesFieldWildcards()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(startBackend(backend, &error), qPrintable(error));

    // 普通字段搜索里的 * 必须被转义成字面量，而不是通配符
    SearchCondition field = condition(SearchCondition::Kind::Field);
    field.secondary = QStringLiteral("Front");
    field.text = QStringLiteral("a*b");
    field.mode = 0;
    const QString query = buildQuery(backend, {field}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    // rslib 把普通字段搜索里的 * 转义成字面量
    QCOMPARE(query, QStringLiteral("Front:a\\*b"));

    backend.shutdown();
}

void TestSearchBuilder::rslibNegatesWithMinus()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(startBackend(backend, &error), qPrintable(error));

    SearchCondition deck = condition(SearchCondition::Kind::Deck);
    deck.text = QStringLiteral("Default");
    deck.negate = true;
    const QString query = buildQuery(backend, {deck}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(query, QStringLiteral("-deck:Default"));

    backend.shutdown();
}

QTEST_GUILESS_MAIN(TestSearchBuilder)
#include "tst_searchbuilder.moc"
