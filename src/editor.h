#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

class AnkiBackend;
class QComboBox;
class QFormLayout;
class QLabel;
class QPlainTextEdit;
class QPushButton;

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

private slots:
    void rebuildFields();
    void save();

private:
    AnkiBackend *m_backend = nullptr;
    QComboBox *m_deck = nullptr;
    QComboBox *m_notetype = nullptr;
    QFormLayout *m_fieldsForm = nullptr;
    QLabel *m_hint = nullptr;
    QList<QPlainTextEdit *> m_fieldEditors;
    QVector<QPushButton *> m_fieldPins;
    QStringList m_fieldNames;
    QPlainTextEdit *m_lastFocusedField = nullptr;
    QVector<qint64> m_notetypeIds;
    int m_addedCount = 0;
};