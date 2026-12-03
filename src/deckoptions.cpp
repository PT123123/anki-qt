#include "deckoptions.h"

#include "anki_backend.h"
#include "fsrssim.h"
#include "proto_wire.h"

#include <QApplication>
#include <QCheckBox>
#include <QDate>
#include <QDoubleSpinBox>
#include <QFont>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

#include <cstring>

namespace {

void fail(QString *error, const QString &message)
{
    if (error) {
        *error = message;
    }
}

// Proto floats are little-endian fixed32 (single field wire type 5, packed
// repeated as 4-byte chunks inside wire type 2).
void appendFixed32(QByteArray &out, float value)
{
    static_assert(sizeof(float) == 4, "unexpected float size");
    char bytes[4];
    memcpy(bytes, &value, 4); // Windows targets are little-endian
    out.append(bytes, 4);
}

float readFixed32(const char *data)
{
    float value = 0;
    memcpy(&value, data, 4);
    return value;
}

void appendFloatList(QByteArray &out, int field, const QVector<float> &values)
{
    if (values.isEmpty()) {
        return;
    }
    QByteArray blob;
    for (float value : values) {
        appendFixed32(blob, value);
    }
    ankiwire::appendTag(out, field, 2);
    ankiwire::appendVarint(out, static_cast<quint64>(blob.size()));
    out.append(blob);
}

// Copies every field of `body` verbatim except the ids in `skip`.
bool copyFieldsExcept(const QByteArray &body, const QList<int> &skip, QByteArray *out)
{
    return ankiwire::copyFieldsExcept(body, skip, out);
}

QString stepsToString(const QVector<float> &steps)
{
    QStringList parts;
    for (float step : steps) {
        parts << (step == static_cast<int>(step)
                ? QString::number(static_cast<int>(step))
                : QString::number(step, 'g', 6));
    }
    return parts.join(QLatin1Char(' '));
}

QVector<float> stepsFromString(const QString &text, bool *ok)
{
    QVector<float> steps;
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("[\\s,]+")),
                                         Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        bool converted = false;
        const double value = part.toDouble(&converted);
        if (!converted || value < 0) {
            *ok = false;
            return {};
        }
        steps.push_back(static_cast<float>(value));
    }
    *ok = true;
    return steps;
}

} // namespace

