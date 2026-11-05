#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

#include "anki_backend.h"

// Drives the real anki_cxx.dll: fresh collection -> add deck -> read it back,
// then reopen and read it again. Fails loudly when the DLL is missing rather
// than skipping, so a green run always means the bridge actually loaded.
namespace {

const char *kProbeDeck = "Qt\xe5\xa3\xb3\xe6\x8e\xa2\xe9\x92\x88"; // Qt壳探针

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    if (!fromEnv.isEmpty()) {
        return fromEnv;
    }
    return QStringLiteral(ANKI_CXX_DLL_DEFAULT);
}

QString collectionDir()
{
    QString dir = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (dir.isEmpty()) {
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-test-collection");
    }
    QDir parent(QFileInfo(dir).absolutePath());
    if (parent.exists(dir)) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

bool containsDeck(const QVector<DeckEntry> &decks, const QString &name, qint64 *id = nullptr)
{
    for (const auto &deck : decks) {
        if (deck.name == name) {
            if (id) {
                *id = deck.id;
            }
            return true;
        }
    }
    return false;
}

} // namespace

class TestBackend : public QObject
{
    Q_OBJECT

private slots:
    void bridgeRoundTripsADeck();
    void removeDeckRoundTrips();
};

void TestBackend::bridgeRoundTripsADeck()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    QVERIFY2(!backend.buildhash().isEmpty(), "anki_buildhash returned nothing");

    const QString buildhashFile = QStringLiteral(ANKI_DESKTOP_ROOT) + QStringLiteral("/out/buildhash");
    QFile file(buildhashFile);
    QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(QStringLiteral("cannot read %1").arg(buildhashFile)));
    const QString expectedHash = QString::fromUtf8(file.readAll()).trimmed();
    QCOMPARE(backend.buildhash(), expectedHash);

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const auto before = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QStringList beforeNames;
    for (const auto &deck : before) {
        beforeNames << QStringLiteral("%1:%2").arg(deck.id).arg(deck.name);
    }
    qDebug() << "fresh collection decks:" << beforeNames;
    // The default deck's name follows BackendInit's preferred_langs, so this
    // asserts on presence rather than on the literal "Default".
    QVERIFY2(!before.isEmpty(), "a fresh collection should already carry the default deck");
    QVERIFY2(!containsDeck(before, probeName), "probe deck already present — the collection was not fresh");

    const qint64 id = backend.addDeck(probeName, &error);
    QVERIFY2(id > 0, qPrintable(error.isEmpty() ? QStringLiteral("addDeck returned %1").arg(id) : error));

    const auto after = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    qint64 listedId = 0;
    QVERIFY2(containsDeck(after, probeName, &listedId), qPrintable(QStringLiteral("%1 not listed after add").arg(probeName)));
    QCOMPARE(listedId, id);

    backend.shutdown();

    AnkiBackend reopened;
    QVERIFY2(reopened.load(dll, &error), qPrintable(error));
    QVERIFY2(reopened.start(dir + QStringLiteral("/collection.anki2"),
                             dir + QStringLiteral("/media"),
                             dir + QStringLiteral("/media.db"),
                             &error),
             qPrintable(error));
    const auto reread = reopened.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(containsDeck(reread, probeName), "deck did not survive close/reopen");
    reopened.shutdown();
}

void TestBackend::removeDeckRoundTrips()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll not built: %1").arg(dll)));

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));

    const QString dir = collectionDir();
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"),
                           &error), qPrintable(error));

    const QString probeName = QString::fromUtf8(kProbeDeck);
    const qint64 id = backend.addDeck(probeName, &error);
    QVERIFY2(id > 0, qPrintable(error.isEmpty() ? QStringLiteral("addDeck returned %1").arg(id) : error));

    const auto afterAdd = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(containsDeck(afterAdd, probeName), "deck missing right after add");

    QVERIFY2(backend.removeDeck(id, &error), qPrintable(error));

    const auto afterRemove = backend.deckNames(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!containsDeck(afterRemove, probeName), "deck still listed after remove");

    backend.shutdown();
}

QTEST_GUILESS_MAIN(TestBackend)
#include "tst_backend.moc"
