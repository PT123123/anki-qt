#include "reviewer.h"

#include "anki_backend.h"
#include "card_host.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMetaObject>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// Windows virtual-key codes the CardHost accelerator bridge forwards.
constexpr int VkSpace = 0x20;
constexpr int VkReturn = 0x0D;
constexpr int VkEscape = 0x1B;
constexpr int VkDigit1 = 0x31;
constexpr int VkNumpad1 = 0x61;
constexpr int VkControlZ = 0x5A; // bridge only forwards Z while Ctrl is held

const char *const kRatingNames[4] = {"忘记", "困难", "良好", "简单"};

} // namespace

ReviewerView::ReviewerView(AnkiBackend *backend, QWidget *parent)
    : QWidget(parent), m_backend(backend)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_card = new CardHost(this);
    connect(m_card, &CardHost::acceleratorKeyPressed, this, &ReviewerView::onAccelerator);
    connect(m_card, &CardHost::failedToInitialize, this, [this](const QString &message) {
        QMessageBox::warning(this, QStringLiteral("卡片区不可用"), message);
    });
    layout->addWidget(m_card, 1);

    auto *bar = new QWidget(this);
    auto *barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(6, 6, 6, 6);
    barLayout->setSpacing(6);

    m_back = new QPushButton(QStringLiteral("返回 (Esc)"), bar);
    connect(m_back, &QPushButton::clicked, this, &ReviewerView::finished);

    m_status = new QLabel(bar);
    m_timerLabel = new QLabel(bar);

    m_showAnswer = new QPushButton(QStringLiteral("显示答案 (空格)"), bar);
    connect(m_showAnswer, &QPushButton::clicked, this, &ReviewerView::showAnswer);

    m_undo = new QPushButton(QStringLiteral("撤销"), bar);
    m_undo->setEnabled(false);
    m_undo->setToolTip(QStringLiteral("撤销上一步 (Ctrl+Z)"));
    connect(m_undo, &QPushButton::clicked, this, &ReviewerView::undoLastAnswer);

    m_more = new QPushButton(QStringLiteral("更多"), bar);
    auto *moreMenu = new QMenu(m_more);
    moreMenu->addAction(QStringLiteral("暂停/恢复当前卡"), this, &ReviewerView::toggleSuspend);
    auto *flagMenu = moreMenu->addMenu(QStringLiteral("标记旗帜"));
    flagMenu->addAction(QStringLiteral("无旗帜"), this, [this]() { setFlagOnCurrent(0); });
    flagMenu->addAction(QStringLiteral("红"), this, [this]() { setFlagOnCurrent(1); });
    flagMenu->addAction(QStringLiteral("橙"), this, [this]() { setFlagOnCurrent(2); });
    flagMenu->addAction(QStringLiteral("绿"), this, [this]() { setFlagOnCurrent(3); });
    flagMenu->addAction(QStringLiteral("蓝"), this, [this]() { setFlagOnCurrent(4); });
    m_more->setMenu(moreMenu);

    barLayout->addWidget(m_back);
    barLayout->addWidget(m_status, 1);
    barLayout->addWidget(m_timerLabel);
    barLayout->addWidget(m_showAnswer);
    for (int rating = 0; rating < 4; ++rating) {
        auto *button = new QPushButton(bar);
        button->setVisible(false);
        connect(button, &QPushButton::clicked, this, [this, rating]() { answer(rating); });
        m_ease[rating] = button;
        barLayout->addWidget(button);
    }
    barLayout->addWidget(m_undo);
    barLayout->addWidget(m_more);
    layout->addWidget(bar);

    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &ReviewerView::updateTimerLabel);
}

void ReviewerView::setMediaDirectory(const QString &dir)
{
    m_card->setMediaDirectory(dir);
}

bool ReviewerView::start(qint64 deckId)
{
    m_deckId = deckId;
    m_answeredCount = 0;
    QString error;
    if (!m_backend->setCurrentDeck(deckId, &error)) {
        QMessageBox::warning(this, QStringLiteral("进入复习"),
                             error.isEmpty() ? QStringLiteral("切换牌组失败") : error);
        return false;
    }
    if (!fetchQueue()) {
        QMessageBox::information(this, QStringLiteral("复习"),
                                 QStringLiteral("该牌组当前没有到期卡片。"));
        return false;
    }
    return true;
}

bool ReviewerView::fetchQueue()
{
    QString error;
    const QueuedCards queued = m_backend->getQueuedCards(1, false, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("获取复习队列"), error);
        return false;
    }
    m_todayString = m_backend->studiedToday(&error);
    updateCounts(queued);
    refreshUndoAction();
    if (queued.cards.isEmpty()) {
        return false;
    }
    m_current = queued.cards.first();
    showQuestion();
    return true;
}

void ReviewerView::showQuestion()
{
    QString error;
    m_rendered = m_backend->renderExistingCard(m_current.cardId, false, &error);
    if (!error.isEmpty()) {
        setCardDocument(QStringLiteral("<p>卡片渲染失败：%1</p>").arg(error.toHtmlEscaped()),
                        QString(), 0);
    } else {
        setCardDocument(m_rendered.questionHtml, m_rendered.css, m_current.templateOrd);
    }

    m_showingAnswer = false;
    m_showAnswer->setVisible(true);
    for (auto *button : m_ease) {
        button->setVisible(false);
    }
    m_questionTime.restart();
    m_timer.start();
    updateTimerLabel();
}

