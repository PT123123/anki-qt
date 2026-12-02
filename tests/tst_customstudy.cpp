#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QListWidget>
#include <QMap>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>

#include "anki_backend.h"
#include "customstudy.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B56 gate: the custom-study request/defaults wire contract, then the real dll
// extending today's limits and creating a filtered deck. The dialog is also
// built and rendered once offscreen so a broken layout fails here.

namespace {

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    return fromEnv.isEmpty() ? QStringLiteral(ANKI_CXX_DLL_DEFAULT) : fromEnv;
}

QString freshDir(const QString &tag)
{
    QString root = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (root.isEmpty()) {
        root = QDir::tempPath() + QStringLiteral("/anki-qt-customstudy-collection");
    }
    const QString dir = root + QStringLiteral("/") + tag;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir + QStringLiteral("/media"));
    return dir;
}

QMap<int, QByteArray> readLengthDelimitedFields(const QByteArray &message)
{
    QMap<int, QByteArray> fields;
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                break;
            }
            fields.insert(tag->first, *value);
        } else if (!reader.skip(tag->second)) {
            break;
        }
    }
    return fields;
}

quint64 varintField(const QByteArray &message, int field)
{
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return 0;
        }
        if (tag->first == field && tag->second == 0) {
            const auto value = reader.readVarint();
            return value ? *value : 0;
        }
        if (!reader.skip(tag->second)) {
            return 0;
        }
    }
    return 0;
}

QStringList repeatedStrings(const QByteArray &message, int field)
{
    QStringList values;
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == field && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                break;
            }
            values << QString::fromUtf8(*value);
        } else if (!reader.skip(tag->second)) {
            break;
        }
    }
    return values;
}

} // namespace

class TestCustomStudy : public QObject
{
    Q_OBJECT

private slots:
    void wireEncodesEveryMode();
    void decodesDefaults();
    void backendExtendsLimitsAndCreatesFilteredDeck();
    void dialogBuildsAndRenders();
};

void TestCustomStudy::wireEncodesEveryMode()
{
    CustomStudyRequestData request;
    request.deckId = 42;

    request.mode = CustomStudyRequestData::Mode::NewLimitDelta;
    request.amount = 10;
    QByteArray wire = ankodec::encodeCustomStudyRequest(request);
    QCOMPARE(varintField(wire, 1), 42ULL);
    QCOMPARE(varintField(wire, 2), 10ULL);
    QCOMPARE(varintField(wire, 3), 0ULL);

    request.mode = CustomStudyRequestData::Mode::ReviewLimitDelta;
    request.amount = 7;
    wire = ankodec::encodeCustomStudyRequest(request);
    QCOMPARE(varintField(wire, 3), 7ULL);
    QCOMPARE(varintField(wire, 2), 0ULL);

    request.mode = CustomStudyRequestData::Mode::ForgotDays;
    request.amount = 3;
    QCOMPARE(varintField(ankodec::encodeCustomStudyRequest(request), 4), 3ULL);

    request.mode = CustomStudyRequestData::Mode::ReviewAheadDays;
    request.amount = 14;
    QCOMPARE(varintField(ankodec::encodeCustomStudyRequest(request), 5), 14ULL);

    request.mode = CustomStudyRequestData::Mode::PreviewDays;
    request.amount = 5;
    QCOMPARE(varintField(ankodec::encodeCustomStudyRequest(request), 6), 5ULL);

    request.mode = CustomStudyRequestData::Mode::Cram;
    request.amount = 50;
    request.cramKind = 2;
    request.includeTags = {QStringLiteral("alpha"), QStringLiteral("beta")};
    request.excludeTags = {QStringLiteral("gamma")};
    wire = ankodec::encodeCustomStudyRequest(request);
    const QByteArray cram = readLengthDelimitedFields(wire).value(7);
    QVERIFY(!cram.isEmpty());
    QCOMPARE(varintField(cram, 1), 2ULL);
    QCOMPARE(varintField(cram, 2), 50ULL);
    QCOMPARE(repeatedStrings(cram, 3), QStringList({QStringLiteral("alpha"), QStringLiteral("beta")}));
    QCOMPARE(repeatedStrings(cram, 4), QStringList({QStringLiteral("gamma")}));
}