namespace ankodec {

namespace {

/// Parses one DeckConfig body (id/name/Config) into `entry`. Shared by the
/// all_config list and the `defaults` entry, which carries Anki's fallback
/// FSRS-6 weights when a preset has not been saved yet.
bool parseDeckConfig(const QByteArray &config, DeckConfigEntry *entry, QString *error)
{
    entry->raw = config;
    ankiwire::Reader configReader(config);
    while (!configReader.atEnd()) {
        const auto field = configReader.nextTag();
        if (!field) {
            fail(error, configReader.error());
            return false;
        }
        if (field->first == 1 && field->second == 0) {
            const auto id = configReader.readVarint();
            if (!id) {
                fail(error, configReader.error());
                return false;
            }
            entry->id = static_cast<qint64>(*id);
        } else if (field->first == 2 && field->second == 2) {
            const auto name = configReader.readLengthDelimited();
            if (!name) {
                fail(error, configReader.error());
                return false;
            }
            entry->name = QString::fromUtf8(*name);
        } else if (field->first == 5 && field->second == 2) {
            const auto body = configReader.readLengthDelimited();
            if (!body) {
                fail(error, configReader.error());
                return false;
            }
            entry->configRaw = *body;
        } else if (field->second == 2 && (field->first == 45 || field->first == 46)) {
            const auto text = configReader.readLengthDelimited();
            if (!text) {
                fail(error, configReader.error());
                return false;
            }
            if (field->first == 45) {
                entry->paramSearch = QString::fromUtf8(*text);
            } else {
                entry->ignoreRevlogsBeforeDate = QString::fromUtf8(*text);
            }
        } else if (!configReader.skip(field->second)) {
            fail(error, configReader.error());
            return false;
        }
    }
    if (entry->configRaw.isEmpty()) {
        return true;
    }

    // Config: learn_steps=1 / relearn_steps=2 (packed float), fsrs params 3/5/6,
    // easy_days=4, new_per_day=9, reviews_per_day=10, initial_ease=11 (wt5),
    // maximum_review_interval=16, leech_action=21, leech_threshold=22,
    // disable_autoplay=23, skip_question_when_replaying=26, review_order=33,
    // question_action=36, desired_retention=37, historical_retention=40.
    ankiwire::Reader bodyReader(entry->configRaw);
    while (!bodyReader.atEnd()) {
        const auto field = bodyReader.nextTag();
        if (!field) {
            fail(error, bodyReader.error());
            return false;
        }
        const bool varint = field->second == 0;
        if (varint
            && (field->first == 9 || field->first == 10 || field->first == 16
                || field->first == 21 || field->first == 22 || field->first == 33
                || field->first == 36 || field->first == 43)) {
            const auto value = bodyReader.readVarint();
            if (!value) {
                fail(error, bodyReader.error());
                return false;
            }
            const auto asUint = static_cast<uint32_t>(*value);
            switch (field->first) {
            case 9: entry->newPerDay = asUint; break;
            case 10: entry->reviewsPerDay = asUint; break;
            case 16: entry->maximumReviewInterval = asUint; break;
            case 21: entry->leechAction = static_cast<int>(asUint); break;
            case 22: entry->leechThreshold = asUint; break;
            case 33: entry->reviewOrder = static_cast<int>(asUint); break;
            case 36: entry->questionAction = static_cast<int>(asUint); break;
            case 43: entry->answerAction = static_cast<int>(asUint); break;
            }
        } else if (varint && (field->first == 23 || field->first == 26)) {
            const auto value = bodyReader.readVarint();
            if (!value) {
                fail(error, bodyReader.error());
                return false;
            }
            if (field->first == 23) {
                entry->disableAutoplay = *value != 0;
            } else {
                entry->skipQuestionWhenReplayingAnswer = *value != 0;
            }
        } else if (field->second == 5
                   && (field->first == 11 || field->first == 37 || field->first == 40
                       || field->first == 41 || field->first == 42)) {
            const auto bytes = bodyReader.readFixedBytes(4);
            if (!bytes) {
                fail(error, bodyReader.error());
                return false;
            }
            const float value = readFixed32(bytes->constData());
            switch (field->first) {
            case 11: entry->initialEase = value; break;
            case 37: entry->desiredRetention = value; break;
            case 40: entry->historicalRetention = value; break;
            case 41: entry->secondsToShowQuestion = value; break;
            case 42: entry->secondsToShowAnswer = value; break;
            }
        } else if (!bodyReader.skip(field->second)) {
            fail(error, bodyReader.error());
            return false;
        }
    }

    auto readFloats = [error](const QByteArray &body, int field,
                              QVector<float> *out) -> bool {
        ankiwire::Reader r(body);
        while (!r.atEnd()) {
            const auto t = r.nextTag();
            if (!t) {
                fail(error, r.error());
                return false;
            }
            if (t->first == field && t->second == 2) {
                const auto blob = r.readLengthDelimited();
                if (!blob || blob->size() % 4 != 0) {
                    fail(error, QStringLiteral("步长字段长度异常"));
                    return false;
                }
                for (int i = 0; i < blob->size(); i += 4) {
                    out->push_back(readFixed32(blob->constData() + i));
                }
            } else if (t->first == field && t->second == 5) {
                const auto bytes = r.readFixedBytes(4);
                if (!bytes) {
                    fail(error, r.error());
                    return false;
                }
                out->push_back(readFixed32(bytes->constData()));
            } else if (!r.skip(t->second)) {
                fail(error, r.error());
                return false;
            }
        }
        return true;
    };
    return readFloats(entry->configRaw, 1, &entry->learnSteps)
        && readFloats(entry->configRaw, 2, &entry->relearnSteps)
        && readFloats(entry->configRaw, 4, &entry->easyDaysPercentages)
        && readFloats(entry->configRaw, 6, &entry->fsrsParams6)
        && readFloats(entry->configRaw, 5, &entry->fsrsParams5)
        && readFloats(entry->configRaw, 3, &entry->fsrsParams4);
}

} // namespace

DeckConfigsForUpdateData decodeDeckConfigsForUpdate(const QByteArray &reply, QString *error)
{
    DeckConfigsForUpdateData data;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            // ConfigWithExtra { DeckConfig config = 1; uint32 use_count = 2; }
            const auto extra = reader.readLengthDelimited();
            if (!extra) {
                fail(error, reader.error());
                return {};
            }
            DeckConfigEntry entry;
            ankiwire::Reader extraReader(*extra);
            while (!extraReader.atEnd()) {
                const auto inner = extraReader.nextTag();
                if (!inner) {
                    fail(error, extraReader.error());
                    return {};
                }
                if (inner->first == 1 && inner->second == 2) {
                    const auto config = extraReader.readLengthDelimited();
                    if (!config) {
                        fail(error, extraReader.error());
                        return {};
                    }
                    if (!parseDeckConfig(*config, &entry, error)) {
                        return {};
                    }
                } else if (!extraReader.skip(inner->second)) {
                    fail(error, extraReader.error());
                    return {};
                }
            }
            data.configs.push_back(entry);
        } else if (tag->first == 3 && tag->second == 2) {
            // DeckConfigsForUpdate.defaults: Anki's fallback config, whose
            // fsrs_params_6 holds the FSRS-6 defaults for unsaved presets.
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return {};
            }
            if (!parseDeckConfig(*body, &data.defaults, error)) {
                return {};
            }
        } else if (tag->first == 2 && tag->second == 2) {
            // CurrentDeck { string name = 1; int64 config_id = 2; … }
            const auto deck = reader.readLengthDelimited();
            if (!deck) {
                fail(error, reader.error());
                return {};
            }
            ankiwire::Reader deckReader(*deck);
            while (!deckReader.atEnd()) {
                const auto field = deckReader.nextTag();
                if (!field) {
                    fail(error, deckReader.error());
                    return {};
                }
                if (field->first == 1 && field->second == 2) {
                    const auto name = deckReader.readLengthDelimited();
                    if (!name) {
                        fail(error, deckReader.error());
                        return {};
                    }
                    data.deckName = QString::fromUtf8(*name);
                } else if (field->first == 2 && field->second == 0) {
                    const auto id = deckReader.readVarint();
                    if (!id) {
                        fail(error, deckReader.error());
                        return {};
                    }
                    data.currentConfigId = static_cast<qint64>(*id);
                } else if (field->first == 4 && field->second == 2) {
                    // CurrentDeck.Limits: keep the raw body and echo it back.
                    const auto limits = deckReader.readLengthDelimited();
                    if (!limits) {
                        fail(error, deckReader.error());
                        return {};
                    }
                    data.currentDeckLimitsRaw = *limits;
                    ankiwire::Reader limitsReader(*limits);
                    while (!limitsReader.atEnd()) {
                        const auto limit = limitsReader.nextTag();
                        if (!limit) {
                            fail(error, limitsReader.error());
                            return {};
                        }
                        if (limit->first == 1 && limit->second == 0) {
                            const auto value = limitsReader.readVarint();
                            if (!value) {
                                fail(error, limitsReader.error());
                                return {};
                            }
                            data.hasReviewLimit = true;
                            data.reviewLimit = static_cast<uint32_t>(*value);
                        } else if (limit->first == 2 && limit->second == 0) {
                            const auto value = limitsReader.readVarint();
                            if (!value) {
                                fail(error, limitsReader.error());
                                return {};
                            }
                            data.hasNewLimit = true;
                            data.newLimit = static_cast<uint32_t>(*value);
                        } else if (limit->first == 7 && limit->second == 5) {
                            const auto bytes = limitsReader.readFixedBytes(4);
                            if (!bytes) {
                                fail(error, limitsReader.error());
                                return {};
                            }
                            data.hasRetentionOverride = true;
                            data.retentionOverride = readFixed32(bytes->constData());
                        } else if (!limitsReader.skip(limit->second)) {
                            fail(error, limitsReader.error());
                            return {};
                        }
                    }
                } else if (!deckReader.skip(field->second)) {
                    fail(error, deckReader.error());
                    return {};
                }
            }
        } else if (tag->first == 7 && tag->second == 0) {
            // DeckConfigsForUpdate.new_cards_ignore_review_limit
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.newCardsIgnoreReviewLimit = *value != 0;
        } else if (tag->first == 8 && tag->second == 0) {
            // DeckConfigsForUpdate.fsrs (collection-level switch)
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.fsrs = *value != 0;
        } else if (tag->first == 9 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.applyAllParentLimits = *value != 0;
        } else if (tag->first == 11 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.fsrsHealthCheck = *value != 0;
        } else if (tag->first == 6 && tag->second == 2) {
            const auto text = reader.readLengthDelimited();
            if (!text) {
                fail(error, reader.error());
                return {};
            }
            data.cardStateCustomizer = QString::fromUtf8(*text);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return data;
}

