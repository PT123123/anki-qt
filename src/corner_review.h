#pragma once

#include <QDialog>

class AnkiBackend;
class ReviewerView;

/// B25 · Corner Review: a small always-on-top study window parked in the
/// bottom-right corner. It reuses the full ReviewerView (HTML cards, audio,
/// rating keys), so a corner popup shows exactly what the main reviewer does.
class CornerReviewWindow : public QDialog
{
    Q_OBJECT
public:
    explicit CornerReviewWindow(AnkiBackend *backend, QWidget *parent = nullptr);

    /// Loads deckId and shows the window bottom-right. False when nothing due.
    bool pop(qint64 deckId, const QString &mediaDir);

private:
    ReviewerView *m_review = nullptr;
};