void ReviewerView::showAnswer()
{
    if (m_showingAnswer || !m_questionTime.isValid()) {
        return;
    }
    m_showingAnswer = true;
    m_showAnswer->setVisible(false);
    setCardDocument(m_rendered.answerHtml, m_rendered.css, m_current.templateOrd);

    for (int rating = 0; rating < 4; ++rating) {
        const QByteArray state = ankodec::schedulingStateSlot(m_current.states, 2 + rating);
        const QString interval = ankodec::schedulingIntervalLabel(state);
        m_ease[rating]->setText(interval.isEmpty()
            ? QStringLiteral("%1 (%2)").arg(QString::fromUtf8(kRatingNames[rating])).arg(rating + 1)
            : QStringLiteral("%1 %2 (%3)")
                  .arg(QString::fromUtf8(kRatingNames[rating]), interval)
                  .arg(rating + 1));
        m_ease[rating]->setVisible(true);
    }
}

void ReviewerView::answer(int rating)
{
    if (!m_showingAnswer || rating < 0 || rating > 3) {
        return;
    }
    m_showingAnswer = false;
    m_timer.stop();

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsed = m_questionTime.isValid() ? m_questionTime.elapsed() : 0;
    const uint32_t taken = static_cast<uint32_t>(std::clamp<qint64>(elapsed, 0, 10 * 60 * 1000));

    QString error;
    if (!m_backend->answerCard(m_current.cardId, m_current.states, rating, now, taken, &error)) {
        QMessageBox::warning(this, QStringLiteral("评分"),
                             error.isEmpty() ? QStringLiteral("提交评分失败") : error);
        return;
    }
    ++m_answeredCount;

    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::showCongrats()
{
    m_showAnswer->setVisible(false);
    for (auto *button : m_ease) {
        button->setVisible(false);
    }
    m_timer.stop();
    m_timerLabel->clear();
    m_status->setText(QStringLiteral("全部完成：本次复习 %1 张").arg(m_answeredCount));
    setCardDocument(QStringLiteral(
                        "<div style=\"text-align:center;margin-top:48px;font-size:22px\">本次复习完成</div>"
                        "<div style=\"text-align:center;margin-top:12px;color:#888\">"
                        "已没有到期的卡片，按「返回」回到牌组列表。</div>"),
                    QString(), 0);
}

void ReviewerView::setCardDocument(const QString &bodyHtml, const QString &css, uint32_t ord)
{
    QString html = QStringLiteral("<!doctype html><html><head><meta charset=\"utf-8\">"
                                  "<base href=\"http://%1/\">")
                       .arg(mediaVirtualHost());
    if (!css.isEmpty()) {
        html += QStringLiteral("<style>") + css + QStringLiteral("</style>");
    }
    html += QStringLiteral("</head><body class=\"card card%1\"><div id=\"qa\">").arg(ord + 1);
    html += bodyHtml;
    html += QStringLiteral("</div></body></html>");
    m_card->setHtml(html);
}

void ReviewerView::updateCounts(const QueuedCards &queued)
{
    QString today;
    if (!m_todayString.isEmpty()) {
        today = QStringLiteral(" · %1").arg(m_todayString);
    }
    m_status->setText(QStringLiteral("新 %1 · 学 %2 · 复习 %3 · 已答 %4%5")
                          .arg(queued.newCount)
                          .arg(queued.learningCount)
                          .arg(queued.reviewCount)
                          .arg(m_answeredCount)
                          .arg(today));
}

void ReviewerView::updateTimerLabel()
{
    if (!m_questionTime.isValid()) {
        m_timerLabel->clear();
        return;
    }
    m_timerLabel->setText(QStringLiteral("耗时 %1 秒").arg(m_questionTime.elapsed() / 1000));
}

void ReviewerView::onAccelerator(int key)
{
    // Called from inside the WebView2 accelerator callback; hop back onto the
    // event loop so the backend round trip never runs inside that callback.
    QMetaObject::invokeMethod(this, [this, key]() { handleAccelerator(key); },
                              Qt::QueuedConnection);
}

void ReviewerView::handleAccelerator(int key)
{
    if (key >= VkDigit1 && key <= VkDigit1 + 3) {
        answer(key - VkDigit1);
    } else if (key >= VkNumpad1 && key <= VkNumpad1 + 3) {
        answer(key - VkNumpad1);
    } else if (key == VkSpace || key == VkReturn) {
        if (!m_showingAnswer) {
            showAnswer();
        }
    } else if (key == VkControlZ) {
        undoLastAnswer();
    } else if (key == VkEscape) {
        emit finished();
    }
}

void ReviewerView::undoLastAnswer()
{
    QString error;
    if (!m_backend->undo(&error)) {
        QMessageBox::warning(this, QStringLiteral("撤销"),
                             error.isEmpty() ? QStringLiteral("撤销失败") : error);
        return;
    }
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::refreshUndoAction()
{
    QString error;
    const QString name = m_backend->undoStatus(&error);
    m_undo->setEnabled(!name.isEmpty());
    m_undo->setToolTip(name.isEmpty()
        ? QStringLiteral("没有可撤销的操作")
        : QStringLiteral("撤销：%1 (Ctrl+Z)").arg(name));
}

void ReviewerView::toggleSuspend()
{
    if (m_current.cardId <= 0) {
        return;
    }
    QString error;
    const CardState state = m_backend->cardState(m_current.cardId, &error);
    const bool suspended = error.isEmpty() && state.queue == -1;
    const bool ok = suspended
        ? m_backend->unsuspendCard(m_current.cardId, &error)
        : m_backend->suspendCard(m_current.cardId, &error);
    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("暂停/恢复"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::setFlagOnCurrent(uint32_t flag)
{
    if (m_current.cardId <= 0) {
        return;
    }
    QString error;
    if (!m_backend->setFlag(m_current.cardId, flag, &error)) {
        QMessageBox::warning(this, QStringLiteral("标记旗帜"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
    }
}