QByteArray encodeEditedConfig(const QByteArray &originalConfigRaw, uint32_t newPerDay,
                              uint32_t reviewsPerDay, const QVector<float> &learnSteps,
                              const QVector<float> &relearnSteps, float initialEase)
{
    // Pass-through: keep every other field (FSRS weights, limits, bury flags…)
    // byte-for-byte, re-emit only the five edited ones.
    QByteArray out;
    if (!copyFieldsExcept(originalConfigRaw, {1, 2, 9, 10, 11}, &out)) {
        return {};
    }
    appendFloatList(out, 1, learnSteps);
    appendFloatList(out, 2, relearnSteps);
    ankiwire::appendInt64(out, 9, newPerDay);
    ankiwire::appendInt64(out, 10, reviewsPerDay);
    if (initialEase > 0) {
        ankiwire::appendTag(out, 11, 5);
        appendFixed32(out, initialEase);
    }
    return out;
}

QByteArray encodeEditedEasyDays(const QByteArray &originalConfigRaw, const QVector<float> &percentages)
{
    QByteArray out;
    if (!copyFieldsExcept(originalConfigRaw, {4}, &out)) {
        return {};
    }
    appendFloatList(out, 4, percentages);
    return out;
}

QByteArray encodeConfigWithFsrsParams(const QByteArray &originalConfigRaw,
                                      const QVector<float> &params)
{
    QByteArray out;
    if (!copyFieldsExcept(originalConfigRaw, {6}, &out)) {
        return {};
    }
    appendFloatList(out, 6, params);
    return out;
}

QByteArray encodeConfigWithFsrsEdits(const QByteArray &originalConfigRaw,
                                     const QVector<float> &easyDaysPercentages,
                                     uint32_t maximumReviewInterval, float desiredRetention)
{
    QByteArray out;
    if (!copyFieldsExcept(originalConfigRaw, {4, 16, 37}, &out)) {
        return {};
    }
    appendFloatList(out, 4, easyDaysPercentages);
    ankiwire::appendTag(out, 37, 5);
    appendFixed32(out, desiredRetention);
    ankiwire::appendInt64(out, 16, maximumReviewInterval);
    return out;
}

QByteArray wrapDeckConfig(const QByteArray &originalDeckConfigRaw, const QByteArray &newConfigBody)
{
    QByteArray out;
    if (!copyFieldsExcept(originalDeckConfigRaw, {5}, &out)) {
        return {};
    }
    ankiwire::appendMessage(out, 5, newConfigBody);
    return out;
}

