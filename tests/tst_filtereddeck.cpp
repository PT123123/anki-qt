#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>

#include "anki_backend.h"
#include "filtereddeck.h"
#include "proto_wire.h"

// B59 gate: the filtered-deck request keeps the template's scheduler defaults,
// and the real dll creates a deck the collection reports as filtered.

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
        root = QDir::tempPath() + QStringLiteral("/anki-qt-filtered-collection");
    }
    const QString dir = root + QStringLiteral("/") + tag;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir + QStringLiteral("/media"));
    return dir;
}

QByteArray fieldsOf(const QByteArray &message, int field, int wireType)
{
    QByteArray out;
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return {};
        }
        if (tag->first == field && tag->second == wireType) {
            const auto body = reader.readLengthDelimited();
            return body ? *body : QByteArray();
        }
        if (!reader.skip(tag->second)) {
            return {};
        }
    }
    return out;
}

int fieldCount(const QByteArray &message, int field, int wireType)
{
    int count = 0;
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return count;
        }
        if (tag->first == field && tag->second == wireType) {
            ++count;
        }
        if (!reader.skip(tag->second)) {
            return count;
        }
    }
    return count;
}

quint64 varintOf(const QByteArray &message, int field)
{
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return 0;
        }
        if (tag->first == field && tag->second == 0) {
            return reader.readVarint().value_or(0);
        }
        if (!reader.skip(tag->second)) {
            return 0;
        }
    }
    return 0;
}

QPushButton *buttonByText(QWidget *root, const QString &text)
{
    for (QPushButton *button : root->findChildren<QPushButton *>()) {
        if (button->text() == text) {
            return button;
        }
    }
    return nullptr;
}

} // namespace

class TestFilteredDeck : public QObject
{
    Q_OBJECT

private slots:
    void encodesUpdateKeepingTemplateDefaults();
    void decodesTemplateConfig();
    void backendCreatesFilteredDeck();
    void dialogRendersAndCreates();
};

void TestFilteredDeck::encodesUpdateKeepingTemplateDefaults()
{
    // Template from decks 19: keep preview delays (3) and preview_delay (4).
    QByteArray templateConfig;
    ankiwire::appendFloat(templateConfig, 3, 60.0f);
    ankiwire::appendFloat(templateConfig, 3, 600.0f);
    ankiwire::appendInt64(templateConfig, 4, 10);

    FilteredDeckUpdate update;
    update.name = QStringLiteral("B59 筛选");
    update.reschedule = true;
    update.terms = {{QStringLiteral("is:due"), 50, 6},
                    {QStringLiteral("is:new"), 20, 1}};

    const QByteArray request = ankodec::encodeFilteredDeckUpdate(update, templateConfig);
    QVERIFY(!request.isEmpty());
    QCOMPARE(QString::fromUtf8(fieldsOf(request, 2, 2)), update.name);

    const QByteArray config = fieldsOf(request, 3, 2);
    QVERIFY(!config.isEmpty());
    QCOMPARE(varintOf(config, 1), quint64(1)); // reschedule
    QCOMPARE(fieldCount(config, 2, 2), 2);     // two search terms

    QByteArray terms[2];
    {
        ankiwire::Reader reader(config);
        int index = 0;
        while (!reader.atEnd()) {
            const auto tag = reader.nextTag();
            if (!tag) {
                break;
            }
            if (tag->first == 2 && tag->second == 2 && index < 2) {
                terms[index++] = reader.readLengthDelimited().value_or(QByteArray());
                continue;
            }
            if (!reader.skip(tag->second)) {
                break;
            }
        }
    }
    QCOMPARE(QString::fromUtf8(fieldsOf(terms[0], 1, 2)), QStringLiteral("is:due"));
    QCOMPARE(varintOf(terms[0], 2), quint64(50));
    QCOMPARE(varintOf(terms[0], 3), quint64(6));
    QCOMPARE(QString::fromUtf8(fieldsOf(terms[1], 1, 2)), QStringLiteral("is:new"));
    QCOMPARE(varintOf(terms[1], 2), quint64(20));

    // The template's delays survived the rewrite.
    QCOMPARE(fieldCount(config, 3, 5), 2);
    QCOMPARE(varintOf(config, 4), quint64(10));
}

