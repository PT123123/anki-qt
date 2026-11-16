#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

class AnkiBackend;
class QLineEdit;
class QListWidget;

/// Wiki-style backlinks (B16): fields keep the literal [[cardId]] (optionally
/// [[cardId|alias]]); only the rendered face turns it into a link. Nothing here
/// touches field text, the DB schema or rslib.

/// The face script: [[digits]] / [[digits|alias]] text nodes become
/// <a class="qt-cardlink" data-card-id="…">; a click posts
/// {type:"anki-cardlink", cardId:"…"} (string, so 64-bit ids stay exact).
QString cardLinkMarkersScript();

/// Decodes that message. False for anything else the page may post.
bool decodeCardLinkMessage(const QString &json, qint64 *cardId);

/// The clipboard / editor form: [[1234567890]].
QString cardLinkText(qint64 cardId);

/// rslib regex search matching [[id]] and [[id|alias]] but not [[idExtra]].
QString cardLinkSearchQuery(qint64 cardId);

/// Field HTML as a one-line plain label (tags stripped, entities decoded,
/// whitespace collapsed, truncated for list rows).
QString plainFieldLabel(const QString &html);

struct CardBacklink
{
    qint64 cardId = 0;
    QString label;
};

/// Cards whose note fields link to cardId, newest search order, capped at 12.
/// The current card's own note is excluded (a self-link is not a backlink).
QVector<CardBacklink> cardBacklinks(AnkiBackend *backend, qint64 cardId, QString *error);

/// Search-and-pick dialog for the editor's "insert card link" action.
/// exec() then selectedCardId(); 0 when cancelled.
class CardLinkPickerDialog : public QDialog
{
    Q_OBJECT

public:
    explicit CardLinkPickerDialog(AnkiBackend *backend, QWidget *parent = nullptr);
    qint64 selectedCardId() const { return m_selected; }

private:
    void runSearch();
    void acceptSelection();

    AnkiBackend *m_backend = nullptr;
    QLineEdit *m_query = nullptr;
    QListWidget *m_results = nullptr;
    QVector<qint64> m_ids;
    qint64 m_selected = 0;
};