#include <QtTest>

#include <QDir>
#include <QFileInfo>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B50 gate: native tag find/replace (tags.find_and_replace_tag, 45/9).
// The wire test pins note_ids/search/replacement/regex/match_case and the
// "empty replacement is still emitted" rule; the real-dll test proves the
// literal, regex, case, delete and invalid-replacement arms.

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
        base = QDir::tempPath() + QStringLiteral("/anki-qt-replacetags-collection");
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

class TestReplaceTags : public QObject
{
    Q_OBJECT

private slots:
    void codecEncodesFindAndReplaceTag();
    void backendTagFindAndReplaceRoundTrip();
};

void TestReplaceTags::codecEncodesFindAndReplaceTag()
{
    const QByteArray request = ankodec::encodeFindAndReplaceTagRequest(
        {5, 7}, QStringLiteral("old"), QStringLiteral("new"), true, true);
    ankiwire::Reader reader(request);
    QVector<qint64> ids;
    QString search;
    QString replacement;
    bool regex = false;
    bool matchCase = false;
    bool replacementSeen = false;
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(reader.error()));
        if (tag->first == 1 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            ids.push_back(static_cast<qint64>(*value));
        } else if (tag->first == 2 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            search = QString::fromUtf8(*value);
        } else if (tag->first == 3 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            replacement = QString::fromUtf8(*value);
            replacementSeen = true;
        } else if (tag->first == 4 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            regex = *value != 0;
        } else if (tag->first == 5 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            matchCase = *value != 0;
        } else {
            QVERIFY2(reader.skip(tag->second), qPrintable(reader.error()));
        }
    }
    QCOMPARE(ids, QVector<qint64>({5, 7}));
    QCOMPARE(search, QStringLiteral("old"));
    QVERIFY(replacementSeen);
    QCOMPARE(replacement, QStringLiteral("new"));
    QVERIFY(regex);
    QVERIFY(matchCase);

    // An empty replacement means "delete the matching tags"; the field must
    // still be on the wire rather than elided like an unset string.
    const QByteArray deleteRequest = ankodec::encodeFindAndReplaceTagRequest(
        {}, QStringLiteral("gone"), QString(), false, false);
    ankiwire::Reader deleteReader(deleteRequest);
    bool sawEmptyReplacement = false;
    while (!deleteReader.atEnd()) {
        const auto tag = deleteReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(deleteReader.error()));
        if (tag->first == 3 && tag->second == 2) {
            const auto value = deleteReader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(deleteReader.error()));
            QVERIFY(value->isEmpty());
            sawEmptyReplacement = true;
        } else {
            QVERIFY2(deleteReader.skip(tag->second), qPrintable(deleteReader.error()));
        }
    }
    QVERIFY(sawEmptyReplacement);
}

void TestReplaceTags::backendTagFindAndReplaceRoundTrip()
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
        values << QStringLiteral("replace field %1").arg(i);
    }
    values[0] = QStringLiteral("Tag replace marker");
    const qint64 noteId = backend.addNoteWithTags(
        notetypeId, decks.first().id, values,
        {QStringLiteral("project::old"), QStringLiteral("keep")}, &error);
    QVERIFY2(noteId > 0, qPrintable(error));

    auto tagsOf = [&](qint64 nid) {
        const NoteData note = backend.note(nid, &error);
        return note.tags;
    };

    // literal replace
    qint64 changed = backend.findAndReplaceTags(
        {noteId}, QStringLiteral("old"), QStringLiteral("new"), false, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(changed, qint64(1));
    QVERIFY2(tagsOf(noteId).contains(QStringLiteral("project::new")),
             qPrintable(tagsOf(noteId).join(QLatin1Char(','))));
    QVERIFY2(tagsOf(noteId).contains(QStringLiteral("keep")), "unrelated tag was removed");

    // case-sensitive miss, then case-insensitive hit
    changed = backend.findAndReplaceTags(
        {noteId}, QStringLiteral("PROJECT::NEW"), QStringLiteral("done"), false, true, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(changed, qint64(0));
    QVERIFY2(tagsOf(noteId).contains(QStringLiteral("project::new")), "case-sensitive match fired");

    changed = backend.findAndReplaceTags(
        {noteId}, QStringLiteral("PROJECT::NEW"), QStringLiteral("done"), false, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(changed, qint64(1));
    QVERIFY2(tagsOf(noteId).contains(QStringLiteral("done")),
             qPrintable(tagsOf(noteId).join(QLatin1Char(','))));

    // regex replace
    changed = backend.findAndReplaceTags(
        {noteId}, QStringLiteral("d.ne"), QStringLiteral("regexed"), true, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(changed, qint64(1));
    QVERIFY2(tagsOf(noteId).contains(QStringLiteral("regexed")),
             qPrintable(tagsOf(noteId).join(QLatin1Char(','))));

    // empty replacement deletes the tag
    changed = backend.findAndReplaceTags(
        {noteId}, QStringLiteral("regexed"), QString(), false, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(changed, qint64(1));
    QVERIFY2(!tagsOf(noteId).contains(QStringLiteral("regexed")), "delete arm kept the tag");

    // a replacement containing a space is rejected by rslib and must not
    // change anything.
    const QStringList beforeInvalid = tagsOf(noteId);
    changed = backend.findAndReplaceTags(
        {noteId}, QStringLiteral("keep"), QStringLiteral("two words"), false, false, &error);
    QCOMPARE(changed, qint64(-1));
    QVERIFY2(!error.isEmpty(), "space-containing replacement was accepted");
    QCOMPARE(tagsOf(noteId), beforeInvalid);

    // an empty note_ids list means every note (the service's documented arm).
    const qint64 second = backend.addNoteWithTags(
        notetypeId, decks.first().id, values, {QStringLiteral("globaltest")}, &error);
    QVERIFY2(second > 0, qPrintable(error));
    changed = backend.findAndReplaceTags(
        {}, QStringLiteral("globaltest"), QStringLiteral("globaldone"), false, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(changed >= 1);
    QVERIFY2(tagsOf(second).contains(QStringLiteral("globaldone")),
             qPrintable(tagsOf(second).join(QLatin1Char(','))));

    backend.shutdown();
}

QTEST_MAIN(TestReplaceTags)
#include "tst_replacetags.moc"
