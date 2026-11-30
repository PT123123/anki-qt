#include "lansync_ui.h"

#include "lansync_node.h"

#include <QCheckBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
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

    m_direct = new QCheckBox(QStringLiteral("免配对直连（信任同网段，无需配对码）"), this);
    m_direct->setCursor(Qt::PointingHandCursor);
    m_direct->setToolTip(QStringLiteral("开启后局域网内设备发现即可自动同步进度与卡包。"
                                       "同一网段任何设备都能读写，请勿在不可信网络使用。"));
    connect(m_direct, &QCheckBox::toggled, this, &LanSyncDialog::onDirectToggled);
    layout->addWidget(m_direct);
    auto *warning = new QLabel(QStringLiteral("免配对直连只提供格式兼容与误触防护，不提供机密性；"
                                             "不可信网络请关闭并改用配对模式。"),
                               this);
    warning->setWordWrap(true);
    layout->addWidget(warning);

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
    if (!m_node) {
        // 启动时 LAN sync 可能被端口/权限挡掉；面板仍要能改设置，而不是空指针崩掉。
        QSettings preferences(QStringLiteral("PT123123"), QStringLiteral("Anki Qt"));
        m_direct->setChecked(preferences.value(QStringLiteral("lansync/direct"), true).toBool());
        m_status->setText(QStringLiteral("未运行（启动时未能开启局域网同步）。"));
        m_peers->clear();
        m_unpair->setEnabled(false);
        return;
    }
    const bool running = m_node->running();
    const bool direct = m_node->directMode();
    m_direct->setChecked(direct);
    m_status->setText(running
        ? QStringLiteral("已开启：自动发现、%1、每 60 秒自动同步（含写入后即同步）。"
                         "apkg 模式下删除不传播，两端各自删除即可。")
              .arg(direct ? QStringLiteral("免配对直连（同网段信任）")
                          : QStringLiteral("自动配对"))
        : QStringLiteral("未运行。"));
    if (running && m_node->listenPort() != 46000) { // LanDiscovery fallback, broadcast target is still 46000
        m_status->setText(m_status->text() + QStringLiteral(" UDP 监听回退到 %1，广播仍发 46000。")
                                                 .arg(m_node->listenPort()));
    }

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

void LanSyncDialog::onDirectToggled(bool checked)
{
    QSettings preferences(QStringLiteral("PT123123"), QStringLiteral("Anki Qt"));
    preferences.setValue(QStringLiteral("lansync/direct"), checked);
    // 节点在运行时就能生效（下一次信封用新的 kid/secret），不必重启。
    if (m_node) {
        m_node->setDirectMode(checked);
    }
    refreshUi();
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
