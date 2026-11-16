#include "cardinfo.h"

#include "anki_backend.h"
#include "cardlink.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

// Local display language for the card-stats payload; units follow the proto
// comments (added/due in epoch seconds, revlog intervals in seconds, ease and
// FSRS values as permill / 0..1 floats).

QString fmtDateTime(qint64 epochSecs)
{
    return QDateTime::fromSecsSinceEpoch(epochSecs).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

const char *const kRatingNames[4] = {"忘记", "困难", "良好", "简单"};

QString fmtButton(uint32_t button)
{
    if (button < 1 || button > 4) {
        return QStringLiteral("—");
    }
    return QStringLiteral("%1 (%2)").arg(QString::fromUtf8(kRatingNames[button - 1])).arg(button);
}

QString fmtReviewKind(int kind)
{
    switch (kind) {
    case 0: return QStringLiteral("学习");
    case 1: return QStringLiteral("复习");
    case 2: return QStringLiteral("重学");
    case 3: return QStringLiteral("筛选");
    case 4: return QStringLiteral("手动");
    case 5: return QStringLiteral("重排");
    default: return QStringLiteral("未知");
    }
}

} // namespace

CardInfoDialog::CardInfoDialog(AnkiBackend *backend, qint64 cardId, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("卡片信息"));
    resize(640, 560);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 14);
    layout->setSpacing(10);

    m_error = new QLabel(this);
    m_error->setStyleSheet(QStringLiteral("color: #c0392b;"));
    m_error->setWordWrap(true);
    m_error->hide();
    layout->addWidget(m_error);

    QString error;
    const CardStatsData stats = backend->cardStats(cardId, &error);
    if (!error.isEmpty()) {
        m_error->setText(QStringLiteral("卡片信息读取失败：%1").arg(error));
    }

    auto *summary = new QFormLayout;
    summary->setContentsMargins(0, 0, 0, 0);
    summary->setSpacing(6);
    const auto addRow = [&summary](const QString &label, const QString &value) {
        auto *valueLabel = new QLabel(value);
        valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        summary->addRow(label, valueLabel);
    };

    addRow(QStringLiteral("牌组"), stats.deck.isEmpty() ? QStringLiteral("—") : stats.deck);
    addRow(QStringLiteral("笔记类型"), stats.notetype.isEmpty() ? QStringLiteral("—") : stats.notetype);
    addRow(QStringLiteral("卡片类型"), stats.cardType.isEmpty() ? QStringLiteral("—") : stats.cardType);
    addRow(QStringLiteral("加入时间"),
           stats.added > 0 ? fmtDateTime(stats.added) : QStringLiteral("—"));
    addRow(QStringLiteral("首次复习"),
           stats.firstReview ? fmtDateTime(*stats.firstReview) : QStringLiteral("尚未复习"));
    if (stats.dueDate) {
        addRow(QStringLiteral("到期"), fmtDateTime(*stats.dueDate));
    } else if (stats.duePosition) {
        addRow(QStringLiteral("到期"), QStringLiteral("新卡 #%1").arg(*stats.duePosition));
    } else {
        addRow(QStringLiteral("到期"), QStringLiteral("—"));
    }
    addRow(QStringLiteral("当前间隔"), ankodec::intervalLabel(stats.intervalDays * 86400));
    addRow(QStringLiteral("难易度"),
           stats.easePermill > 0
               ? QStringLiteral("%1%").arg(QString::number(stats.easePermill / 10.0, 'f', 1))
               : QStringLiteral("—"));
    addRow(QStringLiteral("复习次数"), QString::number(stats.reviews));
    addRow(QStringLiteral("遗忘次数"), QString::number(stats.lapses));
    addRow(QStringLiteral("平均用时"), QStringLiteral("%1 秒").arg(QString::number(stats.averageSecs, 'f', 1)));
    addRow(QStringLiteral("累计用时"), QStringLiteral("%1 秒").arg(QString::number(stats.totalSecs, 'f', 1)));
    if (stats.stability) {
        addRow(QStringLiteral("FSRS 稳定性"), QString::number(*stats.stability, 'f', 2));
    }
    if (stats.difficulty) {
        addRow(QStringLiteral("FSRS 难度"), QString::number(*stats.difficulty, 'f', 2));
    }
    if (stats.retrievability) {
        addRow(QStringLiteral("FSRS 可提取性"),
               QStringLiteral("%1%").arg(QString::number(*stats.retrievability * 100.0, 'f', 1)));
    }

    auto *summaryHost = new QWidget(this);
    summaryHost->setLayout(summary);
    layout->addWidget(summaryHost);

    auto *divider = new QFrame(this);
    divider->setFrameShape(QFrame::HLine);
    divider->setFrameShadow(QFrame::Sunken);
    layout->addWidget(divider);

    auto *historyTitle = new QLabel(QStringLiteral("复习历史（最近在上）"), this);
    layout->addWidget(historyTitle);

    m_history = new QTableWidget(this);
    m_history->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_history->setSelectionMode(QAbstractItemView::NoSelection);
    m_history->verticalHeader()->hide();
    m_history->horizontalHeader()->setStretchLastSection(true);
    m_history->setFrameShape(QFrame::NoFrame);
    m_history->setColumnCount(6);
    m_history->setHorizontalHeaderLabels({QStringLiteral("日期"), QStringLiteral("类型"),
                                          QStringLiteral("评级"), QStringLiteral("间隔"),
                                          QStringLiteral("难易度"), QStringLiteral("用时")});
    // newest first — the backend lists them oldest first
    for (int i = stats.revlog.size() - 1; i >= 0; --i) {
        const CardRevlogEntry &entry = stats.revlog.at(i);
        const int row = stats.revlog.size() - 1 - i;
        m_history->setRowCount(row + 1);
        const auto cell = [this, row](int column, const QString &text) {
            auto *item = new QTableWidgetItem(text);
            item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_history->setItem(row, column, item);
        };
        m_history->setItem(row, 0, new QTableWidgetItem(fmtDateTime(entry.time)));
        m_history->setItem(row, 1, new QTableWidgetItem(fmtReviewKind(entry.reviewKind)));
        m_history->setItem(row, 2, new QTableWidgetItem(fmtButton(entry.buttonChosen)));
        cell(3, ankodec::intervalLabel(entry.intervalSecs));
        cell(4, entry.easePermill > 0
                    ? QStringLiteral("%1%").arg(QString::number(entry.easePermill / 10.0, 'f', 1))
                    : QStringLiteral("—"));
        cell(5, QStringLiteral("%1 秒").arg(QString::number(entry.takenSecs, 'f', 1)));
        m_history->item(row, 0)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_history->item(row, 1)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_history->item(row, 2)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
    m_history->resizeColumnsToContents();
    layout->addWidget(m_history, 1);

    // Backlinks (B16): cards whose fields carry [[thisId]]. A click stacks
    // another card-info dialog, so walking the chain never loses the context.
    QString backlinkError;
    const QVector<CardBacklink> backlinks = cardBacklinks(backend, cardId, &backlinkError);
    if (!backlinkError.isEmpty()) {
        auto *hint = new QLabel(QStringLiteral("回链读取失败：%1").arg(backlinkError), this);
        hint->setStyleSheet(QStringLiteral("color: #c0392b;"));
        layout->addWidget(hint);
    } else if (!backlinks.isEmpty()) {
        layout->addWidget(new QLabel(QStringLiteral("回链（引用本卡的卡片）"), this));
        for (const CardBacklink &entry : backlinks) {
            auto *link = new QPushButton(entry.label, this);
            link->setFlat(true);
            link->setCursor(Qt::PointingHandCursor);
            link->setStyleSheet(QStringLiteral("text-align: left; color: #3978d4; text-decoration: underline;"));
            link->setToolTip(cardLinkText(entry.cardId));
            connect(link, &QPushButton::clicked, this, [backend, entry, this]() {
                CardInfoDialog dialog(backend, entry.cardId, this);
                dialog.exec();
            });
            layout->addWidget(link);
        }
    }

    auto *buttons = new QHBoxLayout;
    auto *copyLink = new QPushButton(QStringLiteral("复制卡片链接"), this);
    copyLink->setCursor(Qt::PointingHandCursor);
    connect(copyLink, &QPushButton::clicked, this, [cardId]() {
        QApplication::clipboard()->setText(cardLinkText(cardId));
    });
    buttons->addWidget(copyLink);
    buttons->addStretch(1);
    auto *close = new QPushButton(QStringLiteral("关闭"), this);
    close->setObjectName(QStringLiteral("secondary"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(close);
    layout->addLayout(buttons);
}
