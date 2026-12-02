#include "editor.h"

#include "anki_backend.h"
#include "addons.h"
#include "cardlink.h"
#include "notelink.h"
#include "voice_recorder.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QComboBox>
#include <QCompleter>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QKeyEvent>
#include <QMimeData>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QStringListModel>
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
        editor->installEventFilter(this);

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

    QStringList tags;
    for (const QString &tag : m_tags->text().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const QString trimmed = tag.trimmed();
        if (!trimmed.isEmpty()) {
            tags.push_back(trimmed);
        }
    }

    QString error;
    // Native NoteFieldsCheck: stop on an effectively-empty first field even
    // when it only looks non-empty after strip_html. Duplicate/cloze states
    // are informational only; Anki lets the user save anyway.
    if (m_backend->noteFieldsCheck(notetypeId, fields, &error) == 1) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"),
                             QStringLiteral("第一个字段不能为空。"));
        return;
    }
    error.clear();

    const qint64 noteId = m_backend->addNoteWithTags(
        notetypeId, m_deck->itemData(deckIndex).toLongLong(), fields, tags, &error);
    if (noteId <= 0) {
        QMessageBox::warning(this, QStringLiteral("添加卡片"),
                             error.isEmpty() ? QStringLiteral("保存失败") : error);
        return;
    }
    ++m_addedCount;
    QString preview = fields.first();
    preview.replace(QLatin1String("<br>"), QLatin1String(" "));
    if (preview.size() > 40) {
        preview = preview.left(40) + QStringLiteral("…");
    }
    auto *item = new QListWidgetItem(QStringLiteral("#%1 · %2").arg(noteId).arg(preview));
    item->setData(Qt::UserRole, noteId);
    m_history->insertItem(0, item);
    while (m_history->count() > 20) {
        delete m_history->takeItem(m_history->count() - 1);
    }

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

void AddNoteDialog::attachMedia()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入媒体"), QString(),
        QStringLiteral("媒体文件 (*.png *.jpg *.jpeg *.gif *.bmp *.webp *.svg *.avif "
                       "*.ico *.mp3 *.ogg *.opus *.wav *.m4a *.flac *.mp4 *.webm *.mov)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const QString stored = m_backend->addMediaFromPath(path, &error);
    if (stored.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入媒体"),
                             error.isEmpty() ? QStringLiteral("媒体导入失败") : error);
        return;
    }
    QPlainTextEdit *target = m_lastFocusedField;
    if (!m_fieldEditors.contains(target)) {
        target = m_fieldEditors.isEmpty() ? nullptr : m_fieldEditors.first();
    }
    if (!target) {
        return;
    }
    const QString suffix = QFileInfo(stored).suffix().toLower();
    const bool image =
        QStringLiteral("png jpg jpeg gif bmp webp svg avif ico").split(QLatin1Char(' ')).contains(suffix);
    if (image) {
        target->insertPlainText(QStringLiteral("<img src=\"%1\">").arg(stored));
    } else {
        target->insertPlainText(QStringLiteral("[sound:%1]").arg(stored));
    }
    target->setFocus();
}