void TestCustomStudy::decodesDefaults()
{
    QByteArray tagAlpha;
    ankiwire::appendString(tagAlpha, 1, QStringLiteral("alpha"));
    ankiwire::appendBool(tagAlpha, 2, true);
    QByteArray tagBeta;
    ankiwire::appendString(tagBeta, 1, QStringLiteral("beta"));
    ankiwire::appendBool(tagBeta, 3, true);

    QByteArray reply;
    ankiwire::appendMessage(reply, 1, tagAlpha);
    ankiwire::appendMessage(reply, 1, tagBeta);
    ankiwire::appendInt64(reply, 2, 1);
    ankiwire::appendInt64(reply, 3, 2);
    ankiwire::appendInt64(reply, 4, 3);
    ankiwire::appendInt64(reply, 5, 4);
    ankiwire::appendInt64(reply, 6, 5);
    ankiwire::appendInt64(reply, 7, 6);

    QString error;
    const CustomStudyDefaults defaults = ankodec::decodeCustomStudyDefaults(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(defaults.tags.size(), 2);
    QCOMPARE(defaults.tags[0].name, QStringLiteral("alpha"));
    QVERIFY(defaults.tags[0].include);
    QVERIFY(!defaults.tags[0].exclude);
    QCOMPARE(defaults.tags[1].name, QStringLiteral("beta"));
    QVERIFY(defaults.tags[1].exclude);
    QCOMPARE(defaults.extendNew, 1U);
    QCOMPARE(defaults.extendReview, 2U);
    QCOMPARE(defaults.availableNew, 3U);
    QCOMPARE(defaults.availableReview, 4U);
    QCOMPARE(defaults.availableNewInChildren, 5U);
    QCOMPARE(defaults.availableReviewInChildren, 6U);
}

void TestCustomStudy::backendExtendsLimitsAndCreatesFilteredDeck()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll),
             qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    const QString dir = freshDir(QStringLiteral("backend"));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    const qint64 deckId = backend.addDeck(QStringLiteral("B56 牌组"), &error);
    QVERIFY2(deckId > 0, qPrintable(error));
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("B56 正面"), QStringLiteral("B56 背面")}, &error),
             qPrintable(error));

    CustomStudyDefaults defaults = backend.customStudyDefaults(deckId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(defaults.availableNew >= 1, "the fresh deck should report a new card");

    CustomStudyRequestData extend;
    extend.deckId = deckId;
    extend.mode = CustomStudyRequestData::Mode::NewLimitDelta;
    extend.amount = 5;
    QVERIFY2(backend.customStudy(extend, &error), qPrintable(error));
    defaults = backend.customStudyDefaults(deckId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(defaults.extendNew, 5U);

    // Cram "all" always matches the seeded card, so the filtered deck must be
    // created even in a collection with no review history.
    CustomStudyRequestData cram;
    cram.deckId = deckId;
    cram.mode = CustomStudyRequestData::Mode::Cram;
    cram.cramKind = 3;
    cram.amount = 20;
    QVERIFY2(backend.customStudy(cram, &error), qPrintable(error));

    bool filteredFound = false;
    const QVector<DeckEntry> decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    for (const DeckEntry &deck : decks) {
        if (backend.deckIsFiltered(deck.id, &error)) {
            filteredFound = true;
            QVERIFY2(deck.name.contains(QStringLiteral("自定义学习"))
                         || deck.name.contains(QStringLiteral("Custom Study")),
                     qPrintable(QStringLiteral("unexpected filtered deck name: %1").arg(deck.name)));
        }
    }
    QVERIFY2(filteredFound, "custom study did not create a filtered deck");

    backend.shutdown();
}

void TestCustomStudy::dialogBuildsAndRenders()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), "backend dll not built");

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    const QString dir = freshDir(QStringLiteral("dialog"));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));
    const qint64 deckId = backend.addDeck(QStringLiteral("B56 对话框"), &error);
    QVERIFY2(deckId > 0, qPrintable(error));
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("对话框正面"), QStringLiteral("对话框背面")}, &error),
             qPrintable(error));

    CustomStudyDialog dialog(&backend, deckId, QStringLiteral("B56 对话框"), nullptr);
    dialog.show();
    QTest::qWait(50);

    auto *nav = dialog.findChild<QListWidget *>(QStringLiteral("csNav"));
    QVERIFY(nav != nullptr);
    QCOMPARE(nav->count(), 6);
    QCOMPARE(nav->currentRow(), 0);

    // Walk every mode so each page lays out.
    for (int row = 0; row < nav->count(); ++row) {
        nav->setCurrentRow(row);
        QTest::qWait(5);
    }
    nav->setCurrentRow(0);
    QTest::qWait(20);

    const QPixmap shot = dialog.grab();
    QVERIFY2(!shot.isNull() && shot.width() > 400 && shot.height() > 300,
             "the custom study dialog did not render");

    const QString snapDir = qEnvironmentVariable("ANKI_QT_SNAP_DIR");
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        QVERIFY2(shot.save(snapDir + QStringLiteral("/customstudy-dialog.png")),
                 "could not save the dialog snapshot");
        nav->setCurrentRow(5);
        QTest::qWait(20);
        QVERIFY2(dialog.grab().save(snapDir + QStringLiteral("/customstudy-dialog-cram.png")),
                 "could not save the cram page snapshot");
        nav->setCurrentRow(0);
        QTest::qWait(10);
    }

    // Drive the limit path through the UI: the dialog accepts without creating
    // a filtered deck.
    auto *amount = dialog.findChild<QSpinBox *>();
    QVERIFY(amount != nullptr);
    amount->setValue(3);
    auto *create = dialog.findChild<QPushButton *>(QStringLiteral("csPrimary"));
    QVERIFY(create != nullptr);
    QTest::mouseClick(create, Qt::LeftButton);
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QCOMPARE(dialog.createdDeckId(), qint64(0));

    backend.shutdown();
}

QTEST_MAIN(TestCustomStudy)
#include "tst_customstudy.moc"
