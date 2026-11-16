#include "stats.h"

#include "anki_backend.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtMath>

#include <algorithm>
#include <functional>

namespace {

constexpr int kCellSize = 12;
constexpr int kCellGap = 3;
constexpr int kPitch = kCellSize + kCellGap;
constexpr int kLabelWidth = 30;
constexpr int kMonthHeight = 16;
constexpr int kMargin = 4;

bool darkUi()
{
    return QApplication::palette().color(QPalette::Window).lightness() < 128;
}

// rslib buckets revlogs into scheduling days that roll over at rollover_hour,
// so "day 0" is today's date only once the current hour has passed the
// rollover; otherwise the scheduling day started yesterday.
QDate schedulingToday(uint32_t rolloverHour)
{
    const QDateTime now = QDateTime::currentDateTime();
    if (rolloverHour > 0 && rolloverHour < 24
        && now.time().hour() < static_cast<int>(rolloverHour)) {
        return now.date().addDays(-1);
    }
    return now.date();
}

QMap<QDate, quint32> heatmapCounts(const GraphsData &data)
{
    const QDate anchor = schedulingToday(data.rolloverHour);
    QMap<QDate, quint32> out;
    for (auto it = data.reviews.cbegin(); it != data.reviews.cend(); ++it) {
        const QDate date = anchor.addDays(it.key());
        if (date.isValid()) {
            out.insert(date, it.value().total());
        }
    }
    return out;
}

QString pctCell(uint32_t passed, uint32_t total)
{
    if (total == 0) {
        return QStringLiteral("—");
    }
    const double pct = 100.0 * double(passed) / double(total);
    return QStringLiteral("%1%（%2/%3）").arg(QString::number(pct, 'f', 1)).arg(passed).arg(total);
}

} // namespace

HeatmapWidget::HeatmapWidget(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAutoFillBackground(false);
}

QRect HeatmapWidget::cellRect(int index) const
{
    const int col = index / 7;
    const int row = index % 7;
    return QRect(kLabelWidth + col * kPitch, kMonthHeight + row * kPitch, kCellSize, kCellSize);
}

int HeatmapWidget::levelFor(quint32 count) const
{
    if (count == 0 || m_max == 0) {
        return 0;
    }
    // sqrt stretch, matching the ramp the Compose heatmap on Android uses.
    const double stretched = qSqrt(double(count) / double(m_max));
    return 1 + int(stretched * 3.999); // 1..4
}

QColor HeatmapWidget::emptyColor() const
{
    return darkUi() ? QColor(0x1b, 0x21, 0x26) : QColor(0xeb, 0xed, 0xf0);
}

QColor HeatmapWidget::colorForLevel(int level) const
{
    static const QColor light[] = {
        QColor(0xeb, 0xed, 0xf0),
        QColor(0xcf, 0xe8, 0xfc),
        QColor(0x8f, 0xc6, 0xee),
        QColor(0x4a, 0x9b, 0xe0),
        QColor(0x16, 0x68, 0xa8),
    };
    static const QColor dark[] = {
        QColor(0x1b, 0x21, 0x26),
        QColor(0x1c, 0x3a, 0x55),
        QColor(0x24, 0x50, 0x7a),
        QColor(0x2f, 0x6d, 0xa3),
        QColor(0x4f, 0x97, 0xcf),
    };
    const auto &ramp = darkUi() ? dark : light;
    return ramp[qBound(0, level, 4)];
}

void HeatmapWidget::setCounts(const QMap<QDate, quint32> &counts)
{
    m_counts = counts;
    m_days.clear();
    m_hover = QDate();
    m_max = 0;
    for (auto it = m_counts.cbegin(); it != m_counts.cend(); ++it) {
        m_max = qMax(m_max, it.value());
    }
    if (!m_counts.isEmpty()) {
        // The caller passes one calendar year; build the Monday-aligned grid
        // from the week of Jan 1 through the week of Dec 31.
        const int year = m_counts.firstKey().year();
        const QDate first(year, 1, 1);
        const QDate last(year, 12, 31);
        for (QDate d = first.addDays(-(first.dayOfWeek() - 1));
             d <= last.addDays(7 - last.dayOfWeek()); d = d.addDays(1)) {
            m_days.append(d);
        }
    }
    update();
}

