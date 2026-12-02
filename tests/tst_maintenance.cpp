#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QStringList>

#include "anki_backend.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B47 gate: collection/media maintenance wire format plus real dll coverage.
// The dll leg creates a collection, checks it, stores one unused media file,
// moves it to the media trash and restores it, scans empty cards and creates a
// backup. No media trash is emptied, so nothing is lost irreversibly.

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
        base = QDir::tempPath() + QStringLiteral("/anki-qt-maintenance-collection");
    }
    const QString dir = base + QStringLiteral("/") + name;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

} // namespace

class TestMaintenance : public QObject
{
    Q_OBJECT

private slots:
    void codecsEncodeMaintenanceRequests();
    void codecsDecodeMaintenanceReplies();
    void backendMaintenanceRoundTrip();
};

void TestMaintenance::codecsEncodeMaintenanceRequests()
{
    const QByteArray backup = ankodec::encodeCreateBackupRequest(
        QStringLiteral("C:/backups"), true, true);
    ankiwire::Reader backupReader(backup);
    bool sawFolder = false;
    bool sawForce = false;
    bool sawWait = false;
    while (!backupReader.atEnd()) {
        const auto tag = backupReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(backupReader.error()));
        if (tag->first == 1 && tag->second == 2) {
            const auto value = backupReader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(backupReader.error()));
            sawFolder = *value == QByteArrayLiteral("C:/backups");
        } else if (tag->first == 2 && tag->second == 0) {
            const auto value = backupReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(backupReader.error()));
            sawForce = *value == 1;
        } else if (tag->first == 3 && tag->second == 0) {
            const auto value = backupReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(backupReader.error()));
            sawWait = *value == 1;
        } else {
            QVERIFY2(backupReader.skip(tag->second), qPrintable(backupReader.error()));
        }
    }
    QVERIFY(sawFolder);
    QVERIFY(sawForce);
    QVERIFY(sawWait);

    const QByteArray trash = ankodec::encodeTrashMediaFilesRequest(
        QStringList{QStringLiteral("a.png"), QStringLiteral("b.mp3")});
    ankiwire::Reader trashReader(trash);
    QStringList names;
    while (!trashReader.atEnd()) {
        const auto tag = trashReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(trashReader.error()));
        if (tag->first == 1 && tag->second == 2) {
            const auto value = trashReader.readLengthDelimited();
            QVERIFY2(value.has_value(), qPrintable(trashReader.error()));
            names << QString::fromUtf8(*value);
        } else {
            QVERIFY2(trashReader.skip(tag->second), qPrintable(trashReader.error()));
        }
    }
    QCOMPARE(names, QStringList({QStringLiteral("a.png"), QStringLiteral("b.mp3")}));

    const QByteArray remove = ankodec::encodeRemoveCardsRequest({11, 22, 33});
    ankiwire::Reader removeReader(remove);
    QVector<qint64> ids;
    while (!removeReader.atEnd()) {
        const auto tag = removeReader.nextTag();
        QVERIFY2(tag.has_value(), qPrintable(removeReader.error()));
        if (tag->first == 1 && tag->second == 0) {
            const auto value = removeReader.readVarint();
            QVERIFY2(value.has_value(), qPrintable(removeReader.error()));
            ids << static_cast<qint64>(*value);
        } else {
            QVERIFY2(removeReader.skip(tag->second), qPrintable(removeReader.error()));
        }
    }
    QCOMPARE(ids, QVector<qint64>({11, 22, 33}));
}

