#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

#include "deckoptions.h"
#include "sched_codec.h"

class AnkiBackend;
class QButtonGroup;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class QWidget;

/// B57 · FSRS 学习量模拟器（scheduler 13/33 与 13/34）。两页：
/// 「每日复习模拟」逐日给出复习量/新卡/耗时并按 12 段聚合；
/// 「目标保留率工作量」比较 70–97% 各档的总复习量、耗时与期末记忆量。
/// 参数、每日上限、简单日与复习排序都取自当前预设，模拟本身不写回集合。
class FsrsSimulatorDialog : public QDialog
{
    Q_OBJECT
public:
    FsrsSimulatorDialog(AnkiBackend *backend, qint64 deckId, const QString &deckName,
                        QWidget *parent = nullptr);

private:
    void buildUi();
    void updateModeUi();
    void updateEasyDayChip(int index);
    void cycleEasyDay(int index);
    void runSimulation();
    void rebuildResults();
    void clearResults();
    void setError(const QString &message);

    FsrsSimulationRequest requestFromUi() const;
    QVector<float> selectedParams() const;

    AnkiBackend *m_backend = nullptr;
    qint64 m_deckId = 0;
    QString m_deckName;
    DeckConfigsForUpdateData m_configs;
    DeckConfigEntry m_config;
    bool m_haveConfig = false;
    bool m_paramsReady = false;
    bool m_usingDefaultParams = false;

    QPushButton *m_modeReview = nullptr;
    QPushButton *m_modeWorkload = nullptr;
    bool m_workloadMode = false;

    QVector<QPushButton *> m_easyDayChips;
    QVector<float> m_easyDays;

    QLineEdit *m_daysInput = nullptr;
    QLineEdit *m_deckSizeInput = nullptr;
    QPushButton *m_runButton = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_errorLabel = nullptr;

    QWidget *m_resultsHost = nullptr;
    QVBoxLayout *m_resultsLayout = nullptr;
    QScrollArea *m_scroll = nullptr;

    int m_metric = 0; // 0 记忆量 / 1 每日用时 / 2 每日复习数 / 3 每小时新增记忆
    FsrsReviewSimulation m_review;
    FsrsWorkloadSimulation m_workload;
    bool m_haveReview = false;
    bool m_haveWorkload = false;
};