QByteArray encodeUpdateDeckConfigs(qint64 deckId, const DeckConfigUpdateRequest &request)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, deckId);
    for (const QByteArray &config : request.configs) {
        ankiwire::appendMessage(out, 2, config);
    }
    for (const qint64 removed : request.removedConfigIds) {
        ankiwire::appendInt64(out, 3, removed);
    }
    ankiwire::appendInt64(out, 4, request.mode);
    ankiwire::appendString(out, 5, request.cardStateCustomizer);
    if (!request.currentDeckLimitsRaw.isEmpty()) {
        ankiwire::appendMessage(out, 6, request.currentDeckLimitsRaw);
    }
    ankiwire::appendBool(out, 7, request.newCardsIgnoreReviewLimit);
    ankiwire::appendBool(out, 8, request.fsrs);
    ankiwire::appendBool(out, 9, request.applyAllParentLimits);
    ankiwire::appendBool(out, 11, request.fsrsHealthCheck);
    return out;
}

QByteArray encodeConfigLimits(const QByteArray &templateRaw, const DeckLimitOverrides &overrides)
{
    QByteArray out;
    if (!copyFieldsExcept(templateRaw, {1, 2, 7}, &out)) {
        return {};
    }
    if (overrides.hasReviewLimit) {
        ankiwire::appendTag(out, 1, 0);
        ankiwire::appendVarint(out, overrides.reviewLimit);
    }
    if (overrides.hasNewLimit) {
        ankiwire::appendTag(out, 2, 0);
        ankiwire::appendVarint(out, overrides.newLimit);
    }
    if (overrides.hasRetentionOverride) {
        ankiwire::appendTag(out, 7, 5);
        appendFixed32(out, overrides.retentionOverride);
    }
    return out;
}

QByteArray encodeDeckConfigIdentity(const QByteArray &raw, qint64 id, const QString &name)
{
    QByteArray out;
    if (!copyFieldsExcept(raw, {1, 2}, &out)) {
        return {};
    }
    ankiwire::appendInt64(out, 1, id);
    ankiwire::appendString(out, 2, name);
    return out;
}

} // namespace ankodec