bool AddNoteDialog::eventFilter(QObject *watched, QEvent *event)
{
    // Ctrl+V with an image on the clipboard (screenshot, copied picture)
    // stores the image in the media folder and inserts it inline, instead of
    // silently dropping the paste because the field only takes text.
    if (event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->matches(QKeySequence::Paste)) {
            const QMimeData *mime = QApplication::clipboard()->mimeData();
            auto *field = qobject_cast<QPlainTextEdit *>(watched);
            if (field && mime && mime->hasImage() && !mime->hasText()) {
                const QImage image = qvariant_cast<QImage>(mime->imageData());
                if (!image.isNull()) {
                    QByteArray bytes;
                    QBuffer buffer(&bytes);
                    buffer.open(QIODevice::WriteOnly);
                    if (image.save(&buffer, "PNG")) {
                        QString error;
                        const QString stored = m_backend->storeMediaFile(
                            QStringLiteral("pasted-%1.png")
                                .arg(QDateTime::currentMSecsSinceEpoch()),
                            bytes, &error);
                        if (!stored.isEmpty()) {
                            field->insertPlainText(QStringLiteral("<img src=\"%1\">").arg(stored));
                            return true;
                        }
                    }
                }
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

void AddNoteDialog::toggleRecording()
{
    if (m_recorder->isRecording()) {
        m_recorder->stop();
        return;
    }
    const QString path = QDir(QDir::tempPath()).filePath(
        QStringLiteral("anki-qt-rec-%1.wav").arg(QDateTime::currentMSecsSinceEpoch()));
    QString error;
    if (!m_recorder->start(path, &error)) {
        QMessageBox::warning(this, QStringLiteral("录音"),
                             error.isEmpty() ? QStringLiteral("无法开始录音") : error);
        return;
    }
    m_recordPath = path;
    m_recordButton->setText(QStringLiteral("停止录音"));
}

void AddNoteDialog::recordingFinished(const QString &path)
{
    m_recordButton->setText(QStringLiteral("录音"));
    QString error;
    const QString stored = m_backend->addMediaFromPath(path, &error);
    QFile::remove(path);
    m_recordPath.clear();
    if (stored.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("录音"),
                             error.isEmpty() ? QStringLiteral("录音导入失败") : error);
        return;
    }
    QPlainTextEdit *target = m_lastFocusedField;
    if (!m_fieldEditors.contains(target)) {
        target = m_fieldEditors.isEmpty() ? nullptr : m_fieldEditors.first();
    }
    if (target) {
        target->insertPlainText(QStringLiteral("[sound:%1]").arg(stored));
        target->setFocus();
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
    m_tags = new QLineEdit(this);
    m_tags->setPlaceholderText(QStringLiteral("空格分隔，例如 日语::词汇 未掌握"));
    m_tags->setClearButtonEnabled(true);
    m_tagModel = new QStringListModel(this);
    m_tagCompleter = new QCompleter(m_tagModel, this);
    m_tagCompleter->setCaseSensitivity(Qt::CaseInsensitive);
    m_tagCompleter->setCompletionMode(QCompleter::PopupCompletion);
    m_tagCompleter->setWidget(m_tags);
    form->addRow(QStringLiteral("标签"), m_tags);
    // Complete only the trailing space-separated tag, using the collection's
    // native complete_tag search (the same suggestion source Anki uses).
    connect(m_tags, &QLineEdit::textEdited, this, [this](const QString &) {
        const QString text = m_tags->text();
        const QString token = text.mid(text.lastIndexOf(QLatin1Char(' ')) + 1);
        if (token.isEmpty()) {
            m_tagModel->setStringList(QStringList());
            m_tagCompleter->popup()->hide();
            return;
        }
        QString error;
        const QStringList suggestions = m_backend->completeTag(token, 10, &error);
        if (!error.isEmpty() || suggestions.isEmpty()) {
            m_tagModel->setStringList(QStringList());
            m_tagCompleter->popup()->hide();
            return;
        }
        m_tagModel->setStringList(suggestions);
        m_tagCompleter->setCompletionPrefix(token);
        m_tagCompleter->complete();
    });
    connect(m_tagCompleter, QOverload<const QString &>::of(&QCompleter::activated), this,
            [this](const QString &choice) {
                const QString text = m_tags->text();
                const int start = text.lastIndexOf(QLatin1Char(' ')) + 1;
                m_tags->setText(text.left(start) + choice + QLatin1Char(' '));
                m_tags->setCursorPosition(m_tags->text().size());
            });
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
    auto *attach = new QPushButton(QStringLiteral("媒体…"), this);
    attach->setToolTip(QStringLiteral("F3 · 导入图片/音频/视频并插入当前字段"));
    toolsLayout->addWidget(attach);
    m_recordButton = new QPushButton(QStringLiteral("录音"), this);
    m_recordButton->setToolTip(QStringLiteral("F5 · 录制本人口述，停止后导入并插入 [sound:]"));
    toolsLayout->addWidget(m_recordButton);
    toolsLayout->addStretch(1);
    layout->addWidget(toolsRow);
    layout->addLayout(m_fieldsForm);

    layout->addWidget(new QLabel(QStringLiteral("最近添加"), this));
    m_history = new QListWidget(this);
    m_history->setMaximumHeight(88);
    m_history->setToolTip(QStringLiteral("本次会话里刚刚保存的笔记"));
    layout->addWidget(m_history);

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
    connect(attach, &QPushButton::clicked, this, &AddNoteDialog::attachMedia);
    auto *mediaShortcut = new QShortcut(QKeySequence(Qt::Key_F3), this);
    connect(mediaShortcut, &QShortcut::activated, this, &AddNoteDialog::attachMedia);
    m_recorder = new VoiceRecorder(this);
    connect(m_recorder, &VoiceRecorder::finished, this, &AddNoteDialog::recordingFinished);
    connect(m_recordButton, &QPushButton::clicked, this, &AddNoteDialog::toggleRecording);
    auto *recordShortcut = new QShortcut(QKeySequence(Qt::Key_F5), this);
    connect(recordShortcut, &QShortcut::activated, this, &AddNoteDialog::toggleRecording);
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

    auto *tagsForm = new QFormLayout();
    m_tagsEdit = new QLineEdit(this);
    m_tagsEdit->setText(m_tags.join(QLatin1Char(' ')));
    m_tagsEdit->setClearButtonEnabled(true);
    tagsForm->addRow(QStringLiteral("标签"), m_tagsEdit);
    layout->addLayout(tagsForm);

    // 双链：编辑既有笔记时也能插入卡片链接和笔记双链，和新增对话框一致。
    auto insertTarget = [this]() -> QPlainTextEdit * {
        QPlainTextEdit *target = m_lastFocusedField;
        if (!m_fieldEditors.contains(target)) {
            target = m_fieldEditors.isEmpty() ? nullptr : m_fieldEditors.first();
        }
        return target;
    };
    auto *linkRow = new QHBoxLayout();
    auto *insertCard = new QPushButton(QStringLiteral("插入卡片链接…"), this);
    insertCard->setObjectName(QStringLiteral("editInsertCardLink"));
    insertCard->setToolTip(QStringLiteral("搜索一张已有卡片，把 [[卡片id]] 插进当前字段"));
    connect(insertCard, &QPushButton::clicked, this, [this, insertTarget]() {
        CardLinkPickerDialog picker(m_backend, this);
        if (picker.exec() != QDialog::Accepted || picker.selectedCardId() <= 0) {
            return;
        }
        if (QPlainTextEdit *target = insertTarget()) {
            target->insertPlainText(cardLinkText(picker.selectedCardId()));
            target->setFocus();
        }
    });
    auto *insertNote = new QPushButton(QStringLiteral("插入笔记双链…"), this);
    insertNote->setObjectName(QStringLiteral("editInsertNoteLink"));
    insertNote->setToolTip(QStringLiteral("搜索一条已有笔记，把 [[笔记名]] 插进当前字段"));
    connect(insertNote, &QPushButton::clicked, this, [this, insertTarget]() {
        NoteLinkPickerDialog picker(m_backend, this);
        if (picker.exec() != QDialog::Accepted || picker.selectedTitle().isEmpty()) {
            return;
        }
        if (QPlainTextEdit *target = insertTarget()) {
            target->insertPlainText(QStringLiteral("[[%1]]").arg(picker.selectedTitle()));
            target->setFocus();
        }
    });
    linkRow->addWidget(insertCard);
    linkRow->addWidget(insertNote);
    linkRow->addStretch(1);
    layout->addLayout(linkRow);
    if (!m_fieldEditors.isEmpty()) {
        m_lastFocusedField = m_fieldEditors.first();
    }
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (auto *field = qobject_cast<QPlainTextEdit *>(now)) {
            if (m_fieldEditors.contains(field)) {
                m_lastFocusedField = field;
            }
        }
    });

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
    QStringList tags;
    for (const QString &tag : m_tagsEdit->text().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const QString trimmed = tag.trimmed();
        if (!trimmed.isEmpty()) {
            tags.push_back(trimmed);
        }
    }
    updated.tags = tags;
    updated.fields = fields;
    QString error;
    if (!m_backend->updateNotes({updated}, &error)) {
        QMessageBox::warning(this, QStringLiteral("编辑笔记"),
                             error.isEmpty() ? QStringLiteral("保存失败") : error);
        return;
    }
    accept();
}
