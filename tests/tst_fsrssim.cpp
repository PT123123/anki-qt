#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>

#include <cstring>

#include "anki_backend.h"
#include "fsrssim.h"
#include "proto_wire.h"
#include "sched_codec.h"

// B57 gate: the FSRS simulator request/reply wire contract, then both scheduler
// calls against the real dll. The dialog is rendered in both modes offscreen so
// a broken layout fails here instead of shipping.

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
        root = QDir::tempPath() + QStringLiteral("/anki-qt-fsrssim-collection");
    }
    const QString dir = root + QStringLiteral("/") + tag;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir + QStringLiteral("/media"));
    return dir;
}

QByteArray packedFloats(const QVector<float> &values)
{
    QByteArray body;
    body.reserve(values.size() * 4);
    for (const float value : values) {
        char bytes[4];
        memcpy(bytes, &value, sizeof(bytes));
        body.append(bytes, 4);
    }
    return body;
}

QByteArray packedVarints(const QVector<uint32_t> &values)
{
    QByteArray body;
    for (const uint32_t value : values) {
        ankiwire::appendVarint(body, value);
    }
    return body;
}

// Returns the raw body of the first occurrence of `field`.
QByteArray fieldBody(const QByteArray &message, int field, int wireType)
{
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return {};
        }
        if (tag->first == field && tag->second == wireType) {
            if (wireType == 0) {
                const auto value = reader.readVarint();
                if (!value) {
                    return {};
                }
                return QByteArray::number(static_cast<qulonglong>(*value));
            }
            if (wireType == 5) {
                const auto bytes = reader.readFixedBytes(4);
                return bytes ? *bytes : QByteArray();
            }
            const auto body = reader.readLengthDelimited();
            return body ? *body : QByteArray();
        }
        if (!reader.skip(tag->second)) {
            return {};
        }
    }
    return {};
}

QVector<float> decodePackedFloats(const QByteArray &body)
{
    QVector<float> values;
    for (int i = 0; i + 3 < body.size(); i += 4) {
        float value = 0;
        memcpy(&value, body.constData() + i, sizeof(value));
        values.push_back(value);
    }
    return values;
}

QVector<uint32_t> decodePackedVarints(const QByteArray &body)
{
    QVector<uint32_t> values;
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto value = reader.readVarint();
        if (!value) {
            break;
        }
        values.push_back(static_cast<uint32_t>(*value));
    }
    return values;
}

float fieldFloat(const QByteArray &message, int field)
{
    float value = 0;
    const QByteArray bytes = fieldBody(message, field, 5);
    if (bytes.size() == 4) {
        memcpy(&value, bytes.constData(), sizeof(value));
    }
    return value;
}

QByteArray mapEntry(const QByteArray &keyBytes, const QByteArray &valueBytes, bool floatValue)
{
    QByteArray entry;
    ankiwire::appendTag(entry, 1, 0);
    entry.append(keyBytes);
    ankiwire::appendTag(entry, 2, floatValue ? 5 : 0);
    entry.append(valueBytes);
    return entry;
}