QSize HeatmapWidget::minimumSizeHint() const
{
    const int cols = (m_days.size() + 6) / 7;
    return QSize(kLabelWidth + qMax(cols, 1) * kPitch + kMargin * 2,
                 kMonthHeight + 7 * kPitch + kMargin * 2);
}

void HeatmapWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);

    QFont small = font();
    small.setPointSizeF(qMax(7.5, font().pointSizeF() - 1.5));
    painter.setFont(small);
    const QColor labelColor = palette().color(QPalette::PlaceholderText);

    // weekday rows, Monday-first
    const QStringList weekdays = {QStringLiteral("一"), QString(), QStringLiteral("三"), QString(),
                                  QStringLiteral("五"), QString(), QStringLiteral("日")};
    for (int row = 0; row < 7; ++row) {
        if (weekdays[row].isEmpty()) {
            continue;
        }
        painter.setPen(labelColor);
        painter.drawText(QRect(0, kMonthHeight + row * kPitch, kLabelWidth - kCellGap, kCellSize),
                         Qt::AlignRight | Qt::AlignVCenter, weekdays[row]);
    }

    const QDate today = QDate::currentDate();
    int labeledMonth = 0;
    for (int idx = 0; idx < m_days.size(); ++idx) {
        const QDate date = m_days[idx];
        if (date > today) {
            continue; // future days of the running year stay blank
        }
        const int row = idx % 7;
        // month caption over the first week column of a new month
        if (row == 0 && date.day() <= 7 && date.month() != labeledMonth) {
            painter.setPen(labelColor);
            painter.drawText(QRect(kLabelWidth + (idx / 7) * kPitch - kCellGap, 0, kPitch * 3,
                                   kMonthHeight),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             QStringLiteral("%1月").arg(date.month()));
            labeledMonth = date.month();
        }
        const QRect rect = cellRect(idx);
        painter.fillRect(rect, colorForLevel(levelFor(m_counts.value(date, 0))));
        if (date == m_hover) {
            QPen pen(palette().color(QPalette::WindowText));
            pen.setWidth(1);
            painter.setPen(pen);
            painter.drawRect(rect.adjusted(-1, -1, 0, 0));
        }
    }
}

void HeatmapWidget::mouseMoveEvent(QMouseEvent *event)
{
    QDate hovered;
    for (int idx = 0; idx < m_days.size(); ++idx) {
        if (cellRect(idx).contains(event->pos())) {
            hovered = m_days[idx];
            break;
        }
    }
    if (hovered == m_hover) {
        return;
    }
    m_hover = hovered;
    update();
    if (hovered.isValid()) {
        const quint32 count = m_counts.value(hovered, 0);
        emit dayHovered(count > 0
                            ? QStringLiteral("%1：%2 次复习")
                                  .arg(hovered.toString(QStringLiteral("yyyy-MM-dd")))
                                  .arg(count)
                            : QStringLiteral("%1：无复习")
                                  .arg(hovered.toString(QStringLiteral("yyyy-MM-dd"))));
    } else {
        emit dayHovered(QString());
    }
}

void HeatmapWidget::leaveEvent(QEvent *)
{
    if (m_hover.isValid()) {
        m_hover = QDate();
        update();
        emit dayHovered(QString());
    }
}

