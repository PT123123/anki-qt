#include <QtTest>

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTimer>

#include <memory>

#include "anki_backend.h"
#include "lansync_node.h"

// B21 data-plane gate: two real LanSyncNodes over two real collections (real
// anki_cxx.dll). Zero-config: discovery fed directly, auto-pair converges, then
// a note added on one side must surface on the other after a round — and the
// apkg merge semantics of SPEC §6.1 hold (additions converge; there is no
// delete propagation, which the Python bench pins separately).

namespace {

struct Side
{
    QTemporaryDir dir;
    std::unique_ptr<AnkiBackend> backend;
    lansync::LanSyncNode *node = nullptr;
    qint64 deckId = 0;
    qint64 notetypeId = 0;
    int fieldCount = 0;
};

bool addProbeNote(Side &side, const QString &front, QString *error)
{
    QStringList fields;
    for (int i = 0; i < side.fieldCount; ++i) {
        fields << (i == 0 ? front : QStringLiteral("占位"));
    }
    return side.backend->addNote(side.notetypeId, side.deckId, fields, error) > 0;
}

int countNotes(Side &side, const QString &query, QString *error)
{
    return side.backend->searchCards(query, error).size();
}

} // namespace

class TestLansyncRound : public QObject
{
    Q_OBJECT

private slots:
    void autoPairThenRoundsConvergeBothWays();
};

void TestLansyncRound::autoPairThenRoundsConvergeBothWays()
{
    // ---- two real backends over two fresh collections ----
    Side a;
    Side b;
    QVERIFY2(a.dir.isValid(), "temp dir A");
    QVERIFY2(b.dir.isValid(), "temp dir B");

    a.backend = std::make_unique<AnkiBackend>();
    b.backend = std::make_unique<AnkiBackend>();
    QString error;
    const QString dll = QStringLiteral(ANKI_CXX_DLL_DEFAULT);
    QVERIFY2(QFileInfo::exists(dll), qPrintable(QStringLiteral("backend dll missing: %1").arg(dll)));
    QVERIFY2(a.backend->load(dll, &error), qPrintable(error));
    QVERIFY2(b.backend->load(dll, &error), qPrintable(error));
    const QString mediaA = QDir(a.dir.path()).filePath(QStringLiteral("media"));
    const QString mediaB = QDir(b.dir.path()).filePath(QStringLiteral("media"));
    QVERIFY2(a.backend->start(QDir(a.dir.path()).filePath(QStringLiteral("collection.anki2")), mediaA,
                              QDir(a.dir.path()).filePath(QStringLiteral("media.db")), &error),
             qPrintable(error));
    QVERIFY2(b.backend->start(QDir(b.dir.path()).filePath(QStringLiteral("collection.anki2")), mediaB,
                              QDir(b.dir.path()).filePath(QStringLiteral("media.db")), &error),
             qPrintable(error));

    a.deckId = a.backend->addDeck(QStringLiteral("轮次探针"), &error);
    QVERIFY2(a.deckId > 0, qPrintable(error));
    b.deckId = b.backend->addDeck(QStringLiteral("轮次探针"), &error);
    QVERIFY2(b.deckId > 0, qPrintable(error));
    a.notetypeId = a.backend->defaultNotetypeId(&error);
    QVERIFY2(a.notetypeId > 0, qPrintable(error));
    b.notetypeId = b.backend->defaultNotetypeId(&error);
    QVERIFY2(b.notetypeId > 0, qPrintable(error));
    a.fieldCount = a.backend->notetypeFieldNames(a.notetypeId, &error).size();
    QVERIFY2(a.fieldCount >= 1, qPrintable(error));
    b.fieldCount = b.backend->notetypeFieldNames(b.notetypeId, &error).size();
    QVERIFY2(b.fieldCount >= 1, qPrintable(error));

    // ---- nodes: zero config, discovery fed directly ----
    a.node = new lansync::LanSyncNode(this);
    a.node->setBackend(a.backend.get());
    QVERIFY2(a.node->start(a.dir.path(), 0, &error), qPrintable(error));
    b.node = new lansync::LanSyncNode(this);
    b.node->setBackend(b.backend.get());
    QVERIFY2(b.node->start(b.dir.path(), 0, &error), qPrintable(error));

    {
        QString ticket;
        const QJsonObject selfOfA = a.node->infoDocument(&ticket);
        const QJsonObject selfOfB = b.node->infoDocument(&ticket);
        a.node->peerDiscovered(selfOfB, QStringLiteral("127.0.0.1"), 2);
        b.node->peerDiscovered(selfOfA, QStringLiteral("127.0.0.1"), 2);
    }

    // ---- auto-pair, no code ----
    const qint64 pairDeadline = QDateTime::currentMSecsSinceEpoch() + 20000;
    bool paired = false;
    while (QDateTime::currentMSecsSinceEpoch() < pairDeadline && !paired) {
        QTest::qWait(100);
        for (const auto &view : a.node->peerViews()) {
            paired = paired || view.paired;
        }
        for (const auto &view : b.node->peerViews()) {
            paired = paired || view.paired;
        }
    }
    if (!paired) {
        qDebug() << "== A state ==" << QJsonDocument(a.node->stateDocument()).toJson(QJsonDocument::Compact);
        qDebug() << "== B state ==" << QJsonDocument(b.node->stateDocument()).toJson(QJsonDocument::Compact);
    }
    QVERIFY2(paired, "nodes did not auto-pair within 20 s");

    // ---- B writes → a round surfaces it on A ----
    QVERIFY2(addProbeNote(b, QStringLiteral("轮次探针B面"), &error), qPrintable(error));
    b.node->noteLocalWrite();
    b.node->runOnceNow();
    const qint64 convergeDeadline = QDateTime::currentMSecsSinceEpoch() + 120000;
    int seenOnA = 0;
    while (QDateTime::currentMSecsSinceEpoch() < convergeDeadline) {
        QTest::qWait(500);
        seenOnA = countNotes(a, QStringLiteral("deck:轮次探针 轮次探针B面"), &error);
        if (seenOnA > 0) {
            break;
        }
    }
    if (seenOnA != 1) {
        qDebug() << "== A state ==" << QJsonDocument(a.node->stateDocument()).toJson(QJsonDocument::Compact);
        qDebug() << "== B state ==" << QJsonDocument(b.node->stateDocument()).toJson(QJsonDocument::Compact);
    }
    QCOMPARE(seenOnA, 1);

    // ---- A writes → a round surfaces it on B ----
    QVERIFY2(addProbeNote(a, QStringLiteral("轮次探针A面"), &error), qPrintable(error));
    a.node->noteLocalWrite();
    a.node->runOnceNow();
    const qint64 convergeDeadline2 = QDateTime::currentMSecsSinceEpoch() + 120000;
    int seenOnB = 0;
    while (QDateTime::currentMSecsSinceEpoch() < convergeDeadline2) {
        QTest::qWait(500);
        seenOnB = countNotes(b, QStringLiteral("deck:轮次探针 轮次探针A面"), &error);
        if (seenOnB > 0) {
            break;
        }
    }
    if (seenOnB != 1) {
        qDebug() << "== A state ==" << QJsonDocument(a.node->stateDocument()).toJson(QJsonDocument::Compact);
        qDebug() << "== B state ==" << QJsonDocument(b.node->stateDocument()).toJson(QJsonDocument::Compact);
    }
    QCOMPARE(seenOnB, 1);

    a.node->stop();
    b.node->stop();
    a.backend->shutdown();
    b.backend->shutdown();
}

QTEST_GUILESS_MAIN(TestLansyncRound)
#include "tst_lansync_round.moc"