DeckOptionsDialog::DeckOptionsDialog(AnkiBackend *backend, qint64 deckId, QWidget *parent)
    : QDialog(parent), m_backend(backend), m_deckId(deckId)
{
    setWindowTitle(QStringLiteral("牌组选项"));
    setMinimumWidth(640);

    QString error;
    m_data = m_backend->getDeckConfigsForUpdate(deckId, &error);
    const DeckConfigEntry *config = m_data.current();

    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout();
    m_newPerDay = new QLineEdit(this);
    m_reviewsPerDay = new QLineEdit(this);
    m_learnSteps = new QLineEdit(this);
    m_learnSteps->setToolTip(QStringLiteral("分钟，用空格分隔，如 1 10"));
    m_relearnSteps = new QLineEdit(this);
    m_initialEase = new QDoubleSpinBox(this);
    m_initialEase->setRange(1.3, 5.0);
    m_initialEase->setSingleStep(0.05);
    m_initialEase->setDecimals(2);

    if (config) {
        m_config = *config;
        m_haveConfig = true;
        setWindowTitle(QStringLiteral("牌组选项 — %1（配置：%2）")
                           .arg(m_data.deckName.isEmpty() ? QStringLiteral("?")
                                                          : m_data.deckName,
                                config->name));
        m_originalRaw = config->raw;
        m_originalConfigRaw = config->configRaw;
        m_newPerDay->setText(QString::number(config->newPerDay));
        m_reviewsPerDay->setText(QString::number(config->reviewsPerDay));
        m_learnSteps->setText(stepsToString(config->learnSteps));
        m_relearnSteps->setText(stepsToString(config->relearnSteps));
        m_initialEase->setValue(config->initialEase > 0 ? config->initialEase : 2.5);
    } else {
        setWindowTitle(QStringLiteral("牌组选项 — 读取失败"));
        m_initialEase->setValue(2.5);
    }

    // B61 · 预设管理：复制/重命名/删除。删除后牌组恢复默认预设，因此直接关闭对话框。
    auto *presetRow = new QHBoxLayout();
    m_presetLabel = new QLabel(this);
    auto *duplicateButton = new QPushButton(QStringLiteral("复制预设…"), this);
    auto *renameButton = new QPushButton(QStringLiteral("重命名…"), this);
    m_deletePreset = new QPushButton(QStringLiteral("删除预设"), this);
    presetRow->addWidget(m_presetLabel, 1);
    presetRow->addWidget(duplicateButton);
    presetRow->addWidget(renameButton);
    presetRow->addWidget(m_deletePreset);
    layout->addLayout(presetRow);
    connect(duplicateButton, &QPushButton::clicked, this, &DeckOptionsDialog::duplicatePreset);
    connect(renameButton, &QPushButton::clicked, this, &DeckOptionsDialog::renamePreset);
    connect(m_deletePreset, &QPushButton::clicked, this, &DeckOptionsDialog::removePreset);

    form->addRow(QStringLiteral("新卡/日"), m_newPerDay);
    form->addRow(QStringLiteral("复习/日"), m_reviewsPerDay);
    form->addRow(QStringLiteral("学习步长"), m_learnSteps);
    form->addRow(QStringLiteral("重学步长"), m_relearnSteps);
    form->addRow(QStringLiteral("初始难易度"), m_initialEase);

    // B60 · FSRS 区块：目标保留率、最大间隔、简单日与两个集合级开关。
    auto *fsrsTitle = new QLabel(QStringLiteral("FSRS"), this);
    QFont sectionFont = fsrsTitle->font();
    sectionFont.setBold(true);
    fsrsTitle->setFont(sectionFont);
    form->addRow(fsrsTitle);
    m_fsrsEnabled = new QCheckBox(QStringLiteral("启用 FSRS 调度"), this);
    m_fsrsEnabled->setObjectName(QStringLiteral("fsrsEnabled"));
    m_fsrsEnabled->setToolTip(QStringLiteral("关闭后回到旧的 SM-2 调度，但保留已训练的参数"));
    m_desiredRetention = new QDoubleSpinBox(this);
    m_desiredRetention->setObjectName(QStringLiteral("desiredRetention"));
    m_desiredRetention->setRange(0.70, 0.97);
    m_desiredRetention->setSingleStep(0.01);
    m_desiredRetention->setDecimals(2);
    m_desiredRetention->setValue(0.90);
    m_maximumInterval = new QSpinBox(this);
    m_maximumInterval->setObjectName(QStringLiteral("maxInterval"));
    m_maximumInterval->setRange(1, 36500);
    m_maximumInterval->setSuffix(QStringLiteral(" 天"));
    m_maximumInterval->setValue(36500);
    m_newCardsIgnoreReviewLimit = new QCheckBox(
        QStringLiteral("新卡不受每日复习上限限制"), this);
    m_newCardsIgnoreReviewLimit->setObjectName(QStringLiteral("newCardsIgnore"));

    auto *easyRow = new QWidget(this);
    auto *easyLayout = new QHBoxLayout(easyRow);
    easyLayout->setContentsMargins(0, 0, 0, 0);
    easyLayout->setSpacing(4);
    static const char *const kWeekdays[7] = {"周一", "周二", "周三", "周四", "周五", "周六",
                                             "周日"};
    for (int i = 0; i < 7; ++i) {
        auto *chip = new QPushButton(QString::fromUtf8(kWeekdays[i]), easyRow);
        chip->setObjectName(QStringLiteral("easyDay"));
        chip->setCursor(Qt::PointingHandCursor);
        chip->setToolTip(QStringLiteral("点击在 100% → 50% → 0% 之间切换"));
        connect(chip, &QPushButton::clicked, this, [this, i]() { cycleEasyDay(i); });
        m_easyDayChips.push_back(chip);
        easyLayout->addWidget(chip);
    }
    easyLayout->addStretch(1);

    form->addRow(m_fsrsEnabled);
    form->addRow(QStringLiteral("目标保留率"), m_desiredRetention);
    form->addRow(QStringLiteral("最大间隔"), m_maximumInterval);
    form->addRow(QStringLiteral("简单日负荷"), easyRow);
    form->addRow(m_newCardsIgnoreReviewLimit);

    // B62 · 单牌组覆盖：留空表示继承预设。proto3 optional，所以 0 与缺失不同。
    auto *overrideTitle = new QLabel(QStringLiteral("当前牌组覆盖（留空继承预设）"), this);
    overrideTitle->setFont(sectionFont);
    form->addRow(overrideTitle);
    m_newLimitOverride = new QLineEdit(this);
    m_reviewLimitOverride = new QLineEdit(this);
    m_retentionOverride = new QLineEdit(this);
    m_newLimitOverride->setObjectName(QStringLiteral("newLimitOverride"));
    m_reviewLimitOverride->setObjectName(QStringLiteral("reviewLimitOverride"));
    m_retentionOverride->setObjectName(QStringLiteral("retentionOverride"));
    for (QLineEdit *edit : {m_newLimitOverride, m_reviewLimitOverride, m_retentionOverride}) {
        edit->setPlaceholderText(QStringLiteral("继承预设"));
    }
    m_retentionOverride->setToolTip(QStringLiteral("0.70–0.97；留空继承预设"));
    form->addRow(QStringLiteral("新卡/日覆盖"), m_newLimitOverride);
    form->addRow(QStringLiteral("复习/日覆盖"), m_reviewLimitOverride);
    form->addRow(QStringLiteral("期望保留率覆盖"), m_retentionOverride);

    if (config) {
        m_easyDays = config->easyDaysPercentages.size() == 7
            ? config->easyDaysPercentages
            : QVector<float>(7, 1.0f);
        m_desiredRetention->setValue(config->desiredRetention > 0
                                         ? config->desiredRetention
                                         : 0.90);
        m_maximumInterval->setValue(config->maximumReviewInterval > 0
                                        ? static_cast<int>(config->maximumReviewInterval)
                                        : 36500);
        m_fsrsEnabled->setChecked(m_data.fsrs);
        m_newCardsIgnoreReviewLimit->setChecked(m_data.newCardsIgnoreReviewLimit);
        if (m_data.hasNewLimit) {
            m_newLimitOverride->setText(QString::number(m_data.newLimit));
        }
        if (m_data.hasReviewLimit) {
            m_reviewLimitOverride->setText(QString::number(m_data.reviewLimit));
        }
        if (m_data.hasRetentionOverride) {
            m_retentionOverride->setText(QString::number(m_data.retentionOverride, 'f', 2));
        }
    } else {
        m_easyDays = QVector<float>(7, 1.0f);
        m_fsrsEnabled->setEnabled(false);
        m_newCardsIgnoreReviewLimit->setEnabled(false);
        m_desiredRetention->setEnabled(false);
        m_maximumInterval->setEnabled(false);
        easyRow->setEnabled(false);
    }
    for (int i = 0; i < m_easyDayChips.size(); ++i) {
        updateEasyDayChip(i);
    }

    layout->addLayout(form);

    // B58 · FSRS 优化器：读取当前预设的复习历史训练参数，成功后写回同一预设。
    auto *fsrsRow = new QHBoxLayout();
    m_optimizeButton = new QPushButton(QStringLiteral("优化 FSRS 参数"), this);
    m_optimizeButton->setEnabled(m_haveConfig);
    m_optimizeButton->setToolTip(QStringLiteral("用当前预设的复习历史训练 FSRS-6 参数并保存"));
    m_fsrsStatus = new QLabel(this);
    m_fsrsStatus->setWordWrap(true);
    fsrsRow->addWidget(m_optimizeButton);
    fsrsRow->addWidget(m_fsrsStatus, 1);
    layout->addLayout(fsrsRow);
    connect(m_optimizeButton, &QPushButton::clicked, this, &DeckOptionsDialog::optimizeFsrs);

    // B57 · FSRS 模拟器入口。模拟只读预设参数，不写回集合。
    auto *simulatorButton = new QPushButton(QStringLiteral("FSRS 学习量模拟器…"), this);
    simulatorButton->setEnabled(config != nullptr);
    const QString deckName = m_data.deckName;
    connect(simulatorButton, &QPushButton::clicked, this, [this, deckName]() {
        FsrsSimulatorDialog dialog(m_backend, m_deckId, deckName, this);
        dialog.exec();
    });
    layout->addWidget(simulatorButton);

    auto *buttons = new QHBoxLayout();
    auto *saveButton = new QPushButton(QStringLiteral("保存"), this);
    saveButton->setObjectName(QStringLiteral("save"));
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), this);
    saveButton->setEnabled(config != nullptr);
    saveButton->setDefault(true);
    buttons->addStretch(1);
    buttons->addWidget(cancelButton);
    buttons->addWidget(saveButton);
    layout->addLayout(buttons);

    connect(saveButton, &QPushButton::clicked, this, &DeckOptionsDialog::save);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    if (m_haveConfig) {
        int paramCount = m_config.fsrsParams6.size();
        if (paramCount == 0) {
            paramCount = m_config.fsrsParams5.size();
        }
        if (paramCount == 0) {
            paramCount = m_config.fsrsParams4.size();
        }
        m_fsrsStatus->setText(
            paramCount > 0
                ? QStringLiteral("已保存 %1 个 FSRS 参数%2")
                      .arg(paramCount)
                      .arg(m_data.fsrs ? QString() : QStringLiteral(" · 集合未启用 FSRS"))
                : QStringLiteral("尚未保存 FSRS 参数；优化后写入当前预设。"));
    } else {
        m_fsrsStatus->setText(QStringLiteral("无法读取预设，FSRS 功能不可用。"));
    }
    updatePresetUi();

    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"), error);
    }
}

