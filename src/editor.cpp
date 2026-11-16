#include "editor.h"

#include "anki_backend.h"
#include "addons.h"
#include "cardlink.h"

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

namespace {
QSettings editorPreferences()
{
    return QSettings(QStringLiteral("PT123123"), QStringLiteral("Anki Qt"));
}
}

void AddNoteDialog::rebuildFields()
{
    for (QPlainTextEdit *editor : m_fieldEditors) {
        editor->deleteLater();
    }
    m_fieldEditors.clear();
    m_fieldPins.clear();
    m_fieldNames.clear();
    while (m_fieldsForm->rowCount() > 0) {
        m_fieldsForm->removeRow(0);
    }

    const int index = m_notetype->currentIndex();
    if (index < 0 || index >= m_notetypeIds.size()) {
        return;
    }
    const qint64 notetypeId = m_notetypeIds.at(index);
    QString error;
    const QStringList fieldNames = m_backend->notetypeFieldNames(notetypeId, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"), error);
        return;
    }
    QSettings prefs = editorPreferences();
    for (const QString &name : fieldNames) {
        auto *editor = new QPlainTextEdit(this);
        editor->setMaximumHeight(72);

        // B18 · Frozen Fields: the pin lives next to the field name. Pinned
        // fields survive saving and their last value is restored on reopen.
        auto *pin = new QPushButton(QStringLiteral("固定"), this);
        pin->setCheckable(true);
        pin->setToolTip(QStringLiteral("固定后保存不清空该字段，连续添加时保留内容"));
        pin->setChecked(prefs.value(addons::frozenFieldKey(notetypeId, name), false).toBool());
        if (pin->isChecked()) {
            editor->setPlainText(prefs.value(addons::frozenValueKey(notetypeId, name)).toString());
        }
        connect(pin, &QPushButton::toggled, this, [notetypeId, name](bool on) {
            editorPreferences().setValue(addons::frozenFieldKey(notetypeId, name), on);
        });

        auto *label = new QWidget(this);
        auto *labelLayout = new QHBoxLayout(label);
        labelLayout->setContentsMargins(0, 0, 0, 0);
        labelLayout->setSpacing(6);
        labelLayout->addWidget(new QLabel(name, label));
        labelLayout->addWidget(pin);

        m_fieldEditors.push_back(editor);
        m_fieldPins.push_back(pin);
        m_fieldNames.push_back(name);
        m_fieldsForm->addRow(label, editor);
    }
}

void AddNoteDialog::save()
{
    const int deckIndex = m_deck->currentIndex();
    const int notetypeIndex = m_notetype->currentIndex();
    if (deckIndex < 0 || notetypeIndex < 0 || notetypeIndex >= m_notetypeIds.size()
        || m_fieldEditors.isEmpty()) {
        return;
    }
    const qint64 notetypeId = m_notetypeIds.at(notetypeIndex);

    QStringList fields;
    for (QPlainTextEdit *editor : m_fieldEditors) {
        // Plain text: newlines must become <br> to survive the HTML field.
        QString text = editor->toPlainText();
        text.replace(QLatin1String("\r\n"), QStringLiteral("<br>"));
        text.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
        fields.push_back(text.trimmed());
    }
    if (fields.first().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"),
                             QStringLiteral("第一个字段不能为空。"));
        return;
    }

    QString error;
    if (m_backend->addNote(notetypeId, m_deck->itemData(deckIndex).toLongLong(), fields, &error) <= 0) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"),
                             error.isEmpty() ? QStringLiteral("保存失败") : error);
        return;
    }
    ++m_addedCount;

    bool anyFrozen = false;
    QSettings prefs = editorPreferences();
    QPlainTextEdit *firstFree = nullptr;
    for (int i = 0; i < m_fieldEditors.size(); ++i) {
        if (m_fieldPins.at(i)->isChecked()) {
            anyFrozen = true;
            prefs.setValue(addons::frozenValueKey(notetypeId, m_fieldNames.at(i)),
                           m_fieldEditors.at(i)->toPlainText());
        } else {
            m_fieldEditors.at(i)->clear();
            if (!firstFree) {
                firstFree = m_fieldEditors.at(i);
            }
        }
    }
    if (!anyFrozen) {
        accept();
        return;
    }
    // Frozen mode: stay open for the next note, pinned values untouched.
    m_hint->setText(QStringLiteral("已添加 %1 条 · 固定字段已保留，可继续添加").arg(m_addedCount));
    if (firstFree) {
        firstFree->setFocus();
    }
}

AddNoteDialog::AddNoteDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent), m_backend(backend)
{
    setWindowTitle(QStringLiteral("添加卡片"));
    setMinimumWidth(420);

    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout();

    m_deck = new QComboBox(this);
    m_notetype = new QComboBox(this);
    m_fieldsForm = new QFormLayout();

    QString error;
    const auto decks = m_backend->deckNames(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"), error);
    }
    for (const auto &deck : decks) {
        m_deck->addItem(deck.name, deck.id);
    }
    const auto notetypes = m_backend->notetypeNames(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"), error);
    }
    for (const auto &notetype : notetypes) {
        m_notetype->addItem(notetype.name, notetype.id);
        m_notetypeIds.push_back(notetype.id);
    }

    form->addRow(QStringLiteral("牌组"), m_deck);
    form->addRow(QStringLiteral("笔记类型"), m_notetype);
    layout->addLayout(form);

    auto *insertLink = new QPushButton(QStringLiteral("插入卡片链接…"), this);
    insertLink->setToolTip(QStringLiteral("搜索一张已有卡片，把 [[卡片id]] 插进当前字段"));
    connect(insertLink, &QPushButton::clicked, this, [this]() {
        CardLinkPickerDialog picker(m_backend, this);
        if (picker.exec() != QDialog::Accepted || picker.selectedCardId() <= 0) {
            return;
        }
        // the field the user last edited (the picker dialog steals focus)
        QPlainTextEdit *target = m_lastFocusedField;
        if (!m_fieldEditors.contains(target)) {
            target = m_fieldEditors.isEmpty() ? nullptr : m_fieldEditors.first();
        }
        if (target) {
            target->insertPlainText(cardLinkText(picker.selectedCardId()));
        }
    });
    layout->addWidget(insertLink);
    layout->addLayout(m_fieldsForm);

    m_hint = new QLabel(this);
    m_hint->setWordWrap(true);
    layout->addWidget(m_hint);

    auto *buttonRow = new QWidget(this);
    auto *buttonLayout = new QHBoxLayout(buttonRow);
    buttonLayout->setContentsMargins(0, 0, 0, 0);
    auto *saveButton = new QPushButton(QStringLiteral("保存"), buttonRow);
    auto *doneButton = new QPushButton(QStringLiteral("完成"), buttonRow);
    doneButton->setToolTip(QStringLiteral("关闭对话框（固定字段的内容已保存）"));
    buttonLayout->addWidget(saveButton);
    buttonLayout->addWidget(doneButton);
    layout->addWidget(buttonRow);

    connect(m_notetype, &QComboBox::currentIndexChanged, this, [this](int) { rebuildFields(); });
    connect(saveButton, &QPushButton::clicked, this, &AddNoteDialog::save);
    connect(doneButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        auto *field = qobject_cast<QPlainTextEdit *>(now);
        if (m_fieldEditors.contains(field)) {
            m_lastFocusedField = field;
        }
    });
    rebuildFields();
}