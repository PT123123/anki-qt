#include "settings.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPalette>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {
QSettings preferences()
{
    return QSettings(QStringLiteral("PT123123"), QStringLiteral("Anki Qt"));
}
}

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("设置"));
    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    m_theme = new QComboBox(this);
    m_theme->addItem(QStringLiteral("跟随系统"), QStringLiteral("system"));
    m_theme->addItem(QStringLiteral("浅色"), QStringLiteral("light"));
    m_theme->addItem(QStringLiteral("深色"), QStringLiteral("dark"));
    const QString savedTheme = preferences().value(QStringLiteral("appearance/theme"),
                                                     QStringLiteral("system")).toString();
    m_theme->setCurrentIndex(qMax(0, m_theme->findData(savedTheme)));
    form->addRow(QStringLiteral("外观"), m_theme);

    m_confirmDelete = new QCheckBox(QStringLiteral("删除牌组前显示确认"), this);
    m_confirmDelete->setChecked(preferences().value(QStringLiteral("general/confirmDeckDeletion"), true).toBool());
    form->addRow(QString(), m_confirmDelete);

    m_ankiConnect = new QCheckBox(QStringLiteral("开启 AnkiConnect 本地 API"), this);
    m_ankiConnect->setChecked(ankiConnectEnabled());
    m_ankiConnect->setToolTip(QStringLiteral(
        "本机 127.0.0.1 上的 AnkiConnect 兼容 HTTP 接口（默认 8765），"
        "供 Yomichan 等第三方工具连接；不会暴露到局域网。"));
    form->addRow(QString(), m_ankiConnect);

    m_ankiConnectPort = new QSpinBox(this);
    m_ankiConnectPort->setRange(1024, 65535);
    m_ankiConnectPort->setValue(ankiConnectPort());
    form->addRow(QStringLiteral("AnkiConnect 端口"), m_ankiConnectPort);

    // B17 · Speed Focus Mode: per-face countdown, auto-reveal, optional
    // auto-answer. Off by default so existing review flow is unchanged.
    const addons::SpeedFocusPolicy focus = speedFocusPolicy();
    m_speedFocus = new QCheckBox(QStringLiteral("专注模式（到时自动翻面）"), this);
    m_speedFocus->setChecked(focus.enabled);
    m_speedFocus->setToolTip(QStringLiteral(
        "问题面倒计时结束自动显示答案；答案面倒计时结束按下面的设置自动评分或仅提示超时。"));
    form->addRow(QString(), m_speedFocus);

    m_speedFocusQuestion = new QSpinBox(this);
    m_speedFocusQuestion->setRange(3, 600);
    m_speedFocusQuestion->setSuffix(QStringLiteral(" 秒"));
    m_speedFocusQuestion->setValue(focus.questionSecs);
    form->addRow(QStringLiteral("问题面限时"), m_speedFocusQuestion);

    m_speedFocusAnswer = new QSpinBox(this);
    m_speedFocusAnswer->setRange(3, 600);
    m_speedFocusAnswer->setSuffix(QStringLiteral(" 秒"));
    m_speedFocusAnswer->setValue(focus.answerSecs);
    form->addRow(QStringLiteral("答案面限时"), m_speedFocusAnswer);

    m_speedFocusAutoAnswer = new QCheckBox(QStringLiteral("答案面超时后自动评分"), this);
    m_speedFocusAutoAnswer->setChecked(focus.autoAnswer);
    form->addRow(QString(), m_speedFocusAutoAnswer);

    m_speedFocusRating = new QComboBox(this);
    m_speedFocusRating->addItem(QStringLiteral("忘记 (1)"), 1);
    m_speedFocusRating->addItem(QStringLiteral("困难 (2)"), 2);
    m_speedFocusRating->addItem(QStringLiteral("良好 (3)"), 3);
    m_speedFocusRating->addItem(QStringLiteral("简单 (4)"), 4);
    m_speedFocusRating->setCurrentIndex(qMax(0, m_speedFocusRating->findData(focus.autoRating)));
    form->addRow(QStringLiteral("自动评分档位"), m_speedFocusRating);

    // B23-B28 · second add-on wave. All opt-in / defaults preserve the
    // existing review flow unless the user turns them on.
    const addons::CornerPolicy corner = cornerPolicy();
    m_ttsBatch = new QCheckBox(QStringLiteral("允许批量生成语音（TTS 写入媒体）"), this);
    m_ttsBatch->setChecked(ttsBatchEnabled());
    m_ttsBatch->setToolTip(QStringLiteral("在浏览器里对选中卡批量合成字段文本并写入 [sound:] 标签。"));
    form->addRow(QString(), m_ttsBatch);

    m_advancedColumns = new QCheckBox(QStringLiteral("浏览器显示复习统计列"), this);
    m_advancedColumns->setChecked(advancedBrowserColumns());
    form->addRow(QString(), m_advancedColumns);

    m_clickableTags = new QCheckBox(QStringLiteral("复习页显示可点标签"), this);
    m_clickableTags->setChecked(clickableTags());
    form->addRow(QString(), m_clickableTags);

    m_corner = new QCheckBox(QStringLiteral("角落复习（定时弹出单卡）"), this);
    m_corner->setChecked(corner.enabled);
    m_corner->setToolTip(QStringLiteral("在屏幕角落定时弹出一张卡，答完即回到工作；正常复习时自动暂停。"));
    form->addRow(QString(), m_corner);

    m_cornerInterval = new QSpinBox(this);
    m_cornerInterval->setRange(2, 120);
    m_cornerInterval->setSuffix(QStringLiteral(" 分钟"));
    m_cornerInterval->setValue(corner.intervalMin);
    form->addRow(QStringLiteral("弹出间隔"), m_cornerInterval);

    m_cornerFrom = new QSpinBox(this);
    m_cornerFrom->setRange(0, 23);
    m_cornerFrom->setValue(corner.activeFromHour);
    form->addRow(QStringLiteral("起始小时"), m_cornerFrom);

    m_cornerTo = new QSpinBox(this);
    m_cornerTo->setRange(1, 24);
    m_cornerTo->setValue(corner.activeToHour);
    form->addRow(QStringLiteral("结束小时"), m_cornerTo);

    m_cornerMax = new QSpinBox(this);
    m_cornerMax->setRange(1, 200);
    m_cornerMax->setValue(corner.maxPerDay);
    form->addRow(QStringLiteral("每日最多弹出"), m_cornerMax);
    layout->addLayout(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_theme, &QComboBox::currentIndexChanged, this, [this]() {
        preferences().setValue(QStringLiteral("appearance/theme"), m_theme->currentData());
        applyTheme();
    });
    connect(this, &QDialog::accepted, this, [this]() {
        preferences().setValue(QStringLiteral("appearance/theme"), m_theme->currentData());
        preferences().setValue(QStringLiteral("general/confirmDeckDeletion"), m_confirmDelete->isChecked());
        preferences().setValue(QStringLiteral("api/ankiConnectEnabled"), m_ankiConnect->isChecked());
        preferences().setValue(QStringLiteral("api/ankiConnectPort"), m_ankiConnectPort->value());
        preferences().setValue(QStringLiteral("review/speedFocusEnabled"), m_speedFocus->isChecked());
        preferences().setValue(QStringLiteral("review/speedFocusQuestionSecs"), m_speedFocusQuestion->value());
        preferences().setValue(QStringLiteral("review/speedFocusAnswerSecs"), m_speedFocusAnswer->value());
        preferences().setValue(QStringLiteral("review/speedFocusAutoAnswer"), m_speedFocusAutoAnswer->isChecked());
        preferences().setValue(QStringLiteral("review/speedFocusAutoRating"), m_speedFocusRating->currentData());
        preferences().setValue(QStringLiteral("addons/ttsBatchEnabled"), m_ttsBatch->isChecked());
        preferences().setValue(QStringLiteral("addons/advancedBrowserColumns"), m_advancedColumns->isChecked());
        preferences().setValue(QStringLiteral("addons/clickableTags"), m_clickableTags->isChecked());
        preferences().setValue(QStringLiteral("addons/cornerEnabled"), m_corner->isChecked());
        preferences().setValue(QStringLiteral("addons/cornerIntervalMin"), m_cornerInterval->value());
        preferences().setValue(QStringLiteral("addons/cornerFromHour"), m_cornerFrom->value());
        preferences().setValue(QStringLiteral("addons/cornerToHour"), m_cornerTo->value());
        preferences().setValue(QStringLiteral("addons/cornerMaxPerDay"), m_cornerMax->value());
    });
}

