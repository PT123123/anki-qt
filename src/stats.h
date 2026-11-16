#pragma once

#include <QDate>
#include <QDialog>
#include <QMap>
#include <QVector>
#include <QWidget>

#include "stats_codec.h"

class AnkiBackend;
class QComboBox;
class QLabel;
class QScrollArea;
class QTableWidget;

/// GitHub-style review calendar (Review Heatmap add-on port): one column per
/// week, seven rows Monday-first; the day's review count drives a sqrt blue
/// ramp, and hovering a cell prints the exact date beneath the grid.
class HeatmapWidget : public QWidget
{
    Q_OBJECT

public:
    explicit HeatmapWidget(QWidget *parent = nullptr);

    /// Counts for one calendar year; keys outside the year are ignored.
    void setCounts(const QMap<QDate, quint32> &counts);

    QSize minimumSizeHint() const override;

signals:
    void dayHovered(const QString &text);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    int year() const;
    QRect cellRect(int index) const;
    int levelFor(quint32 count) const;
    QColor colorForLevel(int level) const;
    QColor emptyColor() const;

    QMap<QDate, quint32> m_counts;
    QVector<QDate> m_days; // grid days, Monday-aligned Jan 1 … Dec 31
    QDate m_hover;
    quint32 m_max = 0;
};

/// Stats window (B12): review heatmap + true-retention table + today summary,
/// fed by the backend stats service (graphs 43/2).
class StatsDialog : public QDialog
{
    Q_OBJECT

public:
    /// search restricts the collection (empty = everything), matching the
    /// GraphsRequest semantics of the upstream graphs page.
    StatsDialog(AnkiBackend *backend, const QString &search, QWidget *parent = nullptr);

private slots:
    void rebuildHeatmap();

private:
    void buildRetentionTable(const TrueRetentionTable &table);

    AnkiBackend *m_backend = nullptr;
    QString m_search;
    GraphsData m_data;
    HeatmapWidget *m_heatmap = nullptr;
    QScrollArea *m_heatScroll = nullptr;
    QComboBox *m_year = nullptr;
    QLabel *m_hoverLabel = nullptr;
    QLabel *m_summary = nullptr;
    QTableWidget *m_retention = nullptr;
};
