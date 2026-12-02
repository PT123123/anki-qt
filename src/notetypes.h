#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

#include "sched_codec.h"

class AnkiBackend;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTableWidget;

/// B54 · note type / template manager. Ported from anki-gpui's add-note
/// note-type management: pick a note type, rename it, add/rename/remove/reorder
/// fields, add/remove templates and edit their front/back/browser sources and
/// CSS, then write the whole Notetype back through update_notetype. Backup
/// actions create one of Anki's stock note types, delete a type after showing
/// its use count, and restore a modified stock type.
class NotetypeManagerDialog : public QDialog
{
    Q_OBJECT

public:
    explicit NotetypeManagerDialog(AnkiBackend *backend, QWidget *parent = nullptr);

    /// The type currently shown (0 when the list is empty).
    qint64 currentNotetypeId() const { return m_currentId; }
    /// Reloads the list from the backend. Called after a successful save.
    void refresh();

private:
    void selectNotetype(qint64 id);
    void loadCurrent(qint64 id);
    void populateFields();
    void populateTemplates();
    void flushTemplateEditors();
    void setDirty(bool dirty);
    bool confirmDiscard();
    void saveCurrent();
    void addStock(int kind);
    void deleteCurrent();
    void restoreCurrent();
    void chooseSortField();
    void markDirty();

    AnkiBackend *m_backend = nullptr;
    QListWidget *m_list = nullptr;
    QLineEdit *m_name = nullptr;
    QLabel *m_kind = nullptr;
    QComboBox *m_sortField = nullptr;
    QTableWidget *m_fields = nullptr;
    QTableWidget *m_templates = nullptr;
    QLineEdit *m_templateName = nullptr;
    QPlainTextEdit *m_templateFront = nullptr;
    QPlainTextEdit *m_templateBack = nullptr;
    QPlainTextEdit *m_css = nullptr;
    QLabel *m_status = nullptr;

    NotetypeData m_current;
    QString m_lastError;
    qint64 m_currentId = 0;
    int m_templateRow = -1;
    bool m_dirty = false;
    bool m_populating = false;
};
