#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B53 gate: JSON "notes" import (39/9) and the missing-media note actions.
// The wire test pins generic.String{val=1}; the real-dll test imports a small
// notes file and proves check_media surfaces the note that references a missing
// sound, plus that tagging those notes works.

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
        base = QDir::tempPath() + QStringLiteral("/anki-qt-mediajson-collection");
    }
    const QString dir = base + QStringLiteral("/") + name;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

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

class TestMediaJson : public QObject
{
    Q_OBJECT

private slots:
    void codecEncodesImportJsonFile();
    void codecDecodesPackedMissingMediaNotes();
    void backendImportsJsonAndFindsMissingMedia();
};

void TestMediaJson::codecEncodesImportJsonFile()
{
    const QByteArray request = ankodec::encodeImportJsonFile(QStringLiteral("C:/tmp/notes.json"));
    ankiwire::Reader reader(request);
    QString path;
    bool sawPath = false;
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(reader.error()));
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            path = QString::fromUtf8(*value);
            sawPath = true;
        } else {
            QVERIFY2(reader.skip(tag->second), qPrintable(reader.error()));
        }
    }
    QVERIFY(sawPath);
    QCOMPARE(path, QStringLiteral("C:/tmp/notes.json"));
}

void TestMediaJson::codecDecodesPackedMissingMediaNotes()
{
    // Prost packs repeated int64, so missing_media_notes normally arrives as a
    // single length-delimited blob (field 3, wire type 2).
    QByteArray reply;
    ankiwire::appendString(reply, 2, QStringLiteral("gone.mp3"));
    QByteArray packed;
    ankiwire::appendVarint(packed, 1234);
    ankiwire::appendVarint(packed, 5678);
    ankiwire::appendBytes(reply, 3, packed);
    ankiwire::appendBool(reply, 5, true);

    QString error;
    const MediaCheckData data = ankodec::decodeCheckMedia(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(data.missing, QStringList{QStringLiteral("gone.mp3")});
    QCOMPARE(data.missingMediaNotes, (QVector<qint64>{1234, 5678}));
    QVERIFY(data.haveTrash);
}

void TestMediaJson::backendImportsJsonAndFindsMissingMedia()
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

    QStringList fields;
    const qint64 notetypeId = findNormalNotetype(backend, &fields, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(notetypeId > 0, "no non-cloze note type in the fresh collection");
    const auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!decks.isEmpty(), "fresh collection has no deck");

    QStringList values;
    for (int i = 0; i < fields.size(); ++i) {
        values << QStringLiteral("media json field %1").arg(i);
    }
    values[0] = QStringLiteral("B53 missing [sound:definitely-missing.mp3]");
    const qint64 noteId = backend.addNote(notetypeId, decks.first().id, values, &error);
    QVERIFY2(noteId > 0, qPrintable(error));

    // check_media must report the missing sound and the note that references it.
    const MediaCheckData media = backend.checkMedia(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(media.missing.contains(QStringLiteral("definitely-missing.mp3")),
             qPrintable(media.missing.join(QLatin1Char(','))));
    QVERIFY2(media.missingMediaNotes.contains(noteId), "missing-media note id not reported");

    // The UI's "tag them" action is just add_note_tags on those ids.
    QVERIFY2(backend.addNoteTags(media.missingMediaNotes, QStringLiteral("缺失媒体文件"), &error),
             qPrintable(error));
    const NoteData tagged = backend.note(noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(tagged.tags.contains(QStringLiteral("缺失媒体文件")),
             qPrintable(tagged.tags.join(QLatin1Char(','))));

    // JSON import: one note into the very notetype/deck the collection has.
    const QString notetypeName = backend.notetypeNames(&error).first().name;
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QJsonArray fieldArray;
    for (int i = 0; i < fields.size(); ++i) {
        fieldArray.append(i == 0 ? QStringLiteral("B53 JSON imported marker")
                                 : QStringLiteral("json field %1").arg(i));
    }
    QJsonArray tags;
    tags.append(QStringLiteral("importedjson"));
    QJsonObject note;
    note.insert(QStringLiteral("fields"), fieldArray);
    note.insert(QStringLiteral("tags"), tags);
    note.insert(QStringLiteral("notetype"), notetypeName);
    note.insert(QStringLiteral("deck"), decks.first().name);
    QJsonArray notes;
    notes.append(note);
    QJsonObject root;
    root.insert(QStringLiteral("notes"), notes);
    const QString jsonPath = dir + QStringLiteral("/notes.json");
    QFile file(jsonPath);
    QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "cannot write the JSON fixture");
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    file.close();

    const ImportLogCounts counts = backend.importJsonFile(jsonPath, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(counts.newNotes, 1);
    QVERIFY2(backend.searchNotes(QStringLiteral("tag:importedjson"), &error).size() == 1,
             "imported note not searchable by its tag");

    // A missing file must surface an error rather than a silent empty import.
    const ImportLogCounts missing = backend.importJsonFile(dir + QStringLiteral("/nope.json"),
                                                           &error);
    QVERIFY2(!error.isEmpty(), "missing JSON file was accepted");
    QCOMPARE(missing.total(), 0);

    backend.shutdown();
}

QTEST_MAIN(TestMediaJson)
#include "tst_mediajson.moc"