void DeckOptionsDialog::reloadConfig()
{
    QString error;
    m_data = m_backend->getDeckConfigsForUpdate(m_deckId, &error);
    const DeckConfigEntry *config = m_data.current();
    m_haveConfig = config != nullptr;
    if (config) {
        m_config = *config;
        m_originalRaw = config->raw;
        m_originalConfigRaw = config->configRaw;
    }
    if (m_optimizeButton) {
        m_optimizeButton->setEnabled(m_haveConfig);
    }
    if (m_fsrsStatus) {
        if (m_haveConfig) {
            int paramCount = m_config.fsrsParams6.size();
            if (paramCount == 0) {
                paramCount = m_config.fsrsParams5.size();
            }
            if (paramCount == 0) {
                paramCount = m_config.fsrsParams4.size();
            }
            m_fsrsStatus->setText(QStringLiteral("已保存 %1 个 FSRS 参数%2")
                                      .arg(paramCount)
                                      .arg(m_data.fsrs ? QString()
                                                       : QStringLiteral(" · 集合未启用 FSRS")));
        } else {
            m_fsrsStatus->setText(QStringLiteral("无法读取预设，FSRS 功能不可用。"));
        }
    }
    updatePresetUi();
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"), error);
    }
}

void DeckOptionsDialog::updatePresetUi()
{
    if (!m_presetLabel) {
        return;
    }
    if (!m_haveConfig) {
        m_presetLabel->setText(QStringLiteral("当前预设：—"));
        if (m_deletePreset) {
            m_deletePreset->setEnabled(false);
        }
        return;
    }
    m_presetLabel->setText(QStringLiteral("当前预设：%1").arg(m_config.name));
    m_deletePreset->setEnabled(m_config.id != 1);
    setWindowTitle(QStringLiteral("牌组选项 — %1（配置：%2）")
                       .arg(m_data.deckName.isEmpty() ? QStringLiteral("?") : m_data.deckName,
                            m_config.name));
}

