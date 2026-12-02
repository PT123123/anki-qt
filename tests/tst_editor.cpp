#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B44 gate: field-editing wire helpers plus the real media/tag/NoteFieldsCheck
// round trips the editor backend entry points rely on.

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
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-editor-collection");
    }
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

QByteArray onePixelPng()
{
    return QByteArray::fromBase64(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==");
}

} // namespace

class TestEditor : public QObject
{
    Q_OBJECT

private slots:
    void codecsDecodeStringAndChecks();
    void backendFieldEditingRoundTrips();
};

void TestEditor::codecsDecodeStringAndChecks()
{
    QString error;
    QByteArray stringReply;
    ankiwire::appendString(stringReply, 1, QStringLiteral("stored.png"));
    QCOMPARE(ankodec::decodeString(stringReply, &error), QStringLiteral("stored.png"));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QByteArray checkReply;
    ankiwire::appendTag(checkReply, 1, 0);
    ankiwire::appendVarint(checkReply, 1);
    QCOMPARE(ankodec::decodeNoteFieldsCheckState(checkReply, &error), 1);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    // NORMAL is the elided proto3 default.
    QCOMPARE(ankodec::decodeNoteFieldsCheckState(QByteArray(), &error), 0);

    QByteArray tagsReply;
    ankiwire::appendString(tagsReply, 1, QStringLiteral("alpha"));
    ankiwire::appendString(tagsReply, 1, QStringLiteral("alphabet"));
    const QStringList tags = ankodec::decodeStringList(tagsReply, &error);
    QCOMPARE(tags.size(), 2);
    QVERIFY2(tags.contains(QStringLiteral("alpha")), "complete-tag reply lost 'alpha'");

    // Empty fields must stay on the wire, otherwise the field array shifts.
    const QByteArray checkRequest = ankodec::encodeNoteFieldsCheck(
        42, QStringList{QString(), QStringLiteral("second")});
    ankiwire::Reader reader(checkRequest);
    int fieldCount = 0;
    bool sawEmpty = false;
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(reader.error()));
        if (tag->first == 7 && tag->second == 2) {
            const auto text = reader.readLengthDelimited();
            QVERIFY2(text.has_value(), qPrintable(reader.error()));
            sawEmpty = sawEmpty || text->isEmpty();
            ++fieldCount;
        } else {
            QVERIFY2(reader.skip(tag->second), qPrintable(reader.error()));
        }
    }
    QCOMPARE(fieldCount, 2);
    QVERIFY2(sawEmpty, "an empty field was dropped from the request");
}

void TestEditor::backendFieldEditingRoundTrips()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    const auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!decks.isEmpty(), "fresh collection has no deck");
    const qint64 deckId = decks.first().id;

    const auto notetypes = backend.notetypeNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!notetypes.isEmpty(), "fresh collection has no note type");

    // Notetype names/order are localized, so probe the kind instead: a unique
    // first field on a Basic notetype reads back NORMAL(0), while a Cloze
    // notetype answers MISSING_CLOZE(3).
    qint64 notetypeId = 0;
    QStringList fields;
    for (const auto &nt : notetypes) {
        const QStringList candidate = backend.notetypeFieldNames(nt.id, &error);
        if (!error.isEmpty() || candidate.isEmpty()) {
            error.clear();
            continue;
        }
        QStringList probe;
        for (int i = 0; i < candidate.size(); ++i) {
            probe << QStringLiteral("probe %1").arg(i);
        }
        probe[0] = QStringLiteral("probe-%1").arg(nt.id);
        if (backend.noteFieldsCheck(nt.id, probe, &error) == 0) {
            notetypeId = nt.id;
            fields = candidate;
            break;
        }
        error.clear();
    }
    QVERIFY2(notetypeId > 0, "no non-cloze note type in the fresh collection");
    QVERIFY2(fields.size() >= 2, qPrintable(QStringLiteral("note type carries %1 fields").arg(fields.size())));

    QStringList values;
    for (int i = 0; i < fields.size(); ++i) {
        values << QStringLiteral("field %1").arg(i);
    }
    values[0] = QStringLiteral("First field text");
    const qint64 noteId = backend.addNoteWithTags(
        notetypeId, deckId, values,
        QStringList{QStringLiteral("alpha"), QStringLiteral("beta")}, &error);
    QVERIFY2(noteId > 0, qPrintable(error.isEmpty() ? QStringLiteral("addNoteWithTags returned %1").arg(noteId) : error));

    const NoteData note = backend.note(noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(note.tags.contains(QStringLiteral("alpha")), "tag alpha did not survive add_note");
    QVERIFY2(note.tags.contains(QStringLiteral("beta")), "tag beta did not survive add_note");
    QVERIFY2(note.fields.value(0).contains(QStringLiteral("First field text")),
             qPrintable(note.fields.value(0)));

    QStringList emptyFirst = values;
    emptyFirst[0] = QString();
    QCOMPARE(backend.noteFieldsCheck(notetypeId, emptyFirst, &error), 1);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(backend.noteFieldsCheck(notetypeId, values, &error), 2); // duplicate first field
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QFile media(dir + QStringLiteral("/one.png"));
    QVERIFY(media.open(QIODevice::WriteOnly));
    media.write(onePixelPng());
    media.close();
    const QString stored = backend.addMediaFromPath(media.fileName(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!stored.isEmpty(), "add_media_from_path returned no filename");
    QVERIFY2(stored.endsWith(QStringLiteral(".png")), qPrintable(stored));

    const QStringList suggestions = backend.completeTag(QStringLiteral("al"), 10, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(suggestions.contains(QStringLiteral("alpha")),
             qPrintable(QStringLiteral("complete_tag missed alpha: %1").arg(suggestions.join(','))));

    backend.shutdown();
}

QTEST_MAIN(TestEditor)
#include "tst_editor.moc"
