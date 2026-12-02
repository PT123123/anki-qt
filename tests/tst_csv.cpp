#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B45 gate: CSV request encoding plus a real export -> import round trip
// through the backend dll. The import deliberately leaves notetype/deck
// unset, exactly like the browser action, so the file's own metadata
// directives have to do the work.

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
        base = QDir::tempPath() + QStringLiteral("/anki-qt-csv-collection");
    }
    const QString dir = base + QStringLiteral("/") + name;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

/// Same probe as the editor gate: notetype names are localized, so identify a
/// non-cloze type by asking note_fields_check on a plain first field.
qint64 findNormalNotetype(AnkiBackend &backend, QStringList *fields, QString *error)
{
    const auto notetypes = backend.notetypeNames(error);
    for (const auto &nt : notetypes) {
        const QStringList candidate = backend.notetypeFieldNames(nt.id, error);
        if (!(*error).isEmpty() || candidate.isEmpty()) {
            (*error).clear();
            continue;
        }
        QStringList probe;
        for (int i = 0; i < candidate.size(); ++i) {
            probe << QStringLiteral("probe %1").arg(i);
        }
        probe[0] = QStringLiteral("probe-%1").arg(nt.id);
        if (backend.noteFieldsCheck(nt.id, probe, error) == 0) {
            *fields = candidate;
            return nt.id;
        }
        (*error).clear();
    }
    return 0;
}

} // namespace

class TestCsv : public QObject
{
    Q_OBJECT

private slots:
    void codecsEncodeCsvRequests();
    void backendCsvRoundTrips();
};

void TestCsv::codecsEncodeCsvRequests()
{
    const QByteArray metaRequest =
        ankodec::encodeCsvMetadataRequest(QStringLiteral("in.csv"), 42, 7);
    ankiwire::Reader reader(metaRequest);
    bool sawPath = false;
    bool sawNotetype = false;
    bool sawDeck = false;
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(reader.error()));
        if (tag->first == 1 && tag->second == 2) {
            const auto path = reader.readLengthDelimited();
            QVERIFY2(path.has_value(), qPrintable(reader.error()));
            sawPath = (*path).compare("in.csv") == 0;
        } else if (tag->first == 3 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            sawNotetype = *value == 42;
        } else if (tag->first == 4 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            sawDeck = *value == 7;
        } else {
            QVERIFY2(reader.skip(tag->second), qPrintable(reader.error()));
        }
    }
    QVERIFY(sawPath);
    QVERIFY(sawNotetype);
    QVERIFY(sawDeck);

    const QByteArray importRequest =
        ankodec::encodeImportCsvRequest(QStringLiteral("in.csv"), QByteArrayLiteral("\x0a\x02hi"));
    ankiwire::Reader importReader(importRequest);
    bool sawMetadata = false;
    while (!importReader.atEnd()) {
        const auto tag = importReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(importReader.error()));
        if (tag->first == 2 && tag->second == 2) {
            const auto body = importReader.readLengthDelimited();
            QVERIFY2(body.has_value(), qPrintable(importReader.error()));
            sawMetadata = *body == QByteArrayLiteral("\x0a\x02hi");
        } else {
            QVERIFY2(importReader.skip(tag->second), qPrintable(importReader.error()));
        }
    }
    QVERIFY2(sawMetadata, "ImportCsvRequest dropped the metadata sub-message");

    const QByteArray noteRequest =
        ankodec::encodeExportNoteCsvRequest(QStringLiteral("out.csv"), true, true, true, true, false);
    ankiwire::Reader noteReader(noteRequest);
    bool sawLimit = false;
    while (!noteReader.atEnd()) {
        const auto tag = noteReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(noteReader.error()));
        if (tag->first == 7 && tag->second == 2) {
            const auto body = noteReader.readLengthDelimited();
            QVERIFY2(body.has_value(), qPrintable(noteReader.error()));
            sawLimit = body->isEmpty();
        } else {
            QVERIFY2(noteReader.skip(tag->second), qPrintable(noteReader.error()));
        }
    }
    QVERIFY2(sawLimit, "whole_collection limit arm missing");

    const QByteArray cardRequest =
        ankodec::encodeExportCardCsvRequest(QStringLiteral("cards.csv"), false);
    ankiwire::Reader cardReader(cardRequest);
    bool sawCardLimit = false;
    while (!cardReader.atEnd()) {
        const auto tag = cardReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(cardReader.error()));
        if (tag->first == 3 && tag->second == 2) {
            sawCardLimit = cardReader.readLengthDelimited().has_value();
        } else {
            QVERIFY2(cardReader.skip(tag->second), qPrintable(cardReader.error()));
        }
    }
    QVERIFY2(sawCardLimit, "card export lost the whole_collection limit");
}

