#include "deckoptions.h"

#include "anki_backend.h"
#include "proto_wire.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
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
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (skip.contains(tag->first)) {
            if (!reader.skip(tag->second)) {
                return false;
            }
            continue;
        }
        switch (tag->second) {
        case 0: {
            const auto value = reader.readVarint();
            if (!value) {
                return false;
            }
            ankiwire::appendTag(*out, tag->first, 0);
            ankiwire::appendVarint(*out, *value);
            break;
        }
        case 1: {
            // fixed64 carries no length prefix
            const auto bytes = reader.readFixedBytes(8);
            if (!bytes) {
                return false;
            }
            ankiwire::appendTag(*out, tag->first, 1);
            out->append(*bytes);
            break;
        }
        case 2: {
            const auto payload = reader.readLengthDelimited();
            if (!payload) {
                return false;
            }
            ankiwire::appendTag(*out, tag->first, 2);
            ankiwire::appendVarint(*out, static_cast<quint64>(payload->size()));
            out->append(*payload);
            break;
        }
        case 5: {
            // fixed32 carries no length prefix
            const auto bytes = reader.readFixedBytes(4);
            if (!bytes) {
                return false;
            }
            ankiwire::appendTag(*out, tag->first, 5);
            out->append(*bytes);
            break;
        }
        default:
            return false;
        }
    }
    return true;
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
                    entry.raw = *config;
                    ankiwire::Reader configReader(*config);
                    while (!configReader.atEnd()) {
                        const auto field = configReader.nextTag();
                        if (!field) {
                            fail(error, configReader.error());
                            return {};
                        }
                        if (field->first == 1 && field->second == 0) {
                            const auto id = configReader.readVarint();
                            if (!id) {
                                fail(error, configReader.error());
                                return {};
                            }
                            entry.id = static_cast<qint64>(*id);
                        } else if (field->first == 2 && field->second == 2) {
                            const auto name = configReader.readLengthDelimited();
                            if (!name) {
                                fail(error, configReader.error());
                                return {};
                            }
                            entry.name = QString::fromUtf8(*name);
                        } else if (field->first == 5 && field->second == 2) {
                            const auto body = configReader.readLengthDelimited();
                            if (!body) {
                                fail(error, configReader.error());
                                return {};
                            }
                            entry.configRaw = *body;
                        } else if (!configReader.skip(field->second)) {
                            fail(error, configReader.error());
                            return {};
                        }
                    }
                    // Config: learn_steps=1 / relearn_steps=2 (packed float),
                    // new_per_day=9, reviews_per_day=10, initial_ease=11 (wt5),
                    // disable_autoplay=23, skip_question_when_replaying_answer=26.
                    ankiwire::Reader bodyReader(entry.configRaw);
                    while (!bodyReader.atEnd()) {
                        const auto field = bodyReader.nextTag();
                        if (!field) {
                            fail(error, bodyReader.error());
                            return {};
                        }
                        if (field->first == 9 && field->second == 0) {
                            const auto value = bodyReader.readVarint();
                            if (!value) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.newPerDay = static_cast<uint32_t>(*value);
                        } else if (field->first == 10 && field->second == 0) {
                            const auto value = bodyReader.readVarint();
                            if (!value) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.reviewsPerDay = static_cast<uint32_t>(*value);
                        } else if (field->first == 11 && field->second == 5) {
                            const auto bytes = bodyReader.readFixedBytes(4);
                            if (!bytes) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.initialEase = readFixed32(bytes->constData());
                        } else if (field->first == 23 && field->second == 0) {
                            const auto value = bodyReader.readVarint();
                            if (!value) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.disableAutoplay = *value != 0;
                        } else if (field->first == 26 && field->second == 0) {
                            const auto value = bodyReader.readVarint();
                            if (!value) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.skipQuestionWhenReplayingAnswer = *value != 0;
                        } else if (field->first == 36 && field->second == 0) {
                            const auto value = bodyReader.readVarint();
                            if (!value) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.questionAction = static_cast<int>(*value);
                        } else if (field->first == 41 && field->second == 5) {
                            const auto bytes = bodyReader.readFixedBytes(4);
                            if (!bytes) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.secondsToShowQuestion = readFixed32(bytes->constData());
                        } else if (field->first == 42 && field->second == 5) {
                            const auto bytes = bodyReader.readFixedBytes(4);
                            if (!bytes) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.secondsToShowAnswer = readFixed32(bytes->constData());
                        } else if (field->first == 43 && field->second == 0) {
                            const auto value = bodyReader.readVarint();
                            if (!value) {
                                fail(error, bodyReader.error());
                                return {};
                            }
                            entry.answerAction = static_cast<int>(*value);
                        } else if (!bodyReader.skip(field->second)) {
                            fail(error, bodyReader.error());
                            return {};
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
                    if (!readFloats(entry.configRaw, 1, &entry.learnSteps)
                        || !readFloats(entry.configRaw, 2, &entry.relearnSteps)
                        || !readFloats(entry.configRaw, 4, &entry.easyDaysPercentages)) {
                        return {};
                    }
                } else if (!extraReader.skip(inner->second)) {
                    fail(error, extraReader.error());
                    return {};
                }
            }
            data.configs.push_back(entry);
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
                } else if (!deckReader.skip(field->second)) {
                    fail(error, deckReader.error());
                    return {};
                }
            }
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

