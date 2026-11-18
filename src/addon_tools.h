#pragma once

#include <QDialog>

class AnkiBackend;
class QComboBox;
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
    void runTtsBatch();
    void runExamPlan();
    void refreshVoices();

    AnkiBackend *m_backend;
    QComboBox *m_voice = nullptr;
    QLineEdit *m_search = nullptr;
    QSpinBox *m_fieldIndex = nullptr;
    QSpinBox *m_days = nullptr;
    QSpinBox *m_weeklyDays = nullptr;
    QSpinBox *m_pending = nullptr;
    QLabel *m_plan = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_ttsButton = nullptr;
    QPushButton *m_planButton = nullptr;
};
