#include "lansync_ui.h"

#include "lansync_node.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

LanSyncDialog::LanSyncDialog(AnkiBackend *backend, lansync::LanSyncNode *node, QWidget *parent)
    : QDialog(parent)
    , m_node(node)
{
    Q_UNUSED(backend);
    setWindowTitle(QStringLiteral("局域网同步"));
    resize(560, 520);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 14);
    layout->setSpacing(10);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);

    layout->addWidget(new QLabel(QStringLiteral("设备"), this));
    m_peers = new QListWidget(this);
    m_peers->setFrameShape(QFrame::NoFrame);
    m_peers->setUniformItemSizes(true);
    layout->addWidget(m_peers, 1);

    layout->addWidget(new QLabel(QStringLiteral("最近日志"), this));
    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(200);
    m_log->setFrameShape(QFrame::NoFrame);
    layout->addWidget(m_log, 1);

    auto *buttons = new QHBoxLayout;
    m_unpair = new QPushButton(QStringLiteral("解除配对"), this);
    m_unpair->setObjectName(QStringLiteral("secondary"));
    m_unpair->setCursor(Qt::PointingHandCursor);
    m_unpair->setEnabled(false);
    connect(m_unpair, &QPushButton::clicked, this, &LanSyncDialog::unpairSelected);
    buttons->addWidget(m_unpair);
    buttons->addStretch(1);
    auto *close = new QPushButton(QStringLiteral("关闭"), this);
    close->setObjectName(QStringLiteral("secondary"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(m_node, &lansync::LanSyncNode::changed, this, &LanSyncDialog::refreshUi);
    refreshUi();
}

void LanSyncDialog::refreshUi()
{
    const bool running = m_node->running();
    m_status->setText(running
        ? QStringLiteral("已开启：自动发现、自动配对、每 60 秒自动同步（含写入后即同步）。"
                         "apkg 模式下删除不传播，两端各自删除即可。")
        : QStringLiteral("未运行。"));

    m_peers->clear();
    for (const auto &view : m_node->peerViews()) {
        const QString state = view.paired
            ? (view.online ? QStringLiteral("已配对 · 在线") : QStringLiteral("已配对 · 离线"))
            : QStringLiteral("未配对");
        QString line = QStringLiteral("%1 — %2").arg(view.name.isEmpty() ? view.id : view.name, state);
        if (view.lastSync > 0) {
            line += QStringLiteral(" · 最近同步 %1")
                        .arg(QDateTime::fromSecsSinceEpoch(view.lastSync)
                                 .toString(QStringLiteral("HH:mm:ss")));
        }
        if (!view.securityCode.isEmpty()) {
            line += QStringLiteral(" · 安全码 %1").arg(view.securityCode);
        }
        auto *item = new QListWidgetItem(line, m_peers);
        item->setData(Qt::UserRole, view.id);
        item->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
    m_unpair->setEnabled(m_peers->currentRow() >= 0);

    QString log;
    for (const auto &line : m_node->logLines()) {
        log += QStringLiteral("%1  %2\n")
                   .arg(QDateTime::fromSecsSinceEpoch(line.at).toString(QStringLiteral("HH:mm:ss")),
                        line.text);
    }
    m_log->setPlainText(log);
}

void LanSyncDialog::unpairSelected()
{
    auto *item = m_peers->currentItem();
    if (!item) {
        return;
    }
    m_node->unpair(item->data(Qt::UserRole).toString());
    refreshUi();
}
