#pragma once

#include <QDialog>

#include "addons.h"

class QCheckBox;
class QComboBox;
class QSpinBox;

/// Persistent application preferences (stored in the platform user config).
class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    static void applyTheme();
    static bool confirmDeckDeletion();
    /// AnkiConnect local API (B15). Default: on, port 8765, 127.0.0.1 only.
    static bool ankiConnectEnabled();
    static int ankiConnectPort();
    /// Speed Focus Mode (B17). Default: off, 30s per face, no auto-answer.
    static addons::SpeedFocusPolicy speedFocusPolicy();

private:
    QComboBox *m_theme = nullptr;
    QCheckBox *m_confirmDelete = nullptr;
    QCheckBox *m_ankiConnect = nullptr;
    QSpinBox *m_ankiConnectPort = nullptr;
    QCheckBox *m_speedFocus = nullptr;
    QSpinBox *m_speedFocusQuestion = nullptr;
    QSpinBox *m_speedFocusAnswer = nullptr;
    QCheckBox *m_speedFocusAutoAnswer = nullptr;
    QComboBox *m_speedFocusRating = nullptr;
};
