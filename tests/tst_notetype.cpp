#include <QtTest>

#include <QDir>
#include <QFileInfo>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B54 gate: note type management. The codec tests drive the full
// Notetype↔wire round trip (fields, templates, configs, the unknown `other`
// bytes) plus NotetypeId / StockNotetype / generic.Json / OpChangesWithId. The
// real-dll test reads a stock type, renames a field and writes it back through
// update_notetype, then creates and removes a stock clone.

namespace {

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    return fromEnv.isEmpty() ? QStringLiteral(ANKI_CXX_DLL_DEFAULT) : fromEnv;
}

QString freshDir(const QString &name)
{
    QString base = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (base.isEmpty()) {
        base = QDir::tempPath() + QStringLiteral("/anki-qt-notetype-collection");
    }
    const QString dir = base + QStringLiteral("/") + name;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

} // namespace

class TestNotetype : public QObject
{
    Q_OBJECT

private slots:
    void codecNotetypeRoundTrip();
    void codecSmallRequests();
    void backendRoundTripsNotetype();
    void backendAddsAndRemovesStock();
};

void TestNotetype::codecNotetypeRoundTrip()
{
    NotetypeData input;
    input.id = 42;
    input.name = QStringLiteral("Custom Type");
    input.kind = 1;
    input.sortFieldIdx = 1;
    input.css = QStringLiteral(".card { color: red; }");
    input.latexPre = QStringLiteral("\\documentclass{article}");
    input.latexPost = QStringLiteral("\\end{document}");
    input.latexSvg = true;
    input.originalStockKind = 2;
    input.originalId = 7;
    input.hasOriginalId = true;
    input.other = QByteArray("\x08\x96\x01", 3);

    NotetypeFieldData field0;
    field0.ord = 0;
    field0.name = QStringLiteral("Front");
    field0.fontName = QStringLiteral("Arial");
    field0.fontSize = 20;
    field0.rtl = true;
    field0.description = QStringLiteral("front description");
    input.fields.push_back(field0);

    NotetypeFieldData field1;
    field1.ord = 1;
    field1.name = QStringLiteral("Back");
    field1.sticky = true;
    field1.plainText = true;
    field1.collapsed = true;
    field1.excludeFromSearch = true;
    field1.id = 99;
    field1.hasId = true;
    field1.tag = 3;
    field1.hasTag = true;
    field1.preventDeletion = true;
    field1.other = QByteArray("\x08\x01", 2);
    input.fields.push_back(field1);

    NotetypeTemplateData templ;
    templ.ord = 0;
    templ.name = QStringLiteral("Card 1");
    templ.qFormat = QStringLiteral("{{Front}}");
    templ.aFormat = QStringLiteral("{{FrontSide}}\n\n<hr id=answer>\n\n{{Back}}");
    templ.qFormatBrowser = QStringLiteral("{{Front}}");
    templ.aFormatBrowser = QStringLiteral("{{Back}}");
    templ.targetDeckId = 5;
    templ.browserFontName = QStringLiteral("Helvetica");
    templ.browserFontSize = 12;
    templ.id = 11;
    templ.hasId = true;
    templ.other = QByteArray("\x08\x00", 2);
    input.templates.push_back(templ);

    QString error;
    const QByteArray wire = ankodec::encodeNotetype(input);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const NotetypeData out = ankodec::decodeNotetype(wire, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QCOMPARE(out.id, input.id);
    QCOMPARE(out.name, input.name);
    QCOMPARE(out.kind, input.kind);
    QCOMPARE(out.sortFieldIdx, input.sortFieldIdx);
    QCOMPARE(out.css, input.css);
    QCOMPARE(out.latexPre, input.latexPre);
    QCOMPARE(out.latexPost, input.latexPost);
    QCOMPARE(out.latexSvg, input.latexSvg);
    QCOMPARE(out.originalStockKind, input.originalStockKind);
    QCOMPARE(out.originalId, input.originalId);
    QCOMPARE(out.hasOriginalId, input.hasOriginalId);
    QCOMPARE(out.other, input.other);
    QCOMPARE(out.fields.size(), input.fields.size());
    QCOMPARE(out.templates.size(), input.templates.size());
    for (int i = 0; i < input.fields.size(); ++i) {
        QCOMPARE(out.fields[i].ord, input.fields[i].ord);
        QCOMPARE(out.fields[i].name, input.fields[i].name);
        QCOMPARE(out.fields[i].sticky, input.fields[i].sticky);
        QCOMPARE(out.fields[i].rtl, input.fields[i].rtl);
        QCOMPARE(out.fields[i].fontName, input.fields[i].fontName);
        QCOMPARE(out.fields[i].fontSize, input.fields[i].fontSize);
        QCOMPARE(out.fields[i].description, input.fields[i].description);
        QCOMPARE(out.fields[i].plainText, input.fields[i].plainText);
        QCOMPARE(out.fields[i].collapsed, input.fields[i].collapsed);
        QCOMPARE(out.fields[i].excludeFromSearch, input.fields[i].excludeFromSearch);
        QCOMPARE(out.fields[i].id, input.fields[i].id);
        QCOMPARE(out.fields[i].hasId, input.fields[i].hasId);
        QCOMPARE(out.fields[i].tag, input.fields[i].tag);
        QCOMPARE(out.fields[i].hasTag, input.fields[i].hasTag);
        QCOMPARE(out.fields[i].preventDeletion, input.fields[i].preventDeletion);
        QCOMPARE(out.fields[i].other, input.fields[i].other);
    }
    for (int i = 0; i < input.templates.size(); ++i) {
        QCOMPARE(out.templates[i].ord, input.templates[i].ord);
        QCOMPARE(out.templates[i].name, input.templates[i].name);
        QCOMPARE(out.templates[i].qFormat, input.templates[i].qFormat);
        QCOMPARE(out.templates[i].aFormat, input.templates[i].aFormat);
        QCOMPARE(out.templates[i].qFormatBrowser, input.templates[i].qFormatBrowser);
        QCOMPARE(out.templates[i].aFormatBrowser, input.templates[i].aFormatBrowser);
        QCOMPARE(out.templates[i].targetDeckId, input.templates[i].targetDeckId);
        QCOMPARE(out.templates[i].browserFontName, input.templates[i].browserFontName);
        QCOMPARE(out.templates[i].browserFontSize, input.templates[i].browserFontSize);
        QCOMPARE(out.templates[i].id, input.templates[i].id);
        QCOMPARE(out.templates[i].hasId, input.templates[i].hasId);
        QCOMPARE(out.templates[i].other, input.templates[i].other);
    }

    // An id of 0 is the add path; it must be elided so add allocates one.
    NotetypeData add = input;
    add.id = 0;
    add.originalId = 0;
    add.hasOriginalId = false;
    const QByteArray addWire = ankodec::encodeNotetype(add);
    ankiwire::Reader reader(addWire);
    bool sawId = false;
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(reader.error()));
        if (tag->first == 1) {
            sawId = true;
        }
        QVERIFY2(reader.skip(tag->second), qPrintable(reader.error()));
    }
    QVERIFY(!sawId);
}