/// Anki's FSRS-6 defaults, used when a preset has no saved parameters yet.
QVector<float> defaultFsrsParams()
{
    return {0.212f,   1.2931f, 2.3065f, 8.2956f, 6.4133f, 0.8334f, 3.0194f,
            0.001f,   1.8722f, 0.1666f, 0.796f,  1.4835f, 0.0614f, 0.2629f,
            1.6483f,  0.6014f, 1.8729f, 0.5425f, 0.0912f, 0.0658f, 0.1542f};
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

class TestFsrsSim : public QObject
{
    Q_OBJECT

private slots:
    void encodesSimulationRequest();
    void decodesReviewReply();
    void decodesWorkloadReply();
    void encodesComputeParamsRequest();
    void decodesComputeParamsReply();
    void rewritesOnlyFsrsParams();
    void rewritesFsrsEdits();
    void encodesDeckConfigUpdateFlags();
    void rewritesPresetIdentity();
    void encodesLimitOverrides();
    void decodesLimitOverrides();
    void backendManagesPresets();
    void backendRunsBothSimulations();
    void dialogBuildsAndRenders();
    void dialogSavesFsrsEdits();
};

void TestFsrsSim::encodesSimulationRequest()
{
    FsrsSimulationRequest request;
    request.params = {0.4f, 1.5f, 0.9f};
    request.desiredRetention = 0.9f;
    request.deckSize = 100;
    request.daysToSimulate = 30;
    request.newLimit = 20;
    request.reviewLimit = 200;
    request.maxInterval = 36500;
    request.search = QStringLiteral("preset:\"默认\" -is:suspended");
    request.newCardsIgnoreReviewLimit = true;
    request.easyDaysPercentages = {1.0f, 0.5f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    request.reviewOrder = 7;
    request.suspendAfterLapse = true;
    request.suspendAfterLapseCount = 8;
    request.historicalRetention = 0.85f;
    request.learningStepCount = 3;
    request.relearningStepCount = 2;

    const QByteArray wire = ankodec::encodeSimulateFsrsRequest(request);
    QVERIFY(decodePackedFloats(fieldBody(wire, 1, 2)) == request.params);
    QCOMPARE(fieldFloat(wire, 2), 0.9f);
    QCOMPARE(fieldBody(wire, 3, 0), QByteArray("100"));
    QCOMPARE(fieldBody(wire, 4, 0), QByteArray("30"));
    QCOMPARE(fieldBody(wire, 5, 0), QByteArray("20"));
    QCOMPARE(fieldBody(wire, 6, 0), QByteArray("200"));
    QCOMPARE(fieldBody(wire, 7, 0), QByteArray("36500"));
    QCOMPARE(QString::fromUtf8(fieldBody(wire, 8, 2)), request.search);
    QCOMPARE(fieldBody(wire, 9, 0), QByteArray("1"));
    QVERIFY(decodePackedFloats(fieldBody(wire, 10, 2)) == request.easyDaysPercentages);
    QCOMPARE(fieldBody(wire, 11, 0), QByteArray("7"));
    QCOMPARE(fieldBody(wire, 12, 0), QByteArray("8"));
    QCOMPARE(fieldFloat(wire, 13), 0.85f);
    QCOMPARE(fieldBody(wire, 14, 0), QByteArray("3"));
    QCOMPARE(fieldBody(wire, 15, 0), QByteArray("2"));

    // optional uint32: a 0 threshold must still be on the wire when set.
    request.suspendAfterLapseCount = 0;
    const QByteArray zero = ankodec::encodeSimulateFsrsRequest(request);
    QVERIFY(!fieldBody(zero, 12, 2).isEmpty() || !fieldBody(zero, 12, 0).isEmpty());
    QCOMPARE(fieldBody(zero, 12, 0), QByteArray("0"));
}

void TestFsrsSim::decodesReviewReply()
{
    QByteArray reply;
    ankiwire::appendMessage(reply, 1, packedFloats({0.5f, 1.5f}));
    ankiwire::appendMessage(reply, 2, packedVarints({10, 20, 5}));
    ankiwire::appendMessage(reply, 3, packedVarints({4, 0, 1}));
    ankiwire::appendMessage(reply, 4, packedFloats({120.0f, 60.5f, 30.0f}));

    QString error;
    const FsrsReviewSimulation simulation = ankodec::decodeSimulateFsrsReview(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(simulation.accumulatedKnowledge == QVector<float>({0.5f, 1.5f}));
    QVERIFY(simulation.dailyReviewCount == QVector<uint32_t>({10, 20, 5}));
    QVERIFY(simulation.dailyNewCount == QVector<uint32_t>({4, 0, 1}));
    QVERIFY(simulation.dailyTimeCost == QVector<float>({120.0f, 60.5f, 30.0f}));
}

void TestFsrsSim::decodesWorkloadReply()
{
    QByteArray key70;
    ankiwire::appendVarint(key70, 70);
    QByteArray key90;
    ankiwire::appendVarint(key90, 90);

    QByteArray valueCost70;
    ankiwire::appendFloat(valueCost70, 0, 3600.0f);
    valueCost70.remove(0, 1);
    QByteArray valueCost90;
    ankiwire::appendFloat(valueCost90, 0, 7200.5f);
    valueCost90.remove(0, 1);

    QByteArray reply;
    ankiwire::appendMessage(reply, 1, mapEntry(key70, valueCost70, true));
    ankiwire::appendMessage(reply, 1, mapEntry(key90, valueCost90, true));
    ankiwire::appendFloat(reply, 2, 1234.0f);
    ankiwire::appendMessage(reply, 3, mapEntry(key70, valueCost70, true));
    ankiwire::appendMessage(reply, 3, mapEntry(key90, valueCost90, true));
    ankiwire::appendMessage(reply, 4, mapEntry(key70, QByteArray(1, '\x05'), false));

    QString error;
    const FsrsWorkloadSimulation simulation = ankodec::decodeSimulateFsrsWorkload(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(simulation.reviewlessEndMemorized, 1234.0f);
    QCOMPARE(simulation.cost.value(70), 3600.0f);
    QCOMPARE(simulation.cost.value(90), 7200.5f);
    QCOMPARE(simulation.memorized.value(90), 7200.5f);
    QCOMPARE(simulation.reviewCount.value(70), 5U);
}

void TestFsrsSim::encodesComputeParamsRequest()
{
    FsrsParamsRequest request;
    request.search = QStringLiteral("preset:\"默认\" -is:suspended");
    request.currentParams = {0.2f, 1.3f};
    request.ignoreRevlogsBeforeMs = 1700000000000LL;
    request.numOfRelearningSteps = 2;
    request.healthCheck = true;

    const QByteArray wire = ankodec::encodeComputeFsrsParamsRequest(request);
    QCOMPARE(QString::fromUtf8(fieldBody(wire, 1, 2)), request.search);
    QVERIFY(decodePackedFloats(fieldBody(wire, 2, 2)) == request.currentParams);
    QCOMPARE(fieldBody(wire, 3, 0), QByteArray("1700000000000"));
    QCOMPARE(fieldBody(wire, 4, 0), QByteArray("2"));
    QCOMPARE(fieldBody(wire, 5, 0), QByteArray("1"));
}

void TestFsrsSim::decodesComputeParamsReply()
{
    QByteArray reply;
    ankiwire::appendMessage(reply, 1, packedFloats({0.212f, 1.2931f, 2.3065f}));
    ankiwire::appendInt64(reply, 2, 4321);
    // optional bool: an explicit false keeps its presence on the wire.
    ankiwire::appendTag(reply, 3, 0);
    ankiwire::appendVarint(reply, 0);

    QString error;
    const FsrsParamsResult result = ankodec::decodeComputeFsrsParams(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(result.params == QVector<float>({0.212f, 1.2931f, 2.3065f}));
    QCOMPARE(result.fsrsItems, 4321U);
    QCOMPARE(result.healthCheckPassed, false);
}

void TestFsrsSim::rewritesOnlyFsrsParams()
{
    QByteArray config;
    ankiwire::appendInt64(config, 9, 20);
    ankiwire::appendMessage(config, 2, packedFloats({10.0f, 1440.0f}));
    ankiwire::appendMessage(config, 6, packedFloats({0.1f, 0.2f}));
    ankiwire::appendFloat(config, 37, 0.9f);
    ankiwire::appendString(config, 45, QStringLiteral("deck:日语"));
    ankiwire::appendString(config, 46, QStringLiteral("2026-01-01"));

    const QVector<float> params = {0.212f, 1.2931f, 2.3065f, 8.2956f};
    const QByteArray rewritten = ankodec::encodeConfigWithFsrsParams(config, params);
    QVERIFY(!rewritten.isEmpty());
    QVERIFY(decodePackedFloats(fieldBody(rewritten, 6, 2)) == params);
    // Everything else stays byte-identical.
    QCOMPARE(fieldBody(rewritten, 9, 0), QByteArray("20"));
    QVERIFY(decodePackedFloats(fieldBody(rewritten, 2, 2)) == QVector<float>({10.0f, 1440.0f}));
    QCOMPARE(fieldFloat(rewritten, 37), 0.9f);
    QCOMPARE(QString::fromUtf8(fieldBody(rewritten, 45, 2)), QStringLiteral("deck:日语"));
    QCOMPARE(QString::fromUtf8(fieldBody(rewritten, 46, 2)), QStringLiteral("2026-01-01"));
}

void TestFsrsSim::rewritesFsrsEdits()
{
    QByteArray config;
    ankiwire::appendMessage(config, 1, packedFloats({1.0f, 10.0f}));
    ankiwire::appendMessage(config, 4, packedFloats({1, 1, 1, 1, 1, 1, 1}));
    ankiwire::appendMessage(config, 6, packedFloats({0.1f}));
    ankiwire::appendInt64(config, 9, 20);
    ankiwire::appendInt64(config, 16, 100);
    ankiwire::appendFloat(config, 37, 0.9f);

    const QVector<float> easyDays = {1.0f, 0.5f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    const QByteArray rewritten =
        ankodec::encodeConfigWithFsrsEdits(config, easyDays, 365, 0.85f);
    QVERIFY(!rewritten.isEmpty());
    QVERIFY(decodePackedFloats(fieldBody(rewritten, 4, 2)) == easyDays);
    QCOMPARE(fieldBody(rewritten, 16, 0), QByteArray("365"));
    QCOMPARE(fieldFloat(rewritten, 37), 0.85f);
    // Unrelated fields, including the trained weights, are untouched.
    QVERIFY(decodePackedFloats(fieldBody(rewritten, 6, 2)) == QVector<float>({0.1f}));
    QVERIFY(decodePackedFloats(fieldBody(rewritten, 1, 2)) == QVector<float>({1.0f, 10.0f}));
    QCOMPARE(fieldBody(rewritten, 9, 0), QByteArray("20"));
}

void TestFsrsSim::encodesDeckConfigUpdateFlags()
{
    QByteArray config;
    ankiwire::appendMessage(config, 2, packedFloats({1.0f}));
    QByteArray limits;
    ankiwire::appendInt64(limits, 2, 5);

    DeckConfigUpdateRequest request;
    request.configs = {config};
    request.currentDeckLimitsRaw = limits;
    request.cardStateCustomizer = QStringLiteral("pycmd('x')");
    request.newCardsIgnoreReviewLimit = true;
    request.fsrs = true;
    request.applyAllParentLimits = true;
    request.fsrsHealthCheck = true;
    request.mode = 1;

    const QByteArray wire = ankodec::encodeUpdateDeckConfigs(42, request);
    QCOMPARE(fieldBody(wire, 1, 0), QByteArray("42"));
    QVERIFY(!fieldBody(wire, 2, 2).isEmpty());
    QCOMPARE(fieldBody(wire, 4, 0), QByteArray("1"));
    QCOMPARE(QString::fromUtf8(fieldBody(wire, 5, 2)), QStringLiteral("pycmd('x')"));
    QCOMPARE(fieldBody(wire, 6, 2), limits);
    QCOMPARE(fieldBody(wire, 7, 0), QByteArray("1"));
    QCOMPARE(fieldBody(wire, 8, 0), QByteArray("1"));
    QCOMPARE(fieldBody(wire, 9, 0), QByteArray("1"));
    QCOMPARE(fieldBody(wire, 11, 0), QByteArray("1"));

    // Defaults are omitted from the wire, not written as false.
    DeckConfigUpdateRequest plain;
    plain.configs = {config};
    const QByteArray bare = ankodec::encodeUpdateDeckConfigs(42, plain);
    QVERIFY(fieldBody(bare, 4, 0).isEmpty());
    QVERIFY(fieldBody(bare, 5, 2).isEmpty());
    QVERIFY(fieldBody(bare, 6, 2).isEmpty());
    QVERIFY(fieldBody(bare, 7, 0).isEmpty());
    QVERIFY(fieldBody(bare, 8, 0).isEmpty());
    QVERIFY(fieldBody(bare, 9, 0).isEmpty());
    QVERIFY(fieldBody(bare, 11, 0).isEmpty());
}

void TestFsrsSim::rewritesPresetIdentity()
{
    QByteArray frame;
    ankiwire::appendInt64(frame, 1, 3);
    ankiwire::appendString(frame, 2, QStringLiteral("旧预设"));
    ankiwire::appendInt64(frame, 3, 12345);
    ankiwire::appendInt64(frame, 4, 7);
    QByteArray configBody;
    ankiwire::appendInt64(configBody, 9, 20);
    ankiwire::appendMessage(frame, 5, configBody);

    const QByteArray clone =
        ankodec::encodeDeckConfigIdentity(frame, 0, QStringLiteral("新预设"));
    QVERIFY(fieldBody(clone, 1, 0).isEmpty()); // id 0 → new preset
    QCOMPARE(QString::fromUtf8(fieldBody(clone, 2, 2)), QStringLiteral("新预设"));
    QCOMPARE(fieldBody(clone, 3, 0), QByteArray("12345"));
    QCOMPARE(fieldBody(clone, 4, 0), QByteArray("7"));
    QCOMPARE(fieldBody(clone, 5, 2), configBody);

    const QByteArray renamed =
        ankodec::encodeDeckConfigIdentity(frame, 3, QStringLiteral("改名"));
    QCOMPARE(fieldBody(renamed, 1, 0), QByteArray("3"));
    QCOMPARE(QString::fromUtf8(fieldBody(renamed, 2, 2)), QStringLiteral("改名"));
}

void TestFsrsSim::encodesLimitOverrides()
{
    QByteArray limits;
    ankiwire::appendInt64(limits, 3, 9); // review_today
    ankiwire::appendInt64(limits, 5, 1); // review_today_active

    DeckLimitOverrides overrides;
    overrides.hasNewLimit = true;
    overrides.newLimit = 5;
    overrides.hasReviewLimit = true;
    overrides.reviewLimit = 0; // explicit zero is not "inherit"
    overrides.hasRetentionOverride = true;
    overrides.retentionOverride = 0.85f;

    const QByteArray rewritten = ankodec::encodeConfigLimits(limits, overrides);
    QVERIFY(!rewritten.isEmpty());
    QCOMPARE(fieldBody(rewritten, 1, 0), QByteArray("0"));
    QCOMPARE(fieldBody(rewritten, 2, 0), QByteArray("5"));
    QCOMPARE(fieldFloat(rewritten, 7), 0.85f);
    QCOMPARE(fieldBody(rewritten, 3, 0), QByteArray("9"));
    QCOMPARE(fieldBody(rewritten, 5, 0), QByteArray("1"));

    // Clearing every override leaves only the preserved fields.
    const QByteArray cleared = ankodec::encodeConfigLimits(limits, DeckLimitOverrides());
    QVERIFY(fieldBody(cleared, 1, 0).isEmpty());
    QVERIFY(fieldBody(cleared, 2, 0).isEmpty());
    QVERIFY(fieldBody(cleared, 7, 5).isEmpty());
    QCOMPARE(fieldBody(cleared, 3, 0), QByteArray("9"));
}

void TestFsrsSim::decodesLimitOverrides()
{
    QByteArray limits;
    ankiwire::appendInt64(limits, 1, 8);
    ankiwire::appendInt64(limits, 2, 7);
    ankiwire::appendFloat(limits, 7, 0.80f);
    QByteArray currentDeck;
    ankiwire::appendString(currentDeck, 1, QStringLiteral("B62"));
    ankiwire::appendInt64(currentDeck, 2, 3);
    ankiwire::appendMessage(currentDeck, 4, limits);
    QByteArray reply;
    ankiwire::appendMessage(reply, 2, currentDeck);

    QString error;
    const DeckConfigsForUpdateData data = ankodec::decodeDeckConfigsForUpdate(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(data.deckName, QStringLiteral("B62"));
    QCOMPARE(data.currentConfigId, qint64(3));
    QVERIFY(data.hasReviewLimit);
    QCOMPARE(data.reviewLimit, 8U);
    QVERIFY(data.hasNewLimit);
    QCOMPARE(data.newLimit, 7U);
    QVERIFY(data.hasRetentionOverride);
    QCOMPARE(data.retentionOverride, 0.80f);
}

void TestFsrsSim::backendManagesPresets()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), "backend dll not built");

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    const QString dir = freshDir(QStringLiteral("presets"));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));
    const qint64 deckId = backend.addDeck(QStringLiteral("B61 预设"), &error);
    QVERIFY2(deckId > 0, qPrintable(error));

    QVERIFY2(backend.duplicateDeckConfig(deckId, QStringLiteral("B61 副本"), &error),
             qPrintable(error));
    DeckConfigsForUpdateData data = backend.getDeckConfigsForUpdate(deckId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(data.current() != nullptr);
    QCOMPARE(data.current()->name, QStringLiteral("B61 副本"));
    const qint64 copiedId = data.current()->id;
    QVERIFY(copiedId != 1);

    QVERIFY2(backend.renameDeckConfig(deckId, QStringLiteral("B61 改名"), &error),
             qPrintable(error));
    data = backend.getDeckConfigsForUpdate(deckId, &error);
    QCOMPARE(data.current()->name, QStringLiteral("B61 改名"));
    QCOMPARE(data.current()->id, copiedId);

    // Removing the shared preset falls the deck back to the default one.
    QVERIFY2(backend.removeDeckConfig(deckId, &error), qPrintable(error));
    data = backend.getDeckConfigsForUpdate(deckId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(data.current()->id, qint64(1));
    // The default preset itself is protected.
    error.clear();
    QVERIFY(!backend.removeDeckConfig(deckId, &error));
    QVERIFY(!error.isEmpty());

    backend.shutdown();
}

void TestFsrsSim::backendRunsBothSimulations()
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

    const qint64 deckId = backend.addDeck(QStringLiteral("B57 模拟"), &error);
    QVERIFY2(deckId > 0, qPrintable(error));
    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(notetypeId > 0, qPrintable(error));
    QVERIFY2(backend.addNote(notetypeId, deckId,
                             {QStringLiteral("B57 正面"), QStringLiteral("B57 背面")}, &error),
             qPrintable(error));

    const DeckConfigsForUpdateData configs = backend.getDeckConfigsForUpdate(deckId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const DeckConfigEntry *current = configs.current();
    QVERIFY(current != nullptr);
    QVERIFY2(!configs.defaults.fsrsParams6.isEmpty(),
             "the defaults entry did not carry Anki's FSRS-6 weights");

    FsrsSimulationRequest request;
    request.params = current->fsrsParams6;
    if (request.params.isEmpty()) {
        request.params = configs.defaults.fsrsParams6;
    }
    if (request.params.isEmpty()) {
        request.params = defaultFsrsParams();
    }
    request.desiredRetention = current->desiredRetention > 0 ? current->desiredRetention : 0.9f;
    request.deckSize = 100;
    request.daysToSimulate = 30;
    request.newLimit = current->newPerDay;
    request.reviewLimit = current->reviewsPerDay;
    request.maxInterval = current->maximumReviewInterval;
    request.search = QStringLiteral("deck:* -is:suspended");
    request.easyDaysPercentages = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    request.reviewOrder = current->reviewOrder;
    request.learningStepCount = static_cast<uint32_t>(current->learnSteps.size());
    request.relearningStepCount = static_cast<uint32_t>(current->relearnSteps.size());
    QCOMPARE(request.params.size(), 21);

    const FsrsReviewSimulation review = backend.simulateFsrsReview(request, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(review.dailyReviewCount.size(), 30);
    QCOMPARE(review.dailyNewCount.size(), 30);
    QCOMPARE(review.dailyTimeCost.size(), 30);
    QCOMPARE(review.accumulatedKnowledge.size(), 30);

    const FsrsWorkloadSimulation workload = backend.simulateFsrsWorkload(request, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!workload.memorized.isEmpty(), "workload simulation returned no retention rows");
    QVERIFY2(!workload.cost.isEmpty(), "workload simulation returned no cost rows");
    QCOMPARE(workload.reviewCount.size(), workload.memorized.size());
    for (const auto memorized : workload.memorized) {
        QVERIFY(memorized >= 0);
    }

    backend.shutdown();
}

void TestFsrsSim::dialogBuildsAndRenders()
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
    const qint64 deckId = backend.addDeck(QStringLiteral("B57 对话框"), &error);
    QVERIFY2(deckId > 0, qPrintable(error));

    FsrsSimulatorDialog dialog(&backend, deckId, QStringLiteral("B57 对话框"), nullptr);
    dialog.show();
    QTest::qWait(50);

    // Keep the horizon short; the default 365 days is unnecessary here.
    const QList<QLineEdit *> inputs = dialog.findChildren<QLineEdit *>();
    QVERIFY(inputs.size() >= 2);
    inputs[0]->setText(QStringLiteral("30"));
    inputs[1]->setText(QStringLiteral("20"));

    QPushButton *run = buttonByText(&dialog, QStringLiteral("运行模拟"));
    QVERIFY(run != nullptr);

    QLabel *summary = dialog.findChild<QLabel *>(QStringLiteral("fsrsSummary"));
    QVERIFY(summary == nullptr || summary->text().isEmpty());

    QTest::mouseClick(run, Qt::LeftButton);
    QTest::qWait(100);
    QLabel *reviewSummary = dialog.findChild<QLabel *>(QStringLiteral("fsrsSummary"));
    QVERIFY(reviewSummary != nullptr);
    QVERIFY2(reviewSummary->text().contains(QStringLiteral("模拟")),
             qPrintable(reviewSummary->text()));

    const QPixmap reviewShot = dialog.grab();
    QVERIFY2(!reviewShot.isNull() && reviewShot.width() > 600 && reviewShot.height() > 500,
             "the FSRS simulator dialog did not render");

    QPushButton *workloadMode = buttonByText(&dialog, QStringLiteral("目标保留率工作量"));
    QVERIFY(workloadMode != nullptr);
    QTest::mouseClick(workloadMode, Qt::LeftButton);
    QTest::qWait(20);
    QTest::mouseClick(run, Qt::LeftButton);
    QTest::qWait(100);

    QLabel *workloadSummary = dialog.findChild<QLabel *>(QStringLiteral("fsrsSummary"));
    QVERIFY(workloadSummary != nullptr);
    QVERIFY2(workloadSummary->text().contains(QStringLiteral("工作量模拟")),
             qPrintable(workloadSummary->text()));

    const QString snapDir = qEnvironmentVariable("ANKI_QT_SNAP_DIR");
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        QVERIFY2(reviewShot.save(snapDir + QStringLiteral("/fsrssim-review.png")),
                 "could not save the review snapshot");
        QVERIFY2(dialog.grab().save(snapDir + QStringLiteral("/fsrssim-workload.png")),
                 "could not save the workload snapshot");
    }

    backend.shutdown();
}

void TestFsrsSim::dialogSavesFsrsEdits()
{
    const QString dll = dllPath();
    QVERIFY2(QFileInfo::exists(dll), "backend dll not built");

    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dll, &error), qPrintable(error));
    const QString dir = freshDir(QStringLiteral("options"));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"),
                           dir + QStringLiteral("/media"), dir + QStringLiteral("/media.db"),
                           &error),
             qPrintable(error));
    const qint64 deckId = backend.addDeck(QStringLiteral("B60 选项"), &error);
    QVERIFY2(deckId > 0, qPrintable(error));

    DeckOptionsDialog dialog(&backend, deckId, nullptr);
    dialog.show();
    QTest::qWait(30);

    auto *retention = dialog.findChild<QDoubleSpinBox *>(QStringLiteral("desiredRetention"));
    auto *maxInterval = dialog.findChild<QSpinBox *>(QStringLiteral("maxInterval"));
    auto *fsrsEnabled = dialog.findChild<QCheckBox *>(QStringLiteral("fsrsEnabled"));
    auto *ignoreLimit = dialog.findChild<QCheckBox *>(QStringLiteral("newCardsIgnore"));
    auto *newOverride = dialog.findChild<QLineEdit *>(QStringLiteral("newLimitOverride"));
    auto *reviewOverride = dialog.findChild<QLineEdit *>(QStringLiteral("reviewLimitOverride"));
    auto *retentionOverride = dialog.findChild<QLineEdit *>(QStringLiteral("retentionOverride"));
    QVERIFY(retention && maxInterval && fsrsEnabled && ignoreLimit);
    QVERIFY(newOverride && reviewOverride && retentionOverride);
    retention->setValue(0.85);
    maxInterval->setValue(180);
    fsrsEnabled->setChecked(true);
    ignoreLimit->setChecked(true);
    newOverride->setText(QStringLiteral("7"));
    reviewOverride->setText(QStringLiteral("8"));
    retentionOverride->setText(QStringLiteral("0.80"));

    const QString snapDir = qEnvironmentVariable("ANKI_QT_SNAP_DIR");
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        QVERIFY(dialog.grab().save(snapDir + QStringLiteral("/deckoptions-fsrs.png")));
    }

    QPushButton *save = dialog.findChild<QPushButton *>(QStringLiteral("save"));
    QVERIFY(save != nullptr);
    QTest::mouseClick(save, Qt::LeftButton);
    QTest::qWait(30);
    QCOMPARE(dialog.result(), int(QDialog::Accepted));

    const DeckConfigsForUpdateData configs = backend.getDeckConfigsForUpdate(deckId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(configs.fsrs, "the FSRS switch was not written back");
    QVERIFY(configs.newCardsIgnoreReviewLimit);
    const DeckConfigEntry *config = configs.current();
    QVERIFY(config != nullptr);
    QCOMPARE(config->desiredRetention, 0.85f);
    QCOMPARE(config->maximumReviewInterval, 180U);
    QVERIFY(configs.hasNewLimit);
    QCOMPARE(configs.newLimit, 7U);
    QVERIFY(configs.hasReviewLimit);
    QCOMPARE(configs.reviewLimit, 8U);
    QVERIFY(configs.hasRetentionOverride);
    QCOMPARE(configs.retentionOverride, 0.80f);

    backend.shutdown();
}

QTEST_MAIN(TestFsrsSim)
#include "tst_fsrssim.moc"