StatsDialog::StatsDialog(AnkiBackend *backend, const QString &search, QWidget *parent)
    : QDialog(parent)
    , m_backend(backend)
    , m_search(search)
{
    setWindowTitle(QStringLiteral("统计"));
    resize(920, 660);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 14);
    layout->setSpacing(10);

    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);

    auto *heatHeader = new QHBoxLayout;
    m_year = new QComboBox(this);
    connect(m_year, &QComboBox::currentIndexChanged, this, &StatsDialog::rebuildHeatmap);
    m_hoverLabel = new QLabel(this);
    m_hoverLabel->setObjectName(QStringLiteral("statsHover"));
    heatHeader->addWidget(m_year);
    heatHeader->addStretch(1);
    heatHeader->addWidget(m_hoverLabel);
    layout->addLayout(heatHeader);

    m_heatmap = new HeatmapWidget(this);
    m_heatScroll = new QScrollArea(this);
    m_heatScroll->setObjectName(QStringLiteral("statsHeatScroll"));
    m_heatScroll->setFrameShape(QFrame::NoFrame);
    m_heatScroll->setWidgetResizable(false);
    m_heatScroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_heatScroll->setWidget(m_heatmap);
    layout->addWidget(m_heatScroll);

    m_retention = new QTableWidget(this);
    m_retention->setObjectName(QStringLiteral("statsRetention"));
    m_retention->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_retention->setSelectionMode(QAbstractItemView::NoSelection);
    m_retention->verticalHeader()->hide();
    m_retention->horizontalHeader()->setStretchLastSection(true);
    m_retention->setFrameShape(QFrame::NoFrame);
    layout->addWidget(m_retention, 1);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *close = new QPushButton(QStringLiteral("关闭"), this);
    close->setObjectName(QStringLiteral("secondary"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    QString error;
    m_data = m_backend->statsGraphs(m_search, 0, &error);
    if (!error.isEmpty()) {
        m_summary->setText(QStringLiteral("统计读取失败：%1").arg(error));
    }

    // summary line: today + lifetime totals
    quint32 totalReviews = 0;
    int activeDays = 0;
    const auto counts = heatmapCounts(m_data);
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        totalReviews += it.value();
        if (it.value() > 0) {
            ++activeDays;
        }
    }
    if (error.isEmpty()) {
        const auto &today = m_data.today;
        QString summary = QStringLiteral("今日答题 %1 次（新学 %2 · 复习 %3 · 重学 %4）")
                              .arg(today.answerCount)
                              .arg(today.learnCount)
                              .arg(today.reviewCount)
                              .arg(today.relearnCount);
        if (today.answerCount > 0) {
            summary += QStringLiteral(" · 答对率 %1%")
                           .arg(QString::number(100.0 * today.correctCount / today.answerCount,
                                                'f', 1));
        }
        summary += QStringLiteral("\n累计复习 %1 次 · 活跃 %2 天").arg(totalReviews).arg(activeDays);
        m_summary->setText(summary);
    }

    // year list: newest first, current year always present
    QList<int> years;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        if (!years.contains(it.key().year())) {
            years.append(it.key().year());
        }
    }
    if (!years.contains(QDate::currentDate().year())) {
        years.append(QDate::currentDate().year());
    }
    std::sort(years.begin(), years.end(), std::greater<int>());
    for (const int year : years) {
        m_year->addItem(QStringLiteral("%1 年").arg(year), year);
    }

    buildRetentionTable(m_data.trueRetention);
    rebuildHeatmap();
}

void StatsDialog::rebuildHeatmap()
{
    const QVariant data = m_year->currentData();
    if (!data.isValid()) {
        return;
    }
    const int year = data.toInt();
    const auto counts = heatmapCounts(m_data);
    QMap<QDate, quint32> filtered;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        if (it.key().year() == year) {
            filtered.insert(it.key(), it.value());
        }
    }
    m_heatmap->setCounts(filtered);
    // room for the grid plus a possible horizontal scrollbar
    m_heatScroll->setFixedHeight(m_heatmap->minimumSizeHint().height() + 24);
}

void StatsDialog::buildRetentionTable(const TrueRetentionTable &table)
{
    struct Row
    {
        const char *label;
        TrueRetentionCell value;
    };
    const QVector<Row> rows = {
        {"今天", table.today}, {"昨天", table.yesterday}, {"本周", table.week},
        {"本月", table.month}, {"今年", table.year},     {"全部", table.allTime},
    };

    m_retention->setColumnCount(4);
    m_retention->setRowCount(rows.size());
    m_retention->setHorizontalHeaderLabels({QStringLiteral("时段"),
                                            QStringLiteral("年轻（间隔<21天）"),
                                            QStringLiteral("成熟（间隔≥21天）"),
                                            QStringLiteral("合计")});
    for (int r = 0; r < rows.size(); ++r) {
        const auto &row = rows[r];
        m_retention->setItem(r, 0, new QTableWidgetItem(QString::fromUtf8(row.label)));
        m_retention->setItem(r, 1,
                             new QTableWidgetItem(pctCell(row.value.youngPassed, row.value.youngTotal())));
        m_retention->setItem(
            r, 2, new QTableWidgetItem(pctCell(row.value.maturePassed, row.value.matureTotal())));
        m_retention->setItem(
            r, 3,
            new QTableWidgetItem(
                pctCell(row.value.youngPassed + row.value.maturePassed, row.value.total())));
        m_retention->item(r, 0)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        for (int c = 1; c < 4; ++c) {
            m_retention->item(r, c)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        }
    }
    m_retention->resizeColumnsToContents();
}