QByteArray wrapDeckConfig(const QByteArray &originalDeckConfigRaw, const QByteArray &newConfigBody)
{
    QByteArray out;
    if (!copyFieldsExcept(originalDeckConfigRaw, {5}, &out)) {
        return {};
    }
    ankiwire::appendMessage(out, 5, newConfigBody);
    return out;
}

QByteArray encodeUpdateDeckConfigs(qint64 deckId, const QByteArray &deckConfigRaw)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, deckId);
    ankiwire::appendMessage(out, 2, deckConfigRaw);
    return out;
}

} // namespace ankodec

DeckOptionsDialog::DeckOptionsDialog(AnkiBackend *backend, qint64 deckId, QWidget *parent)
    : QDialog(parent), m_backend(backend), m_deckId(deckId)
{
    setWindowTitle(QStringLiteral("牌组选项"));
    setMinimumWidth(360);

    QString error;
    const DeckConfigsForUpdateData data = m_backend->getDeckConfigsForUpdate(deckId, &error);
    const DeckConfigEntry *config = data.current();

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
        setWindowTitle(QStringLiteral("牌组选项 — %1（配置：%2）")
                           .arg(data.deckName.isEmpty() ? QStringLiteral("?") : data.deckName,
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

    form->addRow(QStringLiteral("新卡/日"), m_newPerDay);
    form->addRow(QStringLiteral("复习/日"), m_reviewsPerDay);
    form->addRow(QStringLiteral("学习步长"), m_learnSteps);
    form->addRow(QStringLiteral("重学步长"), m_relearnSteps);
    form->addRow(QStringLiteral("初始难易度"), m_initialEase);
    layout->addLayout(form);

    auto *buttons = new QVBoxLayout();
    auto *saveButton = new QPushButton(QStringLiteral("保存"), this);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), this);
    saveButton->setEnabled(config != nullptr);
    buttons->addWidget(saveButton);
    buttons->addWidget(cancelButton);
    layout->addLayout(buttons);

    connect(saveButton, &QPushButton::clicked, this, &DeckOptionsDialog::save);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"), error);
    }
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
    const QByteArray wrapped = ankodec::wrapDeckConfig(m_originalRaw, newConfig);
    if (wrapped.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("牌组选项"),
                             QStringLiteral("封装配置失败（原配置无法解析）。"));
        return;
    }

    QString error;
    if (!m_backend->updateDeckConfigs(m_deckId, wrapped, &error)) {
        QMessageBox::warning(this, QStringLiteral("保存牌组选项"),
                             error.isEmpty() ? QStringLiteral("保存失败") : error);
        return;
    }
    accept();
}