void SettingsDialog::applyTheme()
{
    const QString theme = preferences().value(QStringLiteral("appearance/theme"),
                                                QStringLiteral("system")).toString();
    if (theme == QLatin1String("system")) {
        QApplication::setPalette(QApplication::style()->standardPalette());
        return;
    }
    QPalette palette;
    if (theme == QLatin1String("dark")) {
        palette.setColor(QPalette::Window, QColor(40, 40, 40));
        palette.setColor(QPalette::WindowText, Qt::white);
        palette.setColor(QPalette::Base, QColor(30, 30, 30));
        palette.setColor(QPalette::AlternateBase, QColor(50, 50, 50));
        palette.setColor(QPalette::Text, Qt::white);
        palette.setColor(QPalette::Button, QColor(50, 50, 50));
        palette.setColor(QPalette::ButtonText, Qt::white);
        palette.setColor(QPalette::Highlight, QColor(42, 130, 218));
        palette.setColor(QPalette::HighlightedText, Qt::white);
    } else {
        palette = QApplication::style()->standardPalette();
    }
    QApplication::setPalette(palette);
}

bool SettingsDialog::confirmDeckDeletion()
{
    return preferences().value(QStringLiteral("general/confirmDeckDeletion"), true).toBool();
}

bool SettingsDialog::ankiConnectEnabled()
{
    return preferences().value(QStringLiteral("api/ankiConnectEnabled"), true).toBool();
}

