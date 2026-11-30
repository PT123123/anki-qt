#include <QtTest>

#include <QDir>
#include <QFileInfo>

#include "anki_backend.h"
#include "flaglabels.h"

// B34 · 卡片旗帜名称门。
//
// 官方把旗帜名存在集合配置的 `flagLabels` 键里，值是一个 {"1":…,"7":…} 的
// JSON 对象；缺失或空串回退到默认名。这一层要过真实 anki_cxx.dll：手写的
// protobuf 必须让后端真的把配置写进集合、再读回来。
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
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-flaglabels-collection");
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

} // namespace

class TestFlagLabels : public QObject
{
    Q_OBJECT

private slots:
    void defaultsAreSevenNamedFlags();
    void freshCollectionReturnsDefaults();
    void customLabelsRoundTripThroughTheCollection();
    void blankLabelFallsBackToDefault();
    void rejectsWrongLength();
};

void TestFlagLabels::defaultsAreSevenNamedFlags()
{
    const QStringList labels = defaultFlagLabels();
    QCOMPARE(labels.size(), 7);
    for (const QString &label : labels) {
        QVERIFY(!label.isEmpty());
    }
    QCOMPARE(labels.first(), QStringLiteral("红旗"));
    QCOMPARE(labels.last(), QStringLiteral("紫旗"));
}

void TestFlagLabels::freshCollectionReturnsDefaults()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(startBackend(backend, &error), qPrintable(error));

    const QStringList labels = loadFlagLabels(&backend, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(labels, defaultFlagLabels());

    backend.shutdown();
}

void TestFlagLabels::customLabelsRoundTripThroughTheCollection()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(startBackend(backend, &error), qPrintable(error));

    const QStringList custom = {
        QStringLiteral("重要"), QStringLiteral("待办"), QStringLiteral("语言"),
        QStringLiteral("项目"), QStringLiteral("灵感"), QStringLiteral("存档"),
        QStringLiteral("稍后"),
    };
    QVERIFY2(saveFlagLabels(&backend, custom, &error), qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const QStringList loaded = loadFlagLabels(&backend, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(loaded, custom);

    backend.shutdown();
}

void TestFlagLabels::blankLabelFallsBackToDefault()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(startBackend(backend, &error), qPrintable(error));

    const QStringList defaults = defaultFlagLabels();
    QStringList custom = {
        QStringLiteral("重要"), QStringLiteral("待办"), QString(),
        QStringLiteral("项目"), QStringLiteral("灵感"), QStringLiteral("存档"),
        QStringLiteral("稍后"),
    };
    QVERIFY2(saveFlagLabels(&backend, custom, &error), qPrintable(error));

    const QStringList loaded = loadFlagLabels(&backend, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(loaded.at(0), QStringLiteral("重要"));
    // 空串那一项没写进配置，读回来是默认的「绿旗」
    QCOMPARE(loaded.at(2), defaults.at(2));

    backend.shutdown();
}

void TestFlagLabels::rejectsWrongLength()
{
    AnkiBackend backend;
    QString error;
    QVERIFY2(startBackend(backend, &error), qPrintable(error));

    QStringList six = defaultFlagLabels();
    six.removeLast();
    QVERIFY(!saveFlagLabels(&backend, six, &error));
    QVERIFY(!error.isEmpty());

    backend.shutdown();
}

QTEST_GUILESS_MAIN(TestFlagLabels)
#include "tst_flaglabels.moc"
