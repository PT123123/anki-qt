#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QStringList>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B48 gate: tag maintenance (clear unused / rename prefix / reparent / tree).
// Wire codecs first, then the same operations against a real collection so the
// hierarchy and note-tag rewrites are proven end to end.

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
        base = QDir::tempPath() + QStringLiteral("/anki-qt-tags-collection");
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

const TagTreeNode *findTag(const TagTreeNode &node, const QString &name)
{
    for (const auto &child : node.children) {
        if (child.name == name) {
            return &child;
        }
        if (const TagTreeNode *nested = findTag(child, name)) {
            return nested;
        }
    }
    return nullptr;
}

} // namespace

class TestTags : public QObject
{
    Q_OBJECT

private slots:
    void codecsEncodeTagRequests();
    void codecsDecodeTagTree();
    void backendTagMaintenanceRoundTrip();
};

void TestTags::codecsEncodeTagRequests()
{
    const QByteArray rename = ankodec::encodeRenameTagsRequest(
        QStringLiteral("old"), QStringLiteral("new"));
    ankiwire::Reader renameReader(rename);
    QString current;
    QString next;
    while (!renameReader.atEnd()) {
        const auto tag = renameReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(renameReader.error()));
        if (tag->first == 1 && tag->second == 2) {
            const auto value = renameReader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(renameReader.error()));
            current = QString::fromUtf8(*value);
        } else if (tag->first == 2 && tag->second == 2) {
            const auto value = renameReader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(renameReader.error()));
            next = QString::fromUtf8(*value);
        } else {
            QVERIFY2(renameReader.skip(tag->second), qPrintable(renameReader.error()));
        }
    }
    QCOMPARE(current, QStringLiteral("old"));
    QCOMPARE(next, QStringLiteral("new"));

    const QByteArray reparent = ankodec::encodeReparentTagsRequest(
        {QStringLiteral("a"), QStringLiteral("b")}, QStringLiteral("parent"));
    ankiwire::Reader reparentReader(reparent);
    QStringList tags;
    QString parent;
    while (!reparentReader.atEnd()) {
        const auto tag = reparentReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(reparentReader.error()));
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reparentReader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(reparentReader.error()));
            tags << QString::fromUtf8(*value);
        } else if (tag->first == 2 && tag->second == 2) {
            const auto value = reparentReader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(reparentReader.error()));
            parent = QString::fromUtf8(*value);
        } else {
            QVERIFY2(reparentReader.skip(tag->second), qPrintable(reparentReader.error()));
        }
    }
    QCOMPARE(tags, QStringList({QStringLiteral("a"), QStringLiteral("b")}));
    QCOMPARE(parent, QStringLiteral("parent"));
}

void TestTags::codecsDecodeTagTree()
{
    QByteArray grandchild;
    ankiwire::appendString(grandchild, 1, QStringLiteral("leaf"));
    ankiwire::appendInt64(grandchild, 3, 2);
    ankiwire::appendBool(grandchild, 4, true);

    QByteArray child;
    ankiwire::appendString(child, 1, QStringLiteral("branch"));
    ankiwire::appendMessage(child, 2, grandchild);
    ankiwire::appendInt64(child, 3, 1);

    QByteArray root;
    ankiwire::appendString(root, 1, QStringLiteral("root"));
    ankiwire::appendMessage(root, 2, child);
    ankiwire::appendBool(root, 4, true);

    QString error;
    const TagTreeNode tree = ankodec::decodeTagTree(root, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(tree.name, QStringLiteral("root"));
    QVERIFY(tree.collapsed);
    QCOMPARE(tree.children.size(), 1);
    const TagTreeNode &branch = tree.children.first();
    QCOMPARE(branch.name, QStringLiteral("branch"));
    QCOMPARE(branch.level, uint32_t(1));
    QCOMPARE(branch.children.size(), 1);
    const TagTreeNode &leaf = branch.children.first();
    QCOMPARE(leaf.name, QStringLiteral("leaf"));
    QCOMPARE(leaf.level, uint32_t(2));
    QVERIFY(leaf.collapsed);

    QCOMPARE(ankodec::decodeTagTree(QByteArray(), &error).children.size(), 0);
    QVERIFY(error.isEmpty());
}

void TestTags::backendTagMaintenanceRoundTrip()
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
        values << QStringLiteral("field %1").arg(i);
    }
    values[0] = QStringLiteral("Tag marker");
    const qint64 noteId = backend.addNoteWithTags(
        notetypeId, decks.first().id, values,
        {QStringLiteral("alpha"), QStringLiteral("beta::child")}, &error);
    QVERIFY2(noteId > 0, qPrintable(error));

    const TagTreeNode before = backend.tagTree(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(findTag(before, QStringLiteral("beta")) != nullptr, "tag tree lost beta");
    const TagTreeNode *beta = findTag(before, QStringLiteral("beta"));
    QVERIFY2(beta != nullptr && findTag(*beta, QStringLiteral("child")) != nullptr,
             "tag tree lost beta::child");

    const qint64 renamed = backend.renameTagPrefix(
        QStringLiteral("beta"), QStringLiteral("delta"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(renamed >= 1, "rename prefix touched no notes");
    const NoteData renamedNote = backend.note(noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(renamedNote.tags.contains(QStringLiteral("delta::child")),
             qPrintable(renamedNote.tags.join(QLatin1Char(','))));
    QVERIFY2(!renamedNote.tags.contains(QStringLiteral("beta::child")), "old tag survived");

    const qint64 reparented = backend.reparentTags(
        {QStringLiteral("alpha")}, QStringLiteral("group"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(reparented >= 1, "reparent touched no notes");
    const NoteData moved = backend.note(noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(moved.tags.contains(QStringLiteral("group::alpha")),
             qPrintable(moved.tags.join(QLatin1Char(','))));

    const TagTreeNode after = backend.tagTree(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const TagTreeNode *group = findTag(after, QStringLiteral("group"));
    QVERIFY2(group != nullptr && findTag(*group, QStringLiteral("alpha")) != nullptr,
             "reparented tag is not under its new parent in the tree");

    const qint64 cleared = backend.clearUnusedTags(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(cleared >= 0);

    backend.shutdown();
}

QTEST_MAIN(TestTags)
#include "tst_tags.moc"
