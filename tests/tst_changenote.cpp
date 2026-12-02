#include <QtTest>

#include <QDir>
#include <QFileInfo>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B52 gate: changing a note's note type. The wire test pins the "-1 means
// blank" mapping (including a literal 0 mapping, which must not be elided), and
// the real-dll test drives get_change_notetype_info → change_notetype and reads
// the new type back through notes get_note.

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
        base = QDir::tempPath() + QStringLiteral("/anki-qt-changenote-collection");
    }
    const QString dir = base + QStringLiteral("/") + name;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

QVector<int> readInt32Field(ankiwire::Reader &reader, int wireType)
{
    QVector<int> out;
    if (wireType == 0) {
        const auto value = reader.readVarint();
        if (value.has_value()) {
            out.push_back(static_cast<int32_t>(static_cast<uint32_t>(*value)));
        }
        return out;
    }
    const auto packed = reader.readLengthDelimited();
    if (!packed.has_value()) {
        return out;
    }
    ankiwire::Reader nested(*packed);
    while (!nested.atEnd()) {
        const auto value = nested.readVarint();
        if (!value.has_value()) {
            break;
        }
        out.push_back(static_cast<int32_t>(static_cast<uint32_t>(*value)));
    }
    return out;
}

} // namespace

class TestChangeNote : public QObject
{
    Q_OBJECT

private slots:
    void codecEncodesMappingIncludingZeroAndMinusOne();
    void codecDecodesChangeNotetypeInfo();
    void backendChangesNotetypeRoundTrip();
};

void TestChangeNote::codecEncodesMappingIncludingZeroAndMinusOne()
{
    ChangeNotetypeInfo info;
    info.oldNotetypeId = 1;
    info.newNotetypeId = 2;
    info.currentSchema = 18;
    info.oldNotetypeName = QStringLiteral("Basic");
    info.isCloze = false;
    info.newFields = {0, -1};
    info.newTemplates = {-1};

    const QByteArray request = ankodec::encodeChangeNotetype({10, 11}, info);
    ankiwire::Reader reader(request);
    QVector<qint64> noteIds;
    QVector<int> fields;
    QVector<int> templates;
    qint64 oldId = 0;
    qint64 newId = 0;
    qint64 schema = 0;
    QString oldName;
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(reader.error()));
        if (tag->first == 1 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            noteIds.push_back(static_cast<qint64>(*value));
        } else if (tag->first == 2) {
            fields += readInt32Field(reader, tag->second);
        } else if (tag->first == 3) {
            templates += readInt32Field(reader, tag->second);
        } else if (tag->first == 4 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            oldId = static_cast<qint64>(*value);
        } else if (tag->first == 5 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            newId = static_cast<qint64>(*value);
        } else if (tag->first == 6 && tag->second == 0) {
            const auto value = reader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            schema = static_cast<qint64>(*value);
        } else if (tag->first == 7 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(reader.error()));
            oldName = QString::fromUtf8(*value);
        } else {
            QVERIFY2(reader.skip(tag->second), qPrintable(reader.error()));
        }
    }
    QCOMPARE(noteIds, QVector<qint64>({10, 11}));
    // A mapping of 0 is meaningful and must survive; -1 must round-trip as -1.
    QCOMPARE(fields, QVector<int>({0, -1}));
    QCOMPARE(templates, QVector<int>({-1}));
    QCOMPARE(oldId, qint64(1));
    QCOMPARE(newId, qint64(2));
    QCOMPARE(schema, qint64(18));
    QCOMPARE(oldName, QStringLiteral("Basic"));
}

