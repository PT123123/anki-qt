#include "flaglabels.h"

#include "anki_backend.h"
#include "api.h"
#include "proto_wire.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <array>

namespace {

/// generic.Json { bytes json = 1; } —— 取第一个 bytes 字段。
QByteArray jsonPayload(const QByteArray &reply, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == 1 && tag->second == 2) {
            return reader.readLengthDelimited().value_or(QByteArray());
        }
        if (!reader.skip(tag->second)) {
            break;
        }
    }
    if (error) {
        *error = QStringLiteral("config 响应里没有 json 字段");
    }
    return {};
}

int defaultIndexOf(int flag)
{
    return flag - 1;
}

} // namespace

QStringList defaultFlagLabels()
{
    return {QStringLiteral("红旗"), QStringLiteral("橙旗"), QStringLiteral("绿旗"),
            QStringLiteral("蓝旗"), QStringLiteral("粉旗"), QStringLiteral("青旗"),
            QStringLiteral("紫旗")};
}

QStringList loadFlagLabels(AnkiBackend *backend, QString *error)
{
    if (error) {
        error->clear();
    }
    const QStringList defaults = defaultFlagLabels();
    if (!backend) {
        if (error) {
            *error = QStringLiteral("后端未加载");
        }
        return defaults;
    }

    // 用 get_all_config（9/4）而不是 get_config_json（9/0）：刚建好的集合里
    // 这个键还不存在，get_config_json 会报 "No such value: 'flagLabels'"，
    // 但「还没改过旗帜名」是正常状态，不该算读取失败。
    QByteArray reply;
    if (!backend->run(ankiapi::kServiceConfig, ankiapi::kConfigGetAllConfig,
                      QByteArray(), &reply, error)) {
        return defaults;
    }

    const QByteArray payload = jsonPayload(reply, error);
    if (error && !error->isEmpty()) {
        return defaults;
    }

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) {
            *error = QStringLiteral("config 内容不是合法的 JSON 对象");
        }
        return defaults;
    }

    QJsonObject stored;
    const QJsonValue value = document.object().value(QStringLiteral("flagLabels"));
    if (value.isObject()) {
        stored = value.toObject();
    } else if (value.isString()) {
        // 容忍把 JSON 再包成字符串的旧写法。
        QJsonParseError nestedError{};
        const QJsonDocument nested =
            QJsonDocument::fromJson(value.toString().toUtf8(), &nestedError);
        if (nestedError.error == QJsonParseError::NoError && nested.isObject()) {
            stored = nested.object();
        }
    }

    QStringList labels = defaults;
    for (int flag = 1; flag <= 7; ++flag) {
        const QString name = stored.value(QString::number(flag)).toString().trimmed();
        if (!name.isEmpty()) {
            labels[defaultIndexOf(flag)] = name;
        }
    }
    return labels;
}

bool saveFlagLabels(AnkiBackend *backend, const QStringList &labels, QString *error)
{
    if (error) {
        error->clear();
    }
    if (!backend) {
        if (error) {
            *error = QStringLiteral("后端未加载");
        }
        return false;
    }
    if (labels.size() != 7) {
        if (error) {
            *error = QStringLiteral("旗帜名称需要正好 7 项");
        }
        return false;
    }

    // 官方存的是 {"1":"红旗",…}；空白项直接省略，让 Anki 用默认名。
    QJsonObject object;
    for (int flag = 1; flag <= 7; ++flag) {
        const QString label = labels.at(defaultIndexOf(flag)).trimmed();
        if (!label.isEmpty()) {
            object.insert(QString::number(flag), label);
        }
    }
    const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);

    // SetConfigJsonRequest { string key = 1; bytes value_json = 2; bool undoable = 3; }
    QByteArray request;
    ankiwire::appendString(request, 1, QStringLiteral("flagLabels"));
    ankiwire::appendBytes(request, 2, payload);
    ankiwire::appendBool(request, 3, false);

    QByteArray ignored;
    return backend->run(ankiapi::kServiceConfig, ankiapi::kConfigSetConfigJson,
                        request, &ignored, error);
}

FlagLabelDialog::FlagLabelDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent), m_backend(backend)
{
    setWindowTitle(QStringLiteral("旗帜名称"));

    QString error;
    QStringList current = backend ? loadFlagLabels(backend, &error) : defaultFlagLabels();
    if (current.size() != 7) {
        current = defaultFlagLabels();
    }
    const QStringList defaults = defaultFlagLabels();

    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    for (int i = 0; i < 7; ++i) {
        auto *edit = new QLineEdit(this);
        edit->setText(current.at(i));
        edit->setPlaceholderText(defaults.at(i));
        edit->setObjectName(QStringLiteral("flagLabel%1").arg(i + 1));
        m_edits.push_back(edit);
        form->addRow(QStringLiteral("旗标 %1：").arg(i + 1), edit);
    }
    layout->addLayout(form);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    if (!error.isEmpty()) {
        m_status->setText(QStringLiteral("读取旗帜名称失败：%1").arg(error));
    }
    layout->addWidget(m_status);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("保存"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    auto *reset = buttons->addButton(QStringLiteral("恢复默认"), QDialogButtonBox::ResetRole);
    connect(reset, &QPushButton::clicked, this, [this, defaults]() {
        for (int i = 0; i < 7; ++i) {
            m_edits.at(i)->setText(defaults.at(i));
        }
        m_status->setText(QStringLiteral("已填入默认名，保存后生效。"));
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &FlagLabelDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QStringList FlagLabelDialog::labels() const
{
    QStringList out;
    for (QLineEdit *edit : m_edits) {
        out << edit->text().trimmed();
    }
    return out;
}

void FlagLabelDialog::accept()
{
    if (m_backend) {
        QString error;
        if (!saveFlagLabels(m_backend, labels(), &error)) {
            QMessageBox::warning(this, QStringLiteral("旗帜名称"),
                                 error.isEmpty() ? QStringLiteral("保存失败") : error);
            return;
        }
    }
    QDialog::accept();
}
