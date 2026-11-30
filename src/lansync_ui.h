#pragma once

#include <QDialog>

class AnkiBackend;

namespace lansync {
class LanSyncNode;
}
class QCheckBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

/// Lightweight status window for the zero-config LAN sync (B21): peers with
/// online/paired state, the recent log tail, and 解除配对. There are no
/// pairing codes and no interval tiers by design — the node auto-pairs and
/// syncs on a fixed cadence the moment the app runs.
class LanSyncDialog : public QDialog
{
    Q_OBJECT

public:
    LanSyncDialog(AnkiBackend *backend, lansync::LanSyncNode *node, QWidget *parent = nullptr);

private slots:
    void refreshUi();
    void unpairSelected();
    void onDirectToggled(bool checked);

private:
    lansync::LanSyncNode *m_node = nullptr;
    QCheckBox *m_direct = nullptr;
    QLabel *m_status = nullptr;
    QListWidget *m_peers = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QPushButton *m_unpair = nullptr;
};
