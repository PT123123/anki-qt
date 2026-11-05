// Gate for the Card IR sidecar store.
//
// The store is the piece that makes the IR ship with the collection without
// touching the database schema, the apkg format or the sync protocol, so the
// properties that matter are: atomic replace, corruption detection, staleness
// detection and a clean fallback when something is wrong.

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "card_ir_store.h"

using namespace anki::ir;

class TestCardIrStore : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void writesAndReadsBack();
    void rejectsInvalidIr();
    void detectsDamagedIr();
    void detectsStaleTemplate();
    void detectsStaleCss();
    void missingIrCountsAsStale();
    void replacesAtomically();
    void storesAssetsByContent();
    void reportsSize();
    void cleansUpTemporaries();
    void keepsSidecarOutOfTheCollection();

private:
    static QByteArray validIr(const QString &templateSha, const QString &cssSha);
    QTemporaryDir m_dir;
};

QByteArray TestCardIrStore::validIr(const QString &templateSha, const QString &cssSha)
{
    QJsonObject source;
    source.insert(QStringLiteral("template_sha256"), templateSha);
    source.insert(QStringLiteral("css_sha256"), cssSha);
    QJsonObject root;
    root.insert(QStringLiteral("ir_version"), QStringLiteral("0.1.0"));
    root.insert(QStringLiteral("card_id"), 1706102393680.0);
    root.insert(QStringLiteral("notetype"), QStringLiteral("JLPT-NEW"));
    root.insert(QStringLiteral("source"), source);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void TestCardIrStore::initTestCase()
{
    QVERIFY(m_dir.isValid());
}

void TestCardIrStore::writesAndReadsBack()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    const QByteArray ir = validIr(QStringLiteral("a"), QStringLiteral("b"));
    QString error;
    QVERIFY2(store.writeIr(1706102393680LL, ir, &error), qPrintable(error));
    QVERIFY(store.hasIr(1706102393680LL));

    QByteArray read;
    QVERIFY2(store.readIr(1706102393680LL, &read, &error), qPrintable(error));
    QCOMPARE(read, ir);
}

void TestCardIrStore::rejectsInvalidIr()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QVERIFY(!store.writeIr(1LL, QByteArray("{not json"), &error));
    QVERIFY(!error.isEmpty());
    // A rejected IR must not leave anything behind.
    QVERIFY(!store.hasIr(1LL));

    // An IR of a future version is refused as well: the reviewer would not
    // know how to read it.
    QJsonObject root;
    root.insert(QStringLiteral("ir_version"), QStringLiteral("9.9.9"));
    QVERIFY(!store.writeIr(2LL, QJsonDocument(root).toJson(), &error));
    QVERIFY(!store.hasIr(2LL));
}

void TestCardIrStore::detectsDamagedIr()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QVERIFY(store.writeIr(3LL, validIr(QStringLiteral("a"), QStringLiteral("b")), &error));

    // Corrupt the file behind the store's back.
    QFile file(store.irPath(3LL));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("{ truncated");
    file.close();

    QByteArray read;
    QVERIFY(!store.readIr(3LL, &read, &error));
    QVERIFY(error.contains(QStringLiteral("damaged")));
}

void TestCardIrStore::detectsStaleTemplate()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QVERIFY(store.writeIr(4LL, validIr(QStringLiteral("template-v1"), QStringLiteral("css-v1")),
                          &error));

    QVERIFY(!store.isStale(4LL, QStringLiteral("template-v1"), QStringLiteral("css-v1"), &error));
    QVERIFY(store.isStale(4LL, QStringLiteral("template-v2"), QStringLiteral("css-v1"), &error));
}

void TestCardIrStore::detectsStaleCss()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QVERIFY(store.writeIr(5LL, validIr(QStringLiteral("template-v1"), QStringLiteral("css-v1")),
                          &error));
    QVERIFY(store.isStale(5LL, QStringLiteral("template-v1"), QStringLiteral("css-v2"), &error));
}

void TestCardIrStore::missingIrCountsAsStale()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QVERIFY(store.isStale(404LL, QStringLiteral("t"), QStringLiteral("c"), &error));
}

void TestCardIrStore::replacesAtomically()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QVERIFY(store.writeIr(6LL, validIr(QStringLiteral("a"), QStringLiteral("b")), &error));
    QVERIFY(store.writeIr(6LL, validIr(QStringLiteral("c"), QStringLiteral("d")), &error));

    QByteArray read;
    QVERIFY(store.readIr(6LL, &read, &error));
    const QJsonObject source =
        QJsonDocument::fromJson(read).object().value(QStringLiteral("source")).toObject();
    QCOMPARE(source.value(QStringLiteral("template_sha256")).toString(), QStringLiteral("c"));

    // No temporary leftovers for this card.
    const QString cards = QDir(store.rootPath()).filePath(QStringLiteral("cards"));
    const auto files = QDir(cards).entryList(QDir::Files | QDir::NoDotAndDotDot);
    QVERIFY(files.contains(QStringLiteral("6.json")));
    for (const QString &file : files) {
        QVERIFY2(!file.startsWith(QStringLiteral(".tmp")), qPrintable(file));
    }
}

void TestCardIrStore::storesAssetsByContent()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QString sha1;
    QString sha2;
    const QByteArray data("<svg xmlns='http://www.w3.org/2000/svg'/>");
    QVERIFY2(store.writeAsset(data, &sha1, &error), qPrintable(error));
    QVERIFY(store.writeAsset(data, &sha2, &error));
    QCOMPARE(sha1, sha2);
    QCOMPARE(sha1.size(), 64);
    QVERIFY(QFileInfo::exists(store.assetPath(sha1)));
}

void TestCardIrStore::reportsSize()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QVERIFY(store.writeIr(7LL, validIr(QStringLiteral("a"), QStringLiteral("b")), &error));
    QVERIFY(store.totalBytes() > 0);
}

void TestCardIrStore::cleansUpTemporaries()
{
    CardIrStore store(QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b")));
    QString error;
    QVERIFY(store.writeIr(8LL, validIr(QStringLiteral("a"), QStringLiteral("b")), &error));
    const QString stray = QDir(store.rootPath()).filePath(QStringLiteral(".tmp-leftover"));
    QFile file(stray);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("junk");
    file.close();
    QCOMPARE(store.cleanUpTemporaries(), 1);
    QVERIFY(!QFileInfo::exists(stray));
}

void TestCardIrStore::keepsSidecarOutOfTheCollection()
{
    const QString collection =
        QDir(m_dir.path()).filePath(QStringLiteral("collection.anki21b"));
    CardIrStore store(collection);
    // The sidecar is a sibling of the collection, never a file inside it.
    QCOMPARE(QFileInfo(store.rootPath()).absolutePath(), QFileInfo(collection).absolutePath());
    QVERIFY(!store.rootPath().startsWith(collection));
}

QTEST_MAIN(TestCardIrStore)
#include "tst_card_ir_store.moc"
