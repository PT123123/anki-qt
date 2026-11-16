#include "editor.h"

#include "anki_backend.h"
#include "cardlink.h"

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QVBoxLayout>

void AddNoteDialog::rebuildFields()
{
    for (QPlainTextEdit *editor : m_fieldEditors) {
        editor->deleteLater();
    }
    m_fieldEditors.clear();
    while (m_fieldsForm->rowCount() > 0) {
        m_fieldsForm->removeRow(0);
    }

    const int index = m_notetype->currentIndex();
    if (index < 0 || index >= m_notetypeIds.size()) {
        return;
    }
    QString error;
    const QStringList fieldNames = m_backend->notetypeFieldNames(m_notetypeIds.at(index), &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"), error);
        return;
    }
    for (const QString &name : fieldNames) {
        auto *editor = new QPlainTextEdit(this);
        editor->setMaximumHeight(72);
        m_fieldEditors.push_back(editor);
        m_fieldsForm->addRow(name, editor);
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
    if (m_backend->addNote(m_notetypeIds.at(notetypeIndex),
                           m_deck->itemData(deckIndex).toLongLong(), fields, &error) <= 0) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"),
                             error.isEmpty() ? QStringLiteral("保存失败") : error);
        return;
    }
    accept();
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

    auto *saveButton = new QPushButton(QStringLiteral("保存"), this);
    layout->addWidget(saveButton);

    connect(m_notetype, &QComboBox::currentIndexChanged, this, [this](int) { rebuildFields(); });
    connect(saveButton, &QPushButton::clicked, this, &AddNoteDialog::save);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        auto *field = qobject_cast<QPlainTextEdit *>(now);
        if (m_fieldEditors.contains(field)) {
            m_lastFocusedField = field;
        }
    });
    rebuildFields();
}