void DeckOptionsDialog::duplicatePreset()
{
    if (!m_haveConfig) {
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(
                             this, QStringLiteral("复制调度预设"),
                             QStringLiteral("新预设名称："), QLineEdit::Normal,
                             m_config.name + QStringLiteral(" 副本"), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    QString error;
    if (!m_backend->duplicateDeckConfig(m_deckId, name, &error)) {
        QMessageBox::warning(this, QStringLiteral("复制预设"),
                             error.isEmpty() ? QStringLiteral("复制失败") : error);
        return;
    }
    reloadConfig();
    QMessageBox::information(this, QStringLiteral("复制预设"),
                             QStringLiteral("已复制并应用新预设。"));
}

void DeckOptionsDialog::renamePreset()
{
    if (!m_haveConfig) {
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(
                             this, QStringLiteral("重命名调度预设"),
                             QStringLiteral("新的预设名称："), QLineEdit::Normal, m_config.name, &ok)
                             .trimmed();
    if (!ok || name.isEmpty() || name == m_config.name) {
        return;
    }
    QString error;
    if (!m_backend->renameDeckConfig(m_deckId, name, &error)) {
        QMessageBox::warning(this, QStringLiteral("重命名预设"),
                             error.isEmpty() ? QStringLiteral("重命名失败") : error);
        return;
    }
    reloadConfig();
}

void DeckOptionsDialog::removePreset()
{
    if (!m_haveConfig || m_config.id == 1) {
        return;
    }
    if (QMessageBox::question(
            this, QStringLiteral("删除预设"),
            QStringLiteral("删除后使用该预设的牌组将改用默认预设。确定删除吗？"))
        != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_backend->removeDeckConfig(m_deckId, &error)) {
        QMessageBox::warning(this, QStringLiteral("删除预设"),
                             error.isEmpty() ? QStringLiteral("删除失败") : error);
        return;
    }
    accept();
}

void DeckOptionsDialog::optimizeFsrs()
{
    if (!m_haveConfig) {
        return;
    }
    qint64 ignoreMs = 0;
    const QString date = m_config.ignoreRevlogsBeforeDate.trimmed();
    if (!date.isEmpty()) {
        const QDate parsed = QDate::fromString(date, QStringLiteral("yyyy-MM-dd"));
        if (!parsed.isValid()) {
            QMessageBox::warning(
                this, QStringLiteral("FSRS 优化"),
                QStringLiteral("FSRS 忽略日期无效：%1（请使用 YYYY-MM-DD）。").arg(date));
            return;
        }
        // Anki stores the cutoff as UTC days since the epoch.
        ignoreMs = parsed.startOfDay(Qt::UTC).toMSecsSinceEpoch();
    }

    FsrsParamsRequest request;
    request.search = m_config.paramSearch.trimmed();
    if (request.search.isEmpty()) {
        QString preset = m_config.name;
        preset.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
        preset.replace(QStringLiteral("\""), QStringLiteral("\\\""));
        request.search = QStringLiteral("preset:\"%1\" -is:suspended").arg(preset);
    }
    request.currentParams = m_config.fsrsParams6;
    if (request.currentParams.isEmpty()) {
        request.currentParams = m_config.fsrsParams5;
    }
    if (request.currentParams.isEmpty()) {
        request.currentParams = m_config.fsrsParams4;
    }
    request.ignoreRevlogsBeforeMs = ignoreMs;
    request.numOfRelearningSteps = static_cast<uint32_t>(m_config.relearnSteps.size());
    request.healthCheck = m_data.fsrsHealthCheck;

    m_optimizeButton->setEnabled(false);
    m_optimizeButton->setText(QStringLiteral("优化中…"));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();
    QString error;
    const FsrsParamsResult result = m_backend->computeFsrsParams(request, &error);
    QApplication::restoreOverrideCursor();
    m_optimizeButton->setText(QStringLiteral("优化 FSRS 参数"));
    m_optimizeButton->setEnabled(true);

    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("FSRS 优化"),
                             QStringLiteral("FSRS 优化失败：%1").arg(error));
        return;
    }
    if (result.params.isEmpty()) {
        QMessageBox::warning(
            this, QStringLiteral("FSRS 优化"),
            QStringLiteral("FSRS 优化没有返回参数；请确认集合中有足够的复习记录。"));
        return;
    }

    const QByteArray newConfig =
        ankodec::encodeConfigWithFsrsParams(m_originalConfigRaw, result.params);
    const QByteArray wrapped = newConfig.isEmpty()
        ? QByteArray()
        : ankodec::wrapDeckConfig(m_originalRaw, newConfig);
    if (wrapped.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("FSRS 优化"),
                             QStringLiteral("重建调度预设失败（原配置无法解析）。"));
        return;
    }
    if (!m_backend->updateDeckConfigs(m_deckId, wrapped, &error)) {
        QMessageBox::warning(this, QStringLiteral("FSRS 优化"),
                             error.isEmpty() ? QStringLiteral("保存失败") : error);
        return;
    }

    reloadConfig();
    QString detail = QStringLiteral("已用 %1 条复习记录训练并保存 %2 个 FSRS-6 参数。")
                         .arg(result.fsrsItems)
                         .arg(result.params.size());
    if (m_data.fsrsHealthCheck) {
        detail += result.healthCheckPassed ? QStringLiteral("\n健康检查通过。")
                                           : QStringLiteral("\n健康检查未通过，参数仍已保存。");
    }
    QMessageBox::information(this, QStringLiteral("FSRS 优化"), detail);
}

void DeckOptionsDialog::updateEasyDayChip(int index)
{
    if (index < 0 || index >= m_easyDayChips.size() || index >= m_easyDays.size()) {
        return;
    }
    static const char *const kWeekdays[7] = {"周一", "周二", "周三", "周四", "周五", "周六",
                                             "周日"};
    const float value = m_easyDays[index];
    QPushButton *chip = m_easyDayChips[index];
    const QString percent = value >= 0.999f ? QStringLiteral("100%")
        : value >= 0.499f                   ? QStringLiteral("50%")
                                            : QStringLiteral("0%");
    chip->setText(QStringLiteral("%1 %2").arg(QString::fromUtf8(kWeekdays[index]), percent));
    if (value >= 0.999f) {
        chip->setStyleSheet(QStringLiteral("padding:4px 6px;"));
    } else if (value >= 0.499f) {
        chip->setStyleSheet(QStringLiteral(
            "padding:4px 6px; background:#ffe6b0; border:1px solid #e0a030;"));
    } else {
        chip->setStyleSheet(QStringLiteral(
            "padding:4px 6px; color:#8a8f98; border:1px dashed #b9bec6;"));
    }
}