void TestFilteredDeck::decodesTemplateConfig()
{
    QByteArray config;
    ankiwire::appendInt64(config, 4, 7);
    QByteArray reply;
    ankiwire::appendInt64(reply, 1, 0);
    ankiwire::appendString(reply, 2, QStringLiteral(""));
    ankiwire::appendMessage(reply, 3, config);

    QByteArray decoded;
    QString error;
    QVERIFY2(ankodec::decodeFilteredDeckTemplate(reply, &decoded, &error), qPrintable(error));
    QCOMPARE(decoded, config);

    // A reply without the config is an error, not an empty template.
    QByteArray missing;
    ankiwire::appendInt64(missing, 1, 0);
    QVERIFY(!ankodec::decodeFilteredDeckTemplate(missing, &decoded, &error));
    QVERIFY(!error.isEmpty());
}

void TestFilteredDeck::backendCreatesFilteredDeck()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    const QString dir = freshDir(QStringLiteral("backend"));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));
    const qint64 deckId = backend.addDeck(QStringLiteral("B59 原始牌组"), &error);
    QVERIFY2(deckId > 0, qPrintable(error));
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("B59 正面"), QStringLiteral("B59 背面")}, &error),
             qPrintable(error));

    FilteredDeckUpdate update;
    update.name = QStringLiteral("B59 筛选牌组");
    update.terms = {{QStringLiteral("is:new"), 10, 0}};
    const qint64 filteredId = backend.createFilteredDeck(update, &error);
    QVERIFY2(filteredId > 0, qPrintable(error));
    QVERIFY2(backend.deckIsFiltered(filteredId, &error), qPrintable(error));

    // A new card is inside the is:new filter, so rebuilding finds it.
    const qint64 count = backend.rebuildFilteredDeck(filteredId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(count, qint64(1));

    const QVector<DeckEntry> decks = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    bool found = false;
    for (const DeckEntry &deck : decks) {
        if (deck.id == filteredId && deck.name == update.name) {
            found = true;
        }
    }
    QVERIFY(found);

    backend.shutdown();
}

void TestFilteredDeck::dialogRendersAndCreates()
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
    const qint64 deckId = backend.addDeck(QStringLiteral("B59 对话框牌组"), &error);
    QVERIFY2(deckId > 0, qPrintable(error));
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("B59 对话框正面"), QStringLiteral("背")}, &error),
             qPrintable(error));

    FilteredDeckDialog dialog(&backend, nullptr);
    dialog.show();
    QTest::qWait(30);

    const QList<QLineEdit *> inputs = dialog.findChildren<QLineEdit *>();
    QVERIFY(inputs.size() >= 2);
    inputs[0]->setText(QStringLiteral("B59 对话框筛选"));
    inputs[1]->setText(QStringLiteral("is:new"));

    const QPixmap shot = dialog.grab();
    QVERIFY2(!shot.isNull() && shot.width() > 500, "the filtered deck dialog did not render");

    QPushButton *create = buttonByText(&dialog, QStringLiteral("创建筛选牌组"));
    QVERIFY(create != nullptr);
    QTest::mouseClick(create, Qt::LeftButton);
    QTest::qWait(50);

    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QVERIFY(dialog.createdDeckId() > 0);

    const QString snapDir = qEnvironmentVariable("ANKI_QT_SNAP_DIR");
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        QVERIFY2(shot.save(snapDir + QStringLiteral("/filtereddeck-dialog.png")),
                 "could not save the filtered deck snapshot");
    }

    backend.shutdown();
}

QTEST_MAIN(TestFilteredDeck)
#include "tst_filtereddeck.moc"
