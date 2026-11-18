#include "corner_review.h"

#include <QGuiApplication>
#include <QRect>
#include <QScreen>
#include <QVBoxLayout>

#include "reviewer.h"

CornerReviewWindow::CornerReviewWindow(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent, Qt::Tool | Qt::WindowStaysOnTopHint | Qt::WindowCloseButtonHint)
{
    setWindowTitle(QStringLiteral("速记复习"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_review = new ReviewerView(backend, this);
    layout->addWidget(m_review);
    // The reviewer's 返回 button already emits finished(); closing the popup
    // returns the user to whatever they were doing.
    connect(m_review, &ReviewerView::finished, this, &QDialog::accept);
    resize(500, 600);
}

bool CornerReviewWindow::pop(qint64 deckId, const QString &mediaDir)
{
    m_review->setMediaDirectory(mediaDir);
    if (!m_review->start(deckId)) {
        return false;
    }
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect area = screen->availableGeometry();
        move(area.right() - width() - 16, area.bottom() - height() - 16);
    }
    show();
    raise();
    activateWindow();
    return true;
}