void DeckOptionsDialog::cycleEasyDay(int index)
{
    if (index < 0 || index >= m_easyDays.size()) {
        return;
    }
    const float current = m_easyDays[index];
    m_easyDays[index] = current >= 0.999f ? 0.5f : (current >= 0.499f ? 0.0f : 1.0f);
    updateEasyDayChip(index);
}

void DeckOptionsDialog::save()
{
    bool newOk = false;
    bool reviewsOk = false;
    const uint32_t newPerDay = m_newPerDay->text().trimmed().toUInt(&newOk);
    const uint32_t reviewsPerDay = m_reviewsPerDay->text().trimmed().toUInt(&reviewsOk);
    bool learnOk = false;
    bool relearnOk = false;
    const QVector<float> learnSteps = stepsFromString(m_learnSteps->text(), &learnOk);
    const QVector<float> relearnSteps = stepsFromString(m_relearnSteps->text(), &relearnOk);
    if (!newOk || !reviewsOk || !learnOk || !relearnOk) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"),
                             QStringLiteral("数值格式不对：上限要整数，步长用空格分隔的分钟数。"));
        return;
    }

    const QByteArray newConfig = ankodec::encodeEditedConfig(
        m_originalConfigRaw, newPerDay, reviewsPerDay, learnSteps, relearnSteps,
        static_cast<float>(m_initialEase->value()));
    if (newConfig.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"),
                             QStringLiteral("重建配置失败（原配置无法解析）。"));
        return;
    }
    QByteArray withFsrs;
    if (m_haveConfig) {
        withFsrs = ankodec::encodeConfigWithFsrsEdits(
            newConfig, m_easyDays, static_cast<uint32_t>(m_maximumInterval->value()),
            static_cast<float>(m_desiredRetention->value()));
        if (withFsrs.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("牌组选项"),
                                 QStringLiteral("重建 FSRS 配置失败（原配置无法解析）。"));
            return;
        }
    } else {
        withFsrs = newConfig;
    }
    const QByteArray wrapped = ankodec::wrapDeckConfig(m_originalRaw, withFsrs);
    if (wrapped.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"),
                             QStringLiteral("封装配置失败（原配置无法解析）。"));
        return;
    }

    DeckConfigSwitches switches;
    switches.cardStateCustomizer = m_data.cardStateCustomizer;

    DeckLimitOverrides overrides;
    auto parseLimit = [](const QLineEdit *edit, bool *has, uint32_t *value) -> bool {
        const QString text = edit->text().trimmed();
        if (text.isEmpty()) {
            *has = false;
            return true;
        }
        bool ok = false;
        const uint parsed = text.toUInt(&ok);
        if (!ok || parsed > 100000) {
            return false;
        }
        *has = true;
        *value = parsed;
        return true;
    };
    if (!parseLimit(m_newLimitOverride, &overrides.hasNewLimit, &overrides.newLimit)
        || !parseLimit(m_reviewLimitOverride, &overrides.hasReviewLimit,
                       &overrides.reviewLimit)) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"),
                             QStringLiteral("牌组上限必须是非负整数（0–100000），或留空继承预设。"));
        return;
    }
    const QString retentionText = m_retentionOverride->text().trimmed();
    if (!retentionText.isEmpty()) {
        bool ok = false;
        const double value = retentionText.toDouble(&ok);
        if (!ok || value < 0.70 || value > 0.97) {
            QMessageBox::warning(
                this, QStringLiteral("牌组选项"),
                QStringLiteral("期望保留率覆盖必须在 0.70 到 0.97 之间，或留空继承预设。"));
            return;
        }
        overrides.hasRetentionOverride = true;
        overrides.retentionOverride = static_cast<float>(value);
    }
    const QByteArray limitsRaw = ankodec::encodeConfigLimits(m_data.currentDeckLimitsRaw, overrides);
    if (limitsRaw.isEmpty()
        && (!m_data.currentDeckLimitsRaw.isEmpty() || overrides.hasNewLimit
            || overrides.hasReviewLimit || overrides.hasRetentionOverride)) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"),
                             QStringLiteral("重建牌组上限失败（原配置无法解析）。"));
        return;
    }
    switches.currentDeckLimitsRaw = limitsRaw;
    switches.newCardsIgnoreReviewLimit = m_newCardsIgnoreReviewLimit->isChecked();
    switches.fsrs = m_fsrsEnabled->isChecked();
    switches.applyAllParentLimits = m_data.applyAllParentLimits;
    switches.fsrsHealthCheck = m_data.fsrsHealthCheck;

    QString error;
    if (!m_backend->updateDeckConfigs(m_deckId, wrapped, switches, &error)) {
        QMessageBox::warning(this, QStringLiteral("保存牌组选项"),
                             error.isEmpty() ? QStringLiteral("保存失败") : error);
        return;
    }
    accept();
}