void TestCsv::backendCsvRoundTrips()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    const QString sourceDir = freshDir(QStringLiteral("source"));
    const QString targetDir = freshDir(QStringLiteral("target"));
    const QString notesCsv = sourceDir + QStringLiteral("/notes.csv");
    const QString cardsCsv = sourceDir + QStringLiteral("/cards.csv");

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    QVERIFY2(backend.start(sourceDir + QStringLiteral("/collection.anki2"),
                           sourceDir + QStringLiteral("/media"), sourceDir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    QStringList fields;
    const qint64 notetypeId = findNormalNotetype(backend, &fields, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(notetypeId > 0, "no non-cloze note type in the fresh collection");
    QVERIFY2(fields.size() >= 2, qPrintable(QStringLiteral("note type carries %1 fields").arg(fields.size())));

    const auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!decks.isEmpty(), "fresh collection has no deck");

    QStringList values;
    for (int i = 0; i < fields.size(); ++i) {
        values << QStringLiteral("field %1").arg(i);
    }
    values[0] = QStringLiteral("Csv marker");
    const qint64 noteId = backend.addNoteWithTags(
        notetypeId, decks.first().id, values,
        QStringList{QStringLiteral("alpha"), QStringLiteral("beta")}, &error);
    QVERIFY2(noteId > 0, qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const qint64 exported = backend.exportNoteCsv(notesCsv, true, true, true, true, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(exported, qint64(1));
    QVERIFY2(QFileInfo(notesCsv).size() > 0, "note CSV is empty");
    QVERIFY2(backend.exportCardCsv(cardsCsv, true, &error) >= 1, qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QFile file(notesCsv);
    QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
    const QByteArray csv = file.readAll();
    file.close();
    QVERIFY2(csv.contains("Csv marker"), "exported CSV lost the first field");
    QVERIFY2(csv.contains("#notetype column"), "exported CSV has no notetype column");
    QVERIFY2(csv.contains("#tags column"), "exported CSV has no tags column");

    backend.shutdown();
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    QVERIFY2(backend.start(targetDir + QStringLiteral("/collection.anki2"),
                           targetDir + QStringLiteral("/media"), targetDir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    const QByteArray metadata = backend.csvMetadata(notesCsv, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!metadata.isEmpty(), "get_csv_metadata returned nothing");

    const ImportLogCounts counts = backend.importCsv(notesCsv, metadata, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(counts.newNotes + counts.updated >= 1,
             qPrintable(QStringLiteral("import added nothing: new=%1 updated=%2 duplicate=%3")
                            .arg(counts.newNotes).arg(counts.updated).arg(counts.duplicate)));

    const QVector<qint64> cards = backend.searchCards(QStringLiteral("Csv marker"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!cards.isEmpty(), "imported note is not findable by its first field");

    const CardFullData first = backend.cardFull(cards.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(first.noteId > 0, "imported card has no note");
    const NoteData imported = backend.note(first.noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(imported.fields.value(0).contains(QStringLiteral("Csv marker")),
             qPrintable(imported.fields.value(0)));
    QVERIFY2(imported.tags.contains(QStringLiteral("alpha")), "tags column was not imported");

    backend.shutdown();
}

QTEST_MAIN(TestCsv)
#include "tst_csv.moc"