void TestNotetype::codecSmallRequests()
{
    QString error;

    QByteArray idWire = ankodec::encodeNotetypeId(123);
    ankiwire::Reader idReader(idWire);
    const auto idTag = idReader.nextTag();
    QVERIFY2(idTag.has_value(), qPrintable(idReader.error()));
    QCOMPARE(idTag->first, 1);
    const auto idValue = idReader.readVarint();
    QVERIFY2(idValue.has_value(), qPrintable(idReader.error()));
    QCOMPARE(static_cast<qint64>(*idValue), qint64(123));

    QByteArray stockWire = ankodec::encodeStockNotetype(4);
    ankiwire::Reader stockReader(stockWire);
    const auto stockTag = stockReader.nextTag();
    QVERIFY2(stockTag.has_value(), qPrintable(stockReader.error()));
    QCOMPARE(stockTag->first, 1);
    const auto stockValue = stockReader.readVarint();
    QVERIFY2(stockValue.has_value(), qPrintable(stockReader.error()));
    QCOMPARE(static_cast<int>(*stockValue), 4);

    // generic.Json { bytes json = 1; } writes the payload even when empty.
    QByteArray jsonWire = ankodec::encodeJson(QByteArray());
    QVERIFY(!jsonWire.isEmpty());
    ankiwire::Reader jsonReader(jsonWire);
    const auto jsonTag = jsonReader.nextTag();
    QVERIFY2(jsonTag.has_value(), qPrintable(jsonReader.error()));
    QCOMPARE(jsonTag->first, 1);

    // OpChangesWithId { OpChanges changes = 1; int64 id = 2; }
    QByteArray reply;
    ankiwire::appendMessage(reply, 1, QByteArray("\x08\x01", 2));
    ankiwire::appendInt64(reply, 2, 555);
    QCOMPARE(ankodec::decodeOpChangesWithId(reply, &error), qint64(555));
    QVERIFY2(error.isEmpty(), qPrintable(error));
}

void TestNotetype::backendRoundTripsNotetype()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    const QString dir = freshDir(QStringLiteral("collection"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    const auto counts = backend.notetypeUseCounts(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(counts.size() >= 2, "fresh collection returned fewer than two note types");
    const qint64 id = counts.first().id;

    NotetypeData original = backend.notetype(id, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!original.name.isEmpty(), "note type has no name");
    QVERIFY2(!original.fields.isEmpty(), "note type has no fields");
    QVERIFY2(!original.templates.isEmpty(), "note type has no templates");

    NotetypeData edited = original;
    edited.name = QStringLiteral("B54 renamed type");
    edited.fields[0].name = QStringLiteral("B54 front field");
    QVERIFY2(backend.updateNotetype(edited, &error), qPrintable(error));

    const NotetypeData reloaded = backend.notetype(id, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(reloaded.name, edited.name);
    QCOMPARE(reloaded.fields[0].name, edited.fields[0].name);
    QCOMPARE(reloaded.fields.size(), original.fields.size());
    QCOMPARE(reloaded.templates.size(), original.templates.size());
    QCOMPARE(reloaded.css, original.css);

    backend.shutdown();
}

void TestNotetype::backendAddsAndRemovesStock()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    const QString dir = freshDir(QStringLiteral("stock"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    const QStringList before = [&]() {
        QStringList names;
        for (const auto &nt : backend.notetypeNames(&error)) {
            names << nt.name;
        }
        return names;
    }();
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const qint64 newId = backend.addStockNotetype(0, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(newId > 0, "add_stock returned no id");

    const NotetypeData created = backend.notetype(newId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!created.fields.isEmpty(), "created stock type has no fields");
    QVERIFY2(!backend.notetypeNames(&error).isEmpty(), qPrintable(error));

    QVERIFY2(backend.removeNotetype(newId, &error), qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const auto after = backend.notetypeNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    for (const auto &nt : after) {
        QVERIFY2(nt.id != newId, "removed note type is still listed");
    }
    QCOMPARE(after.size(), before.size());

    backend.shutdown();
}

QTEST_MAIN(TestNotetype)
#include "tst_notetype.moc"
