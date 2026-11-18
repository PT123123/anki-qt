#pragma once

#include <QDialog>

class AnkiBackend;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;

/// B23-B28 · a single toolbox dialog for the second add-on wave. Kept out of
/// the reviewer/browser hot paths: it is opened explicitly from the top bar
/// and never touches the collection unless the user presses an action button.
class AddonToolsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit AddonToolsDialog(AnkiBackend *backend, QWidget *parent = nullptr);

signals:
    /// A tool mutated the collection; the shell should refresh its views.
    void changed();

private:
    // B23 · TTS batch
    void runTtsBatch();
    void refreshVoices();
    // B24 · FSRS Helper (all mutations are undoable as one batch)
    void runFsrsShift(bool postpone);
    void runLoadBalance();
    void runEasyDays();
    // B26 · Exam Planner: compute and really write the deck's daily limit
    void runExamPlan();
    void applyExamPlan();
    void refreshDecks();

    AnkiBackend *m_backend;

    // TTS batch
    QComboBox *m_voice = nullptr;
    QLineEdit *m_search = nullptr;
    QSpinBox *m_fieldIndex = nullptr;
    QPushButton *m_ttsButton = nullptr;

    // FSRS Helper
    QLineEdit *m_fsrsSearch = nullptr;
    QSpinBox *m_offsetDays = nullptr;
    QSpinBox *m_balanceDays = nullptr;
    QSpinBox *m_easyWeekdaysOff = nullptr;
    QDoubleSpinBox *m_easyReduction = nullptr;
    QPushButton *m_balanceButton = nullptr;
    QPushButton *m_easyApply = nullptr;

    // Exam Planner
    QComboBox *m_examDeck = nullptr;
    QSpinBox *m_pending = nullptr;
    QSpinBox *m_days = nullptr;
    QSpinBox *m_weeklyDays = nullptr;
    QPushButton *m_planButton = nullptr;
    QPushButton *m_applyPlanButton = nullptr;
    QLabel *m_plan = nullptr;

    // shared
    QPlainTextEdit *m_log = nullptr;
    QProgressBar *m_progress = nullptr;
};
