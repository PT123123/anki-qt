#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>

class AnkiBackend;
class QComboBox;
class QCompleter;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QStringListModel;
class VoiceRecorder;

/// Add-note dialog: plain-text field editors, deck + notetype combos.
/// Newlines become <br> on save so multiline text survives the HTML field.
/// B18 · Frozen Fields: a pinned field keeps its value after saving (the
/// dialog stays open for the next note) and the pin + value persist per
/// notetype/field across sessions.
class AddNoteDialog : public QDialog
{
    Q_OBJECT
public:
    explicit AddNoteDialog(AnkiBackend *backend, QWidget *parent = nullptr);
    /// Notes saved in this session; the caller refreshes even when the dialog
    /// was closed without accept() (frozen mode keeps it open after saving).
    int addedCount() const { return m_addedCount; }

    /// B38 · 复习器「复制到新笔记」：预选笔记类型并把字段 HTML 转成可编辑
    /// 纯文本填进来。用户确认后仍走原有 addNote 保存路径。
    void prefill(qint64 notetypeId, const QStringList &fields);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void rebuildFields();
    void save();
    void attachMedia();
    void toggleRecording();
    void recordingFinished(const QString &path);

private:
    AnkiBackend *m_backend = nullptr;
    QComboBox *m_deck = nullptr;
    QComboBox *m_notetype = nullptr;
    QFormLayout *m_fieldsForm = nullptr;
    QLineEdit *m_tags = nullptr;
    QCompleter *m_tagCompleter = nullptr;
    QStringListModel *m_tagModel = nullptr;
    QPushButton *m_recordButton = nullptr;
    VoiceRecorder *m_recorder = nullptr;
    QString m_recordPath;
    QListWidget *m_history = nullptr;
    QLabel *m_hint = nullptr;
    QList<QPlainTextEdit *> m_fieldEditors;
    QVector<QPushButton *> m_fieldPins;
    QStringList m_fieldNames;
    QPlainTextEdit *m_lastFocusedField = nullptr;
    QVector<qint64> m_notetypeIds;
    int m_addedCount = 0;
};

/// B41 · 编辑既有笔记：复选框等只读元信息之外，把字段 HTML 转成纯文本可编辑，
/// 保存走 notes update_notes，保留撤销记录（复习器 `E` 的 qt 对应入口）。
class EditNoteDialog : public QDialog
{
    Q_OBJECT
public:
    EditNoteDialog(AnkiBackend *backend, qint64 noteId, QWidget *parent = nullptr);

private slots:
    void save();

private:
    AnkiBackend *m_backend = nullptr;
    qint64 m_noteId = 0;
    qint64 m_notetypeId = 0;
    uint32_t m_mtimeSecs = 0;
    QStringList m_tags;
    QLineEdit *m_tagsEdit = nullptr;
    QList<QPlainTextEdit *> m_fieldEditors;
    QPlainTextEdit *m_lastFocusedField = nullptr;
    QStringList m_fieldNames;
    bool m_loadFailed = false;
};