void TestMaintenance::codecsDecodeMaintenanceReplies()
{
    QByteArray db;
    ankiwire::appendString(db, 1, QStringLiteral("problem one"));
    ankiwire::appendString(db, 1, QStringLiteral("problem two"));
    QString error;
    QCOMPARE(ankodec::decodeCheckDatabase(db, &error),
             QStringList({QStringLiteral("problem one"), QStringLiteral("problem two")}));
    QVERIFY(error.isEmpty());

    QByteArray media;
    ankiwire::appendString(media, 1, QStringLiteral("unused.png"));
    ankiwire::appendString(media, 2, QStringLiteral("missing.mp3"));
    ankiwire::appendInt64(media, 3, 9);
    ankiwire::appendString(media, 4, QStringLiteral("媒体检查完成"));
    ankiwire::appendBool(media, 5, true);
    const MediaCheckData check = ankodec::decodeCheckMedia(media, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(check.unused, QStringList({QStringLiteral("unused.png")}));
    QCOMPARE(check.missing, QStringList({QStringLiteral("missing.mp3")}));
    QCOMPARE(check.missingMediaNotes, QVector<qint64>({9}));
    QCOMPARE(check.report, QStringLiteral("媒体检查完成"));
    QVERIFY(check.haveTrash);

    QByteArray note;
    ankiwire::appendInt64(note, 1, 123);
    ankiwire::appendInt64(note, 2, 1);
    ankiwire::appendInt64(note, 2, 2);
    ankiwire::appendBool(note, 3, true);
    QByteArray report;
    ankiwire::appendString(report, 1, QStringLiteral("scan report"));
    ankiwire::appendMessage(report, 2, note);
    const EmptyCardsData scan = ankodec::decodeEmptyCards(report, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(scan.report, QStringLiteral("scan report"));
    QCOMPARE(scan.notes.size(), 1);
    QCOMPARE(scan.notes.first().noteId, qint64(123));
    QCOMPARE(scan.notes.first().cardIds, QVector<qint64>({1, 2}));
    QVERIFY(scan.notes.first().willDeleteNote);
    QCOMPARE(scan.allCardIds(), QVector<qint64>({1, 2}));

    QByteArray countReply;
    ankiwire::appendInt64(countReply, 2, 7);
    QCOMPARE(ankodec::decodeOpChangesWithCount(countReply, &error), qint64(7));
    QVERIFY(error.isEmpty());

    QVERIFY(!ankodec::decodeBool(QByteArray(), &error));
    QVERIFY(error.isEmpty());
    QByteArray truth;
    ankiwire::appendBool(truth, 1, true);
    QVERIFY(ankodec::decodeBool(truth, &error));
    QVERIFY(error.isEmpty());
}

void TestMaintenance::backendMaintenanceRoundTrip()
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

    QStringList problems;
    QVERIFY2(backend.checkDatabase(&problems, &error), qPrintable(error));
    QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));

    QVERIFY2(!backend.storeMediaFile(QStringLiteral("maintenance.png"),
                                     QByteArrayLiteral("\x89PNG\r\n\x1a\n"), &error).isEmpty(),
             qPrintable(error));
    const MediaCheckData before = backend.checkMedia(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(before.unused.contains(QStringLiteral("maintenance.png")),
             qPrintable(QStringLiteral("unused list: %1").arg(before.unused.join(QLatin1Char(',')))));
    const QString mediaPath = dir + QStringLiteral("/media/maintenance.png");
    QVERIFY(QFileInfo::exists(mediaPath));

    QVERIFY2(backend.trashMediaFiles({QStringLiteral("maintenance.png")}, &error), qPrintable(error));
    QVERIFY2(!QFileInfo::exists(mediaPath), "trash did not move the media file out of the folder");
    QVERIFY2(backend.restoreMediaTrash(&error), qPrintable(error));
    QVERIFY2(QFileInfo::exists(mediaPath), "restore did not bring the media file back");

    const EmptyCardsData scan = backend.emptyCards(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(scan.notes.isEmpty(), "fresh collection reports empty cards");

    const QString backupDir = dir + QStringLiteral("/backups");
    QDir().mkpath(backupDir);
    QVERIFY2(backend.createBackup(backupDir, true, &error), qPrintable(error));
    QVERIFY(QFileInfo(backupDir).isDir());
    QDir backups(backupDir);
    const QStringList created = backups.entryList(QStringList{QStringLiteral("*")}, QDir::Files);
    QVERIFY2(!created.isEmpty(),
             qPrintable(QStringLiteral("create_backup reported success but wrote no file in %1")
                            .arg(backupDir)));
    QVERIFY2(backend.awaitBackupCompletion(&error), qPrintable(error));

    backend.shutdown();
}

QTEST_MAIN(TestMaintenance)
#include "tst_maintenance.moc"