void TestChangeNote::codecDecodesChangeNotetypeInfo()
{
    QByteArray input;
    QByteArray packedFields;
    ankiwire::appendVarint(packedFields, 0);
    ankiwire::appendVarint(packedFields, static_cast<quint64>(static_cast<qint64>(-1)));
    ankiwire::appendTag(input, 2, 2);
    ankiwire::appendVarint(input, static_cast<quint64>(packedFields.size()));
    input.append(packedFields);
    QByteArray packedTemplates;
    ankiwire::appendVarint(packedTemplates, 0);
    ankiwire::appendTag(input, 3, 2);
    ankiwire::appendVarint(input, static_cast<quint64>(packedTemplates.size()));
    input.append(packedTemplates);
    ankiwire::appendInt64(input, 4, 1);
    ankiwire::appendInt64(input, 5, 2);
    ankiwire::appendInt64(input, 6, 18);
    ankiwire::appendString(input, 7, QStringLiteral("Basic"));

    QByteArray reply;
    ankiwire::appendString(reply, 1, QStringLiteral("Front"));
    ankiwire::appendString(reply, 1, QStringLiteral("Back"));
    ankiwire::appendString(reply, 2, QStringLiteral("Card 1"));
    ankiwire::appendString(reply, 3, QStringLiteral("Front"));
    ankiwire::appendString(reply, 3, QStringLiteral("Extra"));
    ankiwire::appendString(reply, 4, QStringLiteral("Card 1"));
    ankiwire::appendMessage(reply, 5, input);
    ankiwire::appendString(reply, 6, QStringLiteral("Basic"));

    QString error;
    const ChangeNotetypeInfo info = ankodec::decodeChangeNotetypeInfo(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(info.oldFieldNames, QStringList({QStringLiteral("Front"), QStringLiteral("Back")}));
    QCOMPARE(info.oldTemplateNames, QStringList({QStringLiteral("Card 1")}));
    QCOMPARE(info.newFieldNames, QStringList({QStringLiteral("Front"), QStringLiteral("Extra")}));
    QCOMPARE(info.newTemplateNames, QStringList({QStringLiteral("Card 1")}));
    QCOMPARE(info.oldNotetypeId, qint64(1));
    QCOMPARE(info.newNotetypeId, qint64(2));
    QCOMPARE(info.currentSchema, qint64(18));
    QCOMPARE(info.oldNotetypeName, QStringLiteral("Basic"));
    QCOMPARE(info.newFields, QVector<int>({0, -1}));
    QCOMPARE(info.newTemplates, QVector<int>({0}));
}

void TestChangeNote::backendChangesNotetypeRoundTrip()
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

    const auto notetypes = backend.notetypeNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(notetypes.size() >= 2, "fresh collection has fewer than two note types");
    // Pick the first pair; a fresh collection ships Basic + Basic (and reversed) + Cloze.
    const qint64 oldId = notetypes.first().id;
    qint64 newId = 0;
    for (const auto &nt : notetypes) {
        if (nt.id != oldId) {
            newId = nt.id;
            break;
        }
    }
    QVERIFY2(newId > 0, "no second note type");

    const QStringList oldFields = backend.notetypeFieldNames(oldId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!oldFields.isEmpty(), "old note type has no fields");

    const auto decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList values;
    for (int i = 0; i < oldFields.size(); ++i) {
        values << QStringLiteral("change note field %1").arg(i);
    }
    values[0] = QStringLiteral("B52 change marker");
    const qint64 noteId = backend.addNote(oldId, decks.first().id, values, &error);
    QVERIFY2(noteId > 0, qPrintable(error));

    ChangeNotetypeInfo info = backend.changeNotetypeInfo(oldId, newId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!info.newFieldNames.isEmpty(), "backend returned no field mapping");
    QVERIFY2(!info.newFields.isEmpty(), "backend returned no suggested fields");
    QVERIFY2(info.oldNotetypeId == oldId, "info old notetype id mismatch");
    QVERIFY2(info.newNotetypeId == newId, "info new notetype id mismatch");

    QVERIFY2(backend.changeNotetype({noteId}, info, &error), qPrintable(error));
    const NoteData changed = backend.note(noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(changed.notetypeId, newId);

    backend.shutdown();
}

QTEST_MAIN(TestChangeNote)
#include "tst_changenote.moc"
