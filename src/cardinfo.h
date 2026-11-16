#pragma once

#include <QDialog>

class AnkiBackend;
class QLabel;
class QTableWidget;

/// Card-info window (B14, porting the "Card Info During Review" add-on):
/// the summary fields plus the review-history table, fed by the backend's
/// card_stats (43/0) — the same payload the official card info screen renders.
class CardInfoDialog : public QDialog
{
    Q_OBJECT

public:
    /// Backend failures surface in an inline error label; the dialog stays
    /// open and closable instead of aborting the caller's flow.
    CardInfoDialog(AnkiBackend *backend, qint64 cardId, QWidget *parent = nullptr);

private:
    QLabel *m_error = nullptr;
    QTableWidget *m_history = nullptr;
};
