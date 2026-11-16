#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

class AnkiBackend;
class QComboBox;
class QFormLayout;
class QPlainTextEdit;

/// Add-note dialog, first slice: plain-text field editors, deck + notetype
/// combos. Newlines become <br> on save so multiline text survives the HTML
/// field; the rich-text WebView2 editor is a later batch.
class AddNoteDialog : public QDialog
{
    Q_OBJECT
public:
    explicit AddNoteDialog(AnkiBackend *backend, QWidget *parent = nullptr);

private slots:
    void rebuildFields();
    void save();

private:
    AnkiBackend *m_backend = nullptr;
    QComboBox *m_deck = nullptr;
    QComboBox *m_notetype = nullptr;
    QFormLayout *m_fieldsForm = nullptr;
    QList<QPlainTextEdit *> m_fieldEditors;
    QPlainTextEdit *m_lastFocusedField = nullptr;
    QVector<qint64> m_notetypeIds;
};
