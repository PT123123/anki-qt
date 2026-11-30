#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>

#include "anki_backend.h"
#include "savedsearch.h"

// B30 · 保存搜索 + 搜索历史门。
//
// 保存搜索走集合的 config 表（官方那个 savedFilters 键），所以这一层要过真实
// anki_cxx.dll：手写的 protobuf 请求必须让后端真的把这条搜索写进集合、再读回来。
// 搜索历史只在本机，落在临时 ini 文件里，不会碰用户的偏好。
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
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-savedsearch-collection");
    }
    // 只删自己的集合目录：删 parent 会把整个构建目录（out/build）抹掉。
    QDir dirToClean(dir);
    if (dirToClean.exists()) {
        dirToClean.removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

} // namespace

class TestSavedSearch : public QObject
{
    Q_OBJECT

private slots:
    void configKeyMatchesOfficialAnki();
    void savedSearchRoundTripsThroughTheCollection();
    void savedSearchRejectsEmptyNamesAndQueries();
    void removingAnUnknownSavedSearchIsNotAnError();
    void historyKeepsTheThirtyMostRecentEntries();
    void historyMovesRepeatedQueriesToTheFront();
    void historyIgnoresBlankQueries();
};

void TestSavedSearch::configKeyMatchesOfficialAnki()
{
    // 键名改了，官方桌面客户端和安卓版就看不到这批保存搜索了。
    QCOMPARE(SavedSearchStore::configKey(), QStringLiteral("savedFilters"));
}

void TestSavedSearch::savedSearchRoundTripsThroughTheCollection()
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

    SavedSearchStore store(&backend);

    // 刚建好的集合里没有这个键：这是正常状态，不是错误。
    QVERIFY2(store.load(&error).isEmpty(), qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QVERIFY2(store.save(QStringLiteral("我的待办"), QStringLiteral("tag:todo"), &error), qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(store.save(QStringLiteral("日语"), QStringLiteral("deck:日语"), &error), qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const QMap<QString, QString> saved = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(saved.size(), 2);
    QCOMPARE(saved.value(QStringLiteral("我的待办")), QStringLiteral("tag:todo"));
    QCOMPARE(saved.value(QStringLiteral("日语")), QStringLiteral("deck:日语"));

    // 同名覆盖：名字不变，查询串换掉
    QVERIFY2(store.save(QStringLiteral("日语"), QStringLiteral("deck:日语 tag:重要"), &error), qPrintable(error));
    const QMap<QString, QString> updated = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(updated.size(), 2);
    QCOMPARE(updated.value(QStringLiteral("日语")), QStringLiteral("deck:日语 tag:重要"));

    // 名字前后空格不该进键里
    QVERIFY2(store.save(QStringLiteral("  带空格  "), QStringLiteral("deck:*"), &error), qPrintable(error));
    const QMap<QString, QString> trimmed = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(trimmed.contains(QStringLiteral("带空格")));
    QVERIFY(!trimmed.contains(QStringLiteral("  带空格  ")));

    // 删一条，剩下的还在
    QVERIFY2(store.remove(QStringLiteral("我的待办"), &error), qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const QMap<QString, QString> afterRemove = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(afterRemove.size(), 2);
    QVERIFY(!afterRemove.contains(QStringLiteral("我的待办")));
    QVERIFY(afterRemove.contains(QStringLiteral("日语")));

    backend.shutdown();
}

void TestSavedSearch::savedSearchRejectsEmptyNamesAndQueries()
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

    SavedSearchStore store(&backend);
    QVERIFY(!store.save(QStringLiteral("名字"), QStringLiteral("   "), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!store.save(QStringLiteral("   "), QStringLiteral("deck:*"), &error));
    QVERIFY(!error.isEmpty());
    // 空名称没被写进去
    QVERIFY2(store.load(&error).isEmpty(), qPrintable(error));

    backend.shutdown();
}

void TestSavedSearch::removingAnUnknownSavedSearchIsNotAnError()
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

    SavedSearchStore store(&backend);
    QVERIFY2(store.remove(QStringLiteral("从来没保存过"), &error), qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    backend.shutdown();
}

void TestSavedSearch::historyKeepsTheThirtyMostRecentEntries()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SearchHistory history(dir.filePath(QStringLiteral("history.ini")));

    QVERIFY(history.load().isEmpty());

    for (int i = 1; i <= 35; ++i) {
        history.push(QStringLiteral("查询 %1").arg(i));
    }
    const QStringList entries = history.load();
    QCOMPARE(entries.size(), SearchHistory::kMaxEntries);
    // 最近使用在前
    QCOMPARE(entries.first(), QStringLiteral("查询 35"));
    QCOMPARE(entries.last(), QStringLiteral("查询 6"));
    // 被挤出去的是最旧的 5 条
    for (int i = 1; i <= 5; ++i) {
        QVERIFY(!entries.contains(QStringLiteral("查询 %1").arg(i)));
    }
}

void TestSavedSearch::historyMovesRepeatedQueriesToTheFront()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SearchHistory history(dir.filePath(QStringLiteral("history.ini")));

    history.push(QStringLiteral("deck:*"));
    history.push(QStringLiteral("tag:重要"));
    history.push(QStringLiteral("is:due"));

    QStringList entries = history.load();
    QCOMPARE(entries.size(), 3);
    QCOMPARE(entries.first(), QStringLiteral("is:due"));

    // 重复的搜索移到最前，而不是多出一条
    history.push(QStringLiteral("deck:*"));
    entries = history.load();
    QCOMPARE(entries.size(), 3);
    QCOMPARE(entries.first(), QStringLiteral("deck:*"));
    QCOMPARE(entries.at(1), QStringLiteral("is:due"));

    // 搜索本身不区分大小写，所以去重也忽略大小写
    history.push(QStringLiteral("DECK:*"));
    entries = history.load();
    QCOMPARE(entries.size(), 3);
    QCOMPARE(entries.first(), QStringLiteral("DECK:*"));
    QCOMPARE(entries.count(QStringLiteral("deck:*")), 0);

    history.clear();
    QVERIFY(history.load().isEmpty());
}

void TestSavedSearch::historyIgnoresBlankQueries()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SearchHistory history(dir.filePath(QStringLiteral("history.ini")));

    history.push(QStringLiteral("   "));
    history.push(QString());
    QVERIFY(history.load().isEmpty());

    history.push(QStringLiteral("  deck:*  "));
    // 两边空白都裁掉
    QCOMPARE(history.load(), QStringList({QStringLiteral("deck:*")}));
}

QTEST_GUILESS_MAIN(TestSavedSearch)
#include "tst_savedsearch.moc"