int SettingsDialog::ankiConnectPort()
{
    return preferences().value(QStringLiteral("api/ankiConnectPort"), 8765).toInt();
}

addons::SpeedFocusPolicy SettingsDialog::speedFocusPolicy()
{
    addons::SpeedFocusPolicy policy;
    policy.enabled = preferences().value(QStringLiteral("review/speedFocusEnabled"), false).toBool();
    policy.questionSecs = preferences().value(QStringLiteral("review/speedFocusQuestionSecs"), 30).toInt();
    policy.answerSecs = preferences().value(QStringLiteral("review/speedFocusAnswerSecs"), 30).toInt();
    policy.autoAnswer = preferences().value(QStringLiteral("review/speedFocusAutoAnswer"), false).toBool();
    policy.autoRating = qBound(1, preferences().value(QStringLiteral("review/speedFocusAutoRating"), 1).toInt(), 4);
    return policy;
}

bool SettingsDialog::ttsBatchEnabled()
{
    return preferences().value(QStringLiteral("addons/ttsBatchEnabled"), true).toBool();
}

bool SettingsDialog::advancedBrowserColumns()
{
    // Opt-in: existing browser e2e gates assume the canonical 4 columns.
    return preferences().value(QStringLiteral("addons/advancedBrowserColumns"), false).toBool();
}

bool SettingsDialog::clickableTags()
{
    return preferences().value(QStringLiteral("addons/clickableTags"), true).toBool();
}

addons::CornerPolicy SettingsDialog::cornerPolicy()
{
    addons::CornerPolicy policy;
    policy.enabled = preferences().value(QStringLiteral("addons/cornerEnabled"), false).toBool();
    policy.intervalMin = qBound(2, preferences().value(QStringLiteral("addons/cornerIntervalMin"), 10).toInt(), 120);
    policy.activeFromHour = qBound(0, preferences().value(QStringLiteral("addons/cornerFromHour"), 8).toInt(), 23);
    policy.activeToHour = qBound(1, preferences().value(QStringLiteral("addons/cornerToHour"), 22).toInt(), 24);
    policy.maxPerDay = qBound(1, preferences().value(QStringLiteral("addons/cornerMaxPerDay"), 20).toInt(), 200);
    return policy;
}
