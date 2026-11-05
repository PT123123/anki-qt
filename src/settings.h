#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;

/// Persistent application preferences (stored in the platform user config).
class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    static void applyTheme();
    static bool confirmDeckDeletion();

private:
    QComboBox *m_theme = nullptr;
    QCheckBox *m_confirmDelete = nullptr;
};
