#include "editor.h"

#include "anki_backend.h"
#include "addons.h"
#include "cardlink.h"
#include "notelink.h"

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTextCursor>
#include <QTextDocument>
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

void AddNoteDialog::prefill(qint64 notetypeId, const QStringList &fields)
{
    const int index = m_notetypeIds.indexOf(notetypeId);
    if (index < 0) {
        return;
    }
    if (m_notetype->currentIndex() != index) {
        m_notetype->blockSignals(true);
        m_notetype->setCurrentIndex(index);
        m_notetype->blockSignals(false);
        rebuildFields();
    }
    for (int i = 0; i < fields.size() && i < m_fieldEditors.size(); ++i) {
        // 字段是 HTML（<br>、标签…）；编辑器是纯文本，先转成可见文本再填。
        QTextDocument document;
        document.setHtml(fields.at(i));
        m_fieldEditors.at(i)->setPlainText(document.toPlainText());
    }
    if (!m_fieldEditors.isEmpty()) {
        m_fieldEditors.first()->setFocus();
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

    // 双链：按标题找一条笔记，把 [[笔记名]] 插进当前字段。
    auto *insertNoteLink = new QPushButton(QStringLiteral("插入笔记双链…"), this);
    insertNoteLink->setToolTip(QStringLiteral("搜索一条已有笔记，把 [[笔记名]] 插进当前字段"));
    connect(insertNoteLink, &QPushButton::clicked, this, [this]() {
        NoteLinkPickerDialog picker(m_backend, this);
        if (picker.exec() != QDialog::Accepted || picker.selectedTitle().isEmpty()) {
            return;
        }
        QPlainTextEdit *target = m_lastFocusedField;
        if (!m_fieldEditors.contains(target)) {
            target = m_fieldEditors.isEmpty() ? nullptr : m_fieldEditors.first();
        }
        if (target) {
            target->insertPlainText(QStringLiteral("[[%1]]").arg(picker.selectedTitle()));
        }
    });

    // B22 · Quick formatting: wrap the selection of the last focused field.
    auto formatTarget = [this]() -> QPlainTextEdit * {
        QPlainTextEdit *target = m_lastFocusedField;
        if (!m_fieldEditors.contains(target)) {
            target = m_fieldEditors.isEmpty() ? nullptr : m_fieldEditors.first();
        }
        return target;
    };
    auto applyWrap = [this, formatTarget](const QString &open, const QString &close) {
        QPlainTextEdit *target = formatTarget();
        if (!target) {
            return;
        }
        QTextCursor cursor = target->textCursor();
        const addons::WrapResult result =
            addons::wrapSelection(target->toPlainText(), cursor.selectionStart(),
                                  cursor.selectionEnd() - cursor.selectionStart(), open, close);
        target->setPlainText(result.text);
        cursor.setPosition(result.selectionStart);
        cursor.setPosition(result.selectionStart + result.selectionLength, QTextCursor::KeepAnchor);
        target->setTextCursor(cursor);
        target->setFocus();
    };
    auto *bold = new QPushButton(QStringLiteral("粗体"), this);
    bold->setObjectName(QStringLiteral("fmtBold"));
    connect(bold, &QPushButton::clicked, this, [applyWrap]() {
        applyWrap(QStringLiteral("<b>"), QStringLiteral("</b>"));
    });
    auto *italic = new QPushButton(QStringLiteral("斜体"), this);
    italic->setObjectName(QStringLiteral("fmtItalic"));
    connect(italic, &QPushButton::clicked, this, [applyWrap]() {
        applyWrap(QStringLiteral("<i>"), QStringLiteral("</i>"));
    });
    auto *highlight = new QPushButton(QStringLiteral("高亮"), this);
    highlight->setObjectName(QStringLiteral("fmtHighlight"));
    connect(highlight, &QPushButton::clicked, this, [applyWrap]() {
        applyWrap(QStringLiteral("<mark>"), QStringLiteral("</mark>"));
    });
    auto *cloze = new QPushButton(QStringLiteral("挖空"), this);
    cloze->setObjectName(QStringLiteral("fmtCloze"));
    cloze->setToolTip(QStringLiteral("把选区变成 {{cN::…}}，N 自动取当前字段最大编号 +1"));
    connect(cloze, &QPushButton::clicked, this, [this, formatTarget]() {
        QPlainTextEdit *target = formatTarget();
        if (!target) {
            return;
        }
        QTextCursor cursor = target->textCursor();
        const int number = addons::nextClozeNumber(target->toPlainText());
        const addons::WrapResult result =
            addons::clozeSelection(target->toPlainText(), cursor.selectionStart(),
                                   cursor.selectionEnd() - cursor.selectionStart(), number);
        target->setPlainText(result.text);
        cursor.setPosition(result.selectionStart);
        cursor.setPosition(result.selectionStart + result.selectionLength, QTextCursor::KeepAnchor);
        target->setTextCursor(cursor);
        target->setFocus();
    });
    auto *toolsRow = new QWidget(this);
    auto *toolsLayout = new QHBoxLayout(toolsRow);
    toolsLayout->setContentsMargins(0, 0, 0, 0);
    toolsLayout->addWidget(insertLink);
    toolsLayout->addWidget(insertNoteLink);
    toolsLayout->addWidget(bold);
    toolsLayout->addWidget(italic);
    toolsLayout->addWidget(highlight);
    toolsLayout->addWidget(cloze);
    toolsLayout->addStretch(1);
    layout->addWidget(toolsRow);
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

EditNoteDialog::EditNoteDialog(AnkiBackend *backend, qint64 noteId, QWidget *parent)
    : QDialog(parent), m_backend(backend), m_noteId(noteId)
{
    setWindowTitle(QStringLiteral("编辑笔记"));
    setMinimumWidth(460);

    auto *layout = new QVBoxLayout(this);
    QString error;
    const NoteData note = m_backend->note(noteId, &error);
    if (!error.isEmpty() || note.id <= 0) {
        m_loadFailed = true;
        QMessageBox::warning(this, QStringLiteral("编辑笔记"),
                             error.isEmpty() ? QStringLiteral("笔记不存在") : error);
    }
    m_notetypeId = note.notetypeId;
    m_mtimeSecs = note.mtimeSecs;
    m_tags = note.tags;

    QString notetypeName;
    for (const auto &entry : m_backend->notetypeNames(&error)) {
        if (entry.id == note.notetypeId) {
            notetypeName = entry.name;
        }
    }
    auto *typeLabel = new QLabel(notetypeName.isEmpty()
                                     ? QStringLiteral("笔记 #%1").arg(noteId)
                                     : QStringLiteral("%1 · #%2").arg(notetypeName).arg(noteId),
                                 this);
    layout->addWidget(typeLabel);

    auto *form = new QFormLayout();
    const QStringList fieldNames = m_backend->notetypeFieldNames(note.notetypeId, &error);
    for (int i = 0; i < note.fields.size(); ++i) {
        auto *editor = new QPlainTextEdit(this);
        editor->setMaximumHeight(96);
        QTextDocument document;
        document.setHtml(note.fields.at(i));
        editor->setPlainText(document.toPlainText());
        m_fieldEditors.push_back(editor);
        m_fieldNames.push_back(fieldNames.value(i));
        form->addRow(fieldNames.value(i, QStringLiteral("字段%1").arg(i + 1)), editor);
    }
    layout->addLayout(form);

    auto *buttons = new QHBoxLayout();
    auto *saveButton = new QPushButton(QStringLiteral("保存"), this);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), this);
    saveButton->setEnabled(!m_loadFailed);
    buttons->addStretch(1);
    buttons->addWidget(saveButton);
    buttons->addWidget(cancelButton);
    layout->addLayout(buttons);
    connect(saveButton, &QPushButton::clicked, this, &EditNoteDialog::save);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
}

void EditNoteDialog::save()
{
    if (m_loadFailed) {
        return;
    }
    QStringList fields;
    for (QPlainTextEdit *editor : m_fieldEditors) {
        QString text = editor->toPlainText();
        text.replace(QLatin1String("\r\n"), QStringLiteral("<br>"));
        text.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
        fields.push_back(text.trimmed());
    }
    if (fields.isEmpty() || fields.first().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("编辑笔记"),
                             QStringLiteral("第一个字段不能为空。"));
        return;
    }
    NoteData updated;
    updated.id = m_noteId;
    updated.notetypeId = m_notetypeId;
    updated.mtimeSecs = m_mtimeSecs;
    updated.tags = m_tags;
    updated.fields = fields;
    QString error;
    if (!m_backend->updateNotes({updated}, &error)) {
        QMessageBox::warning(this, QStringLiteral("编辑笔记"),
                             error.isEmpty() ? QStringLiteral("保存失败") : error);
        return;
    }
    accept();
}
