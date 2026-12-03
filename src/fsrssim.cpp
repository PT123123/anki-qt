#include "fsrssim.h"

#include <QApplication>
#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "anki_backend.h"

namespace {

struct UiColors
{
    QString bg;
    QString surface;
    QString border;
    QString text;
    QString muted;
    QString accent;
    QString accentHover;
    QString tile;
    QString danger;
    QString warn;
};

UiColors uiColors()
{
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    UiColors c;
    c.bg = dark ? QStringLiteral("#1b1e23") : QStringLiteral("#f4f5f7");
    c.surface = dark ? QStringLiteral("#24282f") : QStringLiteral("#ffffff");
    c.border = dark ? QStringLiteral("#333941") : QStringLiteral("#e3e6ea");
    c.text = dark ? QStringLiteral("#e7eaef") : QStringLiteral("#1f2933");
    c.muted = dark ? QStringLiteral("#98a1ad") : QStringLiteral("#7b8794");
    c.accent = dark ? QStringLiteral("#6c97ff") : QStringLiteral("#2f6fed");
    c.accentHover = dark ? QStringLiteral("#82a5ff") : QStringLiteral("#2560d8");
    c.tile = dark ? QStringLiteral("#2a2f37") : QStringLiteral("#f8f9fb");
    c.danger = dark ? QStringLiteral("#ff8080") : QStringLiteral("#c0392b");
    c.warn = dark ? QStringLiteral("#c9973f") : QStringLiteral("#e0a030");
    return c;
}

/// Member styleSheet() would shadow the QWidget accessor; keep this a free
/// function with an unambiguous name.
QString fsrsDialogStyleSheet()
{
    const UiColors c = uiColors();
    return QStringLiteral(R"(
QDialog#fsrsDialog { background: %1; }
QLabel#fsrsTitle { color: %4; font-size: 21px; font-weight: 600; }
QLabel#fsrsSubtitle { color: %5; font-size: 12px; }
QFrame#fsrsCard { background: %2; border: 1px solid %3; border-radius: 12px; }
QLabel#fieldLabel { color: %5; font-size: 12px; }
QPushButton#mode { color: %4; background: %2; border: 1px solid %3; border-radius: 8px;
                   padding: 8px 18px; font-size: 13px; }
QPushButton#mode:hover { border-color: %6; }
QPushButton#mode:checked { color: #ffffff; background: %6; border-color: %6; }
QPushButton#easyDay { color: %4; background: %2; border: 1px solid %3; border-radius: 8px;
                      padding: 6px 9px; font-size: 12px; }
QPushButton#easyDay[level="half"] { color: #ffffff; background: %10; border-color: %10; }
QPushButton#easyDay[level="off"] { color: %5; background: transparent; border: 1px dashed %3; }
QLineEdit { color: %4; background: %2; border: 1px solid %3; border-radius: 8px;
            padding: 7px 10px; selection-background-color: %6; }
QLineEdit:focus { border-color: %6; }
QPushButton#run { color: #ffffff; background: %6; border: none; border-radius: 8px;
                  padding: 9px 22px; font-weight: 600; }
QPushButton#run:hover { background: %7; }
QPushButton#run:disabled { background: %3; color: %5; }
QPushButton#metric { color: %4; background: %2; border: 1px solid %3; border-radius: 7px;
                     padding: 5px 12px; font-size: 12px; }
QPushButton#metric:checked { color: #ffffff; background: %6; border-color: %6; }
QPushButton#close { color: %4; background: %2; border: 1px solid %3; border-radius: 8px;
                    padding: 8px 20px; }
QPushButton#close:hover { border-color: %6; }
QLabel#fsrsHint { color: %5; font-size: 12px; }
QLabel#fsrsError { color: %9; font-size: 12px; }
QLabel#fsrsSummary { color: %4; background: %8; border: 1px solid %3; border-radius: 10px;
                     padding: 11px 14px; font-size: 12px; }
QLabel#rowText { color: %4; font-size: 12px; }
QLabel#rowMuted { color: %5; font-size: 12px; }
)")
        .arg(c.bg, c.surface, c.border, c.text, c.muted)
        .arg(c.accent, c.accentHover, c.tile, c.danger, c.warn);
}

QString easyDayLabel(float value)
{
    if (value >= 0.999f) {
        return QStringLiteral("100%");
    }
    if (value >= 0.499f) {
        return QStringLiteral("50%");
    }
    return QStringLiteral("0%");
}

class SimulationBar : public QWidget
{
public:
    explicit SimulationBar(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(220, 8);
    }

    void setValue(float fraction, const QColor &color)
    {
        m_fraction = std::clamp(fraction, 0.0f, 1.0f);
        m_color = color;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QColor track = palette().color(QPalette::Mid);
        track.setAlpha(70);
        painter.setPen(Qt::NoPen);
        painter.setBrush(track);
        painter.drawRoundedRect(rect(), 4, 4);
        if (m_fraction <= 0.001f) {
            return;
        }
        const QRectF fill(0, 0, width() * m_fraction, height());
        QLinearGradient gradient(fill.topLeft(), fill.topRight());
        gradient.setColorAt(0, m_color);
        QColor tail = m_color;
        tail.setAlpha(170);
        gradient.setColorAt(1, tail);
        painter.setBrush(gradient);
        painter.drawRoundedRect(fill, 4, 4);
    }

private:
    float m_fraction = 0;
    QColor m_color;
};

QLabel *makeCell(QWidget *parent, const QString &text, const QString &objectName, int width = 0)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(objectName);
    if (width > 0) {
        label->setFixedWidth(width);
    }
    return label;
}

QWidget *makeRow(QWidget *parent)
{
    auto *row = new QWidget(parent);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(2, 1, 2, 1);
    layout->setSpacing(10);
    return row;
}

} // namespace

FsrsSimulatorDialog::FsrsSimulatorDialog(AnkiBackend *backend, qint64 deckId,
                                         const QString &deckName, QWidget *parent)
    : QDialog(parent)
    , m_backend(backend)
    , m_deckId(deckId)
    , m_deckName(deckName)
{
    setObjectName(QStringLiteral("fsrsDialog"));
    setWindowTitle(QStringLiteral("FSRS 学习量模拟器"));
    resize(820, 700);
    setMinimumSize(660, 560);

    QString error;
    m_configs = m_backend->getDeckConfigsForUpdate(m_deckId, &error);
    if (const DeckConfigEntry *current = m_configs.current()) {
        m_config = *current;
        m_haveConfig = true;
    }
    m_easyDays = m_config.easyDaysPercentages.size() == 7
        ? m_config.easyDaysPercentages
        : QVector<float>(7, 1.0f);
    m_paramsReady = !selectedParams().isEmpty();
    m_usingDefaultParams = m_config.fsrsParams6.isEmpty() && m_config.fsrsParams5.isEmpty()
        && m_config.fsrsParams4.isEmpty() && m_paramsReady;

    buildUi();
    setStyleSheet(fsrsDialogStyleSheet());
    for (int i = 0; i < m_easyDayChips.size(); ++i) {
        updateEasyDayChip(i);
    }

    if (!error.isEmpty()) {
        setError(error);
    } else if (!m_haveConfig) {
        setError(QStringLiteral("读取当前预设失败，无法运行模拟。"));
    } else if (!m_paramsReady) {
        setError(QStringLiteral("该预设没有保存 FSRS 参数；请先在「牌组选项」中启用或优化 FSRS。"));
        m_runButton->setEnabled(false);
    } else if (!m_configs.fsrs) {
        setError(QStringLiteral("集合尚未启用 FSRS，模拟仍使用预设参数，但结果只作参考。"));
    }
}

void FsrsSimulatorDialog::buildUi()
{
    const UiColors colors = uiColors();

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(14);

    auto *title = new QLabel(QStringLiteral("FSRS 学习量模拟器"), this);
    title->setObjectName(QStringLiteral("fsrsTitle"));
    root->addWidget(title);

    QString subtitle = m_deckName.isEmpty() ? QStringLiteral("当前牌组") : m_deckName;
    if (m_haveConfig) {
        subtitle += QStringLiteral(" · 预设：%1 · 集合%2")
                        .arg(m_config.name.isEmpty() ? QStringLiteral("默认") : m_config.name,
                             m_configs.fsrs ? QStringLiteral("已启用 FSRS")
                                            : QStringLiteral("未启用 FSRS"));
    }
    auto *subtitleLabel = new QLabel(subtitle, this);
    subtitleLabel->setObjectName(QStringLiteral("fsrsSubtitle"));
    subtitleLabel->setWordWrap(true);
    root->addWidget(subtitleLabel);

    auto *card = new QFrame(this);
    card->setObjectName(QStringLiteral("fsrsCard"));
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(16, 14, 16, 14);
    cardLayout->setSpacing(11);

    auto *modeRow = new QWidget(card);
    auto *modeLayout = new QHBoxLayout(modeRow);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(8);
    auto *modeLabel = new QLabel(QStringLiteral("模拟模式"), modeRow);
    modeLabel->setObjectName(QStringLiteral("fieldLabel"));
    m_modeReview = new QPushButton(QStringLiteral("每日复习模拟"), modeRow);
    m_modeReview->setObjectName(QStringLiteral("mode"));
    m_modeReview->setCheckable(true);
    m_modeReview->setChecked(true);
    m_modeReview->setCursor(Qt::PointingHandCursor);
    m_modeWorkload = new QPushButton(QStringLiteral("目标保留率工作量"), modeRow);
    m_modeWorkload->setObjectName(QStringLiteral("mode"));
    m_modeWorkload->setCheckable(true);
    m_modeWorkload->setCursor(Qt::PointingHandCursor);
    auto *modeGroup = new QButtonGroup(this);
    modeGroup->setExclusive(true);
    modeGroup->addButton(m_modeReview);
    modeGroup->addButton(m_modeWorkload);
    modeLayout->addWidget(modeLabel);
    modeLayout->addWidget(m_modeReview);
    modeLayout->addWidget(m_modeWorkload);
    modeLayout->addStretch(1);
    cardLayout->addWidget(modeRow);

    auto *easyRow = new QWidget(card);
    auto *easyLayout = new QHBoxLayout(easyRow);
    easyLayout->setContentsMargins(0, 0, 0, 0);
    easyLayout->setSpacing(6);
    auto *easyLabel = new QLabel(QStringLiteral("模拟专用简单日负荷（不修改预设）"), easyRow);
    easyLabel->setObjectName(QStringLiteral("fieldLabel"));
    easyLayout->addWidget(easyLabel);
    static const char *const kWeekdays[7] = {"周一", "周二", "周三", "周四", "周五", "周六",
                                             "周日"};
    for (int i = 0; i < 7; ++i) {
        auto *chip = new QPushButton(QString::fromUtf8(kWeekdays[i]), easyRow);
        chip->setObjectName(QStringLiteral("easyDay"));
        chip->setCursor(Qt::PointingHandCursor);
        chip->setToolTip(QStringLiteral("点击在 100% → 50% → 0% 之间切换"));
        connect(chip, &QPushButton::clicked, this, [this, i]() { cycleEasyDay(i); });
        m_easyDayChips.push_back(chip);
        easyLayout->addWidget(chip);
    }
    easyLayout->addStretch(1);
    cardLayout->addWidget(easyRow);

    auto *inputRow = new QWidget(card);
    auto *inputLayout = new QHBoxLayout(inputRow);
    inputLayout->setContentsMargins(0, 0, 0, 0);
    inputLayout->setSpacing(10);
    m_daysInput = new QLineEdit(inputRow);
    m_daysInput->setText(QStringLiteral("365"));
    m_daysInput->setValidator(new QIntValidator(1, 3650, m_daysInput));
    m_daysInput->setMaximumWidth(150);
    m_daysInput->setToolTip(QStringLiteral("模拟天数，1–3650"));
    auto *daysLabel = new QLabel(QStringLiteral("模拟天数"), inputRow);
    daysLabel->setObjectName(QStringLiteral("fieldLabel"));
    m_deckSizeInput = new QLineEdit(inputRow);
    m_deckSizeInput->setText(QStringLiteral("0"));
    m_deckSizeInput->setValidator(new QIntValidator(0, 100000, m_deckSizeInput));
    m_deckSizeInput->setMaximumWidth(150);
    m_deckSizeInput->setToolTip(QStringLiteral("模拟期间额外加入的新卡数量，0–100000"));
    auto *sizeLabel = new QLabel(QStringLiteral("额外新卡"), inputRow);
    sizeLabel->setObjectName(QStringLiteral("fieldLabel"));
    m_runButton = new QPushButton(QStringLiteral("运行模拟"), inputRow);
    m_runButton->setObjectName(QStringLiteral("run"));
    m_runButton->setCursor(Qt::PointingHandCursor);
    inputLayout->addWidget(daysLabel);
    inputLayout->addWidget(m_daysInput);
    inputLayout->addWidget(sizeLabel);
    inputLayout->addWidget(m_deckSizeInput);
    inputLayout->addStretch(1);
    inputLayout->addWidget(m_runButton);
    cardLayout->addWidget(inputRow);

    root->addWidget(card);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("fsrsHint"));
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

    m_errorLabel = new QLabel(this);
    m_errorLabel->setObjectName(QStringLiteral("fsrsError"));
    m_errorLabel->setWordWrap(true);
    m_errorLabel->hide();
    root->addWidget(m_errorLabel);

    auto *scroll = new QScrollArea(this);
    m_scroll = scroll;
    scroll->setObjectName(QStringLiteral("fsrsScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QPalette scrollPalette = scroll->palette();
    scrollPalette.setColor(QPalette::Base, Qt::transparent);
    scrollPalette.setColor(QPalette::Window, Qt::transparent);
    scroll->setPalette(scrollPalette);
    scroll->viewport()->setAutoFillBackground(false);
    m_resultsHost = new QWidget(scroll);
    m_resultsHost->setObjectName(QStringLiteral("fsrsResults"));
    m_resultsHost->setAutoFillBackground(false);
    m_resultsLayout = new QVBoxLayout(m_resultsHost);
    m_resultsLayout->setContentsMargins(0, 0, 0, 0);
    m_resultsLayout->setSpacing(6);
    scroll->setWidget(m_resultsHost);
    root->addWidget(scroll, 1);

    auto *bottom = new QHBoxLayout;
    bottom->addStretch(1);
    auto *closeButton = new QPushButton(QStringLiteral("关闭"), this);
    closeButton->setObjectName(QStringLiteral("close"));
    closeButton->setCursor(Qt::PointingHandCursor);
    bottom->addWidget(closeButton);
    root->addLayout(bottom);

    connect(closeButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_runButton, &QPushButton::clicked, this, &FsrsSimulatorDialog::runSimulation);
    connect(m_modeReview, &QPushButton::clicked, this, [this]() {
        m_workloadMode = false;
        m_haveReview = false;
        m_haveWorkload = false;
        clearResults();
        updateModeUi();
        rebuildResults();
    });
    connect(m_modeWorkload, &QPushButton::clicked, this, [this]() {
        m_workloadMode = true;
        m_haveReview = false;
        m_haveWorkload = false;
        clearResults();
        updateModeUi();
        rebuildResults();
    });

    Q_UNUSED(colors);
    updateModeUi();
    rebuildResults();
}

void FsrsSimulatorDialog::updateModeUi()
{
    QString text = m_workloadMode
        ? QStringLiteral("比较不同目标保留率下的总复习量、预计耗时和期末记忆量。")
        : QStringLiteral("使用当前预设的 FSRS 参数、每日限额、简单日和复习排序；"
                         "额外新卡数为模拟期间加入的卡片。");
    if (m_usingDefaultParams) {
        text += QStringLiteral(" 该预设尚未保存 FSRS 参数，当前使用 Anki 默认参数。");
    }
    m_statusLabel->setText(text);
}

void FsrsSimulatorDialog::updateEasyDayChip(int index)
{
    if (index < 0 || index >= m_easyDayChips.size() || index >= m_easyDays.size()) {
        return;
    }
    static const char *const kWeekdays[7] = {"周一", "周二", "周三", "周四", "周五", "周六",
                                             "周日"};
    QPushButton *chip = m_easyDayChips[index];
    const float value = m_easyDays[index];
    chip->setText(QStringLiteral("%1 %2").arg(QString::fromUtf8(kWeekdays[index]),
                                              easyDayLabel(value)));
    const char *level = value >= 0.999f ? "full" : (value >= 0.499f ? "half" : "off");
    chip->setProperty("level", QString::fromLatin1(level));
    chip->style()->unpolish(chip);
    chip->style()->polish(chip);
}

void FsrsSimulatorDialog::cycleEasyDay(int index)
{
    if (index < 0 || index >= m_easyDays.size()) {
        return;
    }
    const float current = m_easyDays[index];
    m_easyDays[index] = current >= 0.999f ? 0.5f : (current >= 0.499f ? 0.0f : 1.0f);
    updateEasyDayChip(index);
}

QVector<float> FsrsSimulatorDialog::selectedParams() const
{
    if (!m_config.fsrsParams6.isEmpty()) {
        return m_config.fsrsParams6;
    }
    if (!m_config.fsrsParams5.isEmpty()) {
        return m_config.fsrsParams5;
    }
    if (!m_config.fsrsParams4.isEmpty()) {
        return m_config.fsrsParams4;
    }
    // A preset that was never saved has no weights of its own; Anki falls back
    // to the same FSRS-6 defaults it exposes in the deck options screen.
    if (!m_configs.defaults.fsrsParams6.isEmpty()) {
        return m_configs.defaults.fsrsParams6;
    }
    if (!m_configs.defaults.fsrsParams5.isEmpty()) {
        return m_configs.defaults.fsrsParams5;
    }
    return m_configs.defaults.fsrsParams4;
}

FsrsSimulationRequest FsrsSimulatorDialog::requestFromUi() const
{
    FsrsSimulationRequest request;
    request.params = selectedParams();
    request.desiredRetention = m_config.desiredRetention > 0 ? m_config.desiredRetention : 0.9f;
    request.deckSize = m_deckSizeInput->text().trimmed().toUInt();
    request.daysToSimulate = m_daysInput->text().trimmed().toUInt();
    request.newLimit = m_config.newPerDay;
    request.reviewLimit = m_config.reviewsPerDay;
    request.maxInterval = m_config.maximumReviewInterval;
    QString preset = m_config.name;
    preset.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
    preset.replace(QStringLiteral("\""), QStringLiteral("\\\""));
    request.search = preset.isEmpty() ? QStringLiteral("-is:suspended")
                                      : QStringLiteral("preset:\"%1\" -is:suspended").arg(preset);
    request.newCardsIgnoreReviewLimit = m_configs.newCardsIgnoreReviewLimit;
    request.easyDaysPercentages = m_easyDays.size() == 7 ? m_easyDays : QVector<float>(7, 1.0f);
    request.reviewOrder = m_config.reviewOrder;
    request.suspendAfterLapse = m_config.leechAction == 0;
    request.suspendAfterLapseCount = m_config.leechThreshold;
    request.historicalRetention = m_config.historicalRetention;
    request.learningStepCount = static_cast<uint32_t>(m_config.learnSteps.size());
    request.relearningStepCount = static_cast<uint32_t>(m_config.relearnSteps.size());
    return request;
}

void FsrsSimulatorDialog::setError(const QString &message)
{
    m_errorLabel->setText(message);
    m_errorLabel->setVisible(!message.isEmpty());
}

void FsrsSimulatorDialog::runSimulation()
{
    if (!m_haveConfig || !m_paramsReady) {
        return;
    }
    bool daysOk = false;
    const uint days = m_daysInput->text().trimmed().toUInt(&daysOk);
    if (!daysOk || days < 1 || days > 3650) {
        setError(QStringLiteral("模拟天数必须在 1 到 3650 天之间。"));
        return;
    }
    bool sizeOk = false;
    const uint deckSize = m_deckSizeInput->text().trimmed().toUInt(&sizeOk);
    if (!sizeOk || deckSize > 100000) {
        setError(QStringLiteral("额外新卡数量必须在 0 到 100000 之间。"));
        return;
    }

    const FsrsSimulationRequest request = requestFromUi();
    m_runButton->setEnabled(false);
    m_runButton->setText(QStringLiteral("模拟中…"));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();

    QString error;
    if (m_workloadMode) {
        m_workload = m_backend->simulateFsrsWorkload(request, &error);
        m_haveWorkload = error.isEmpty();
        m_haveReview = false;
    } else {
        m_review = m_backend->simulateFsrsReview(request, &error);
        m_haveReview = error.isEmpty();
        m_haveWorkload = false;
    }

    QApplication::restoreOverrideCursor();
    m_runButton->setEnabled(true);
    m_runButton->setText(QStringLiteral("运行模拟"));

    if (!error.isEmpty()) {
        setError(QStringLiteral("FSRS 模拟失败：%1").arg(error));
    } else {
        setError(QString());
    }
    rebuildResults();
}

void FsrsSimulatorDialog::clearResults()
{
    while (QLayoutItem *item = m_resultsLayout->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->deleteLater();
        }
        delete item;
    }
}

void FsrsSimulatorDialog::rebuildResults()
{
    clearResults();
    // Replacing the content keeps the old scroll offset otherwise, hiding the
    // summary card after switching modes.
    if (m_scroll) {
        m_scroll->verticalScrollBar()->setValue(0);
    }
    const UiColors colors = uiColors();
    const QColor accent(colors.accent);

    if (m_workloadMode) {
        if (!m_haveWorkload) {
            auto *empty = makeCell(m_resultsHost,
                                   QStringLiteral("运行模拟后，这里会按 70–97% 的目标保留率"
                                                  "列出复习量、耗时与期末记忆量。"),
                                   QStringLiteral("fsrsHint"));
            empty->setWordWrap(true);
            m_resultsLayout->addWidget(empty);
            m_resultsLayout->addStretch(1);
            return;
        }

        QVector<uint32_t> retentions = m_workload.memorized.keys().toVector();
        std::sort(retentions.begin(), retentions.end());
        if (retentions.isEmpty()) {
            auto *empty = makeCell(m_resultsHost, QStringLiteral("模拟没有返回可用数据。"),
                                   QStringLiteral("fsrsHint"));
            m_resultsLayout->addWidget(empty);
            m_resultsLayout->addStretch(1);
            return;
        }

        const float days = std::max(1.0f, m_daysInput->text().trimmed().toFloat());
        auto metricValue = [this, days](uint32_t retention) {
            const float memorized = m_workload.memorized.value(retention);
            const uint32_t reviews = m_workload.reviewCount.value(retention);
            const float seconds = m_workload.cost.value(retention);
            switch (m_metric) {
            case 1:
                return seconds / days;
            case 2:
                return static_cast<float>(reviews) / days;
            case 3:
                return (memorized - m_workload.reviewlessEndMemorized) * 3600.0f
                    / std::max(1.0f, seconds);
            default:
                return memorized;
            }
        };
        float maxValue = 1.0f;
        for (const uint32_t retention : retentions) {
            maxValue = std::max(maxValue, metricValue(retention));
        }

        auto *summary = new QLabel(
            QStringLiteral("工作量模拟 · <span style=\"color:%1; font-weight:600\">无复习时的"
                           "期末记忆量 %2</span> · 共比较 %3 档目标保留率")
                .arg(colors.accent)
                .arg(m_workload.reviewlessEndMemorized, 0, 'f', 0)
                .arg(retentions.size()),
            m_resultsHost);
        summary->setObjectName(QStringLiteral("fsrsSummary"));
        summary->setWordWrap(true);
        m_resultsLayout->addWidget(summary);

        auto *metricRow = new QWidget(m_resultsHost);
        auto *metricLayout = new QHBoxLayout(metricRow);
        metricLayout->setContentsMargins(2, 2, 2, 2);
        metricLayout->setSpacing(8);
        auto *metricLabel = new QLabel(QStringLiteral("曲线指标"), metricRow);
        metricLabel->setObjectName(QStringLiteral("fieldLabel"));
        metricLayout->addWidget(metricLabel);
        static const char *const kMetricNames[4] = {"记忆量", "每日用时", "每日复习数",
                                                    "每小时新增记忆"};
        for (int i = 0; i < 4; ++i) {
            auto *button = new QPushButton(QString::fromUtf8(kMetricNames[i]), metricRow);
            button->setObjectName(QStringLiteral("metric"));
            button->setCheckable(true);
            button->setChecked(i == m_metric);
            button->setCursor(Qt::PointingHandCursor);
            connect(button, &QPushButton::clicked, this, [this, i]() {
                m_metric = i;
                rebuildResults();
            });
            metricLayout->addWidget(button);
        }
        metricLayout->addStretch(1);
        m_resultsLayout->addWidget(metricRow);

        for (const uint32_t retention : retentions) {
            const float memorized = m_workload.memorized.value(retention);
            const uint32_t reviews = m_workload.reviewCount.value(retention);
            const float seconds = m_workload.cost.value(retention);
            const float value = metricValue(retention);

            QWidget *row = makeRow(m_resultsHost);
            auto *layout = static_cast<QHBoxLayout *>(row->layout());
            layout->addWidget(makeCell(row, QStringLiteral("保留率 %1%").arg(retention),
                                       QStringLiteral("rowText"), 86));
            auto *bar = new SimulationBar(row);
            bar->setValue(maxValue > 0 ? value / maxValue : 0.0f, accent);
            layout->addWidget(bar);
            layout->addWidget(makeCell(row, QStringLiteral("复习 %1 次").arg(reviews),
                                       QStringLiteral("rowMuted"), 86));
            layout->addWidget(
                makeCell(row, QStringLiteral("%1 小时").arg(seconds / 3600.0, 0, 'f', 1),
                         QStringLiteral("rowMuted"), 86));
            QString metricText;
            switch (m_metric) {
            case 1:
                metricText = QStringLiteral("%1 分钟/天").arg(value / 60.0, 0, 'f', 1);
                break;
            case 2:
                metricText = QStringLiteral("%1 次/天").arg(value, 0, 'f', 1);
                break;
            case 3:
                metricText = QStringLiteral("%1 张/小时").arg(value, 0, 'f', 1);
                break;
            default:
                metricText = QStringLiteral("记忆量 %1").arg(memorized, 0, 'f', 0);
                break;
            }
            layout->addWidget(makeCell(row, metricText, QStringLiteral("rowMuted")));
            layout->addStretch(1);
            m_resultsLayout->addWidget(row);
        }
        m_resultsLayout->addStretch(1);
        return;
    }

    if (!m_haveReview) {
        auto *empty = makeCell(m_resultsHost,
                               QStringLiteral("运行模拟后，这里会把未来复习量按 12 段展示。"),
                               QStringLiteral("fsrsHint"));
        empty->setWordWrap(true);
        m_resultsLayout->addWidget(empty);
        m_resultsLayout->addStretch(1);
        return;
    }

    const int length = std::min({m_review.dailyReviewCount.size(),
                                 m_review.dailyNewCount.size(),
                                 m_review.dailyTimeCost.size()});
    if (length == 0) {
        auto *empty = makeCell(m_resultsHost, QStringLiteral("模拟没有返回可用数据。"),
                               QStringLiteral("fsrsHint"));
        m_resultsLayout->addWidget(empty);
        m_resultsLayout->addStretch(1);
        return;
    }

    qint64 totalReviews = 0;
    qint64 totalNew = 0;
    double totalSeconds = 0;
    for (int i = 0; i < length; ++i) {
        totalReviews += m_review.dailyReviewCount[i];
        totalNew += m_review.dailyNewCount[i];
        totalSeconds += m_review.dailyTimeCost[i];
    }
    const float finalKnowledge = m_review.accumulatedKnowledge.isEmpty()
        ? 0.0f
        : m_review.accumulatedKnowledge.last();

    auto *summary = new QLabel(
        QStringLiteral("模拟 <b>%1</b> 天 · 预计复习 <b>%2</b> 次 · 新卡 <b>%3</b> 张 · "
                       "总用时 <b>%4</b> 小时 · 期末记忆量 <b>%5</b>")
            .arg(length)
            .arg(totalReviews)
            .arg(totalNew)
            .arg(totalSeconds / 3600.0, 0, 'f', 1)
            .arg(finalKnowledge, 0, 'f', 0),
        m_resultsHost);
    summary->setObjectName(QStringLiteral("fsrsSummary"));
    summary->setWordWrap(true);
    m_resultsLayout->addWidget(summary);

    const int bucketSize = std::max(1, (length + 11) / 12);
    struct Bucket
    {
        int start = 0;
        int end = 0;
        qint64 reviews = 0;
        qint64 newCards = 0;
        double seconds = 0;
    };
    QVector<Bucket> buckets;
    qint64 maxReviews = 1;
    for (int start = 0; start < length; start += bucketSize) {
        const int end = std::min(start + bucketSize, length);
        Bucket bucket;
        bucket.start = start + 1;
        bucket.end = end;
        for (int i = start; i < end; ++i) {
            bucket.reviews += m_review.dailyReviewCount[i];
            bucket.newCards += m_review.dailyNewCount[i];
            bucket.seconds += m_review.dailyTimeCost[i];
        }
        maxReviews = std::max(maxReviews, bucket.reviews);
        buckets.push_back(bucket);
    }

    for (const Bucket &bucket : buckets) {
        QWidget *row = makeRow(m_resultsHost);
        auto *layout = static_cast<QHBoxLayout *>(row->layout());
        layout->addWidget(makeCell(row, QStringLiteral("第 %1–%2 天").arg(bucket.start).arg(bucket.end),
                                   QStringLiteral("rowMuted"), 100));
        auto *bar = new SimulationBar(row);
        bar->setValue(static_cast<float>(bucket.reviews) / static_cast<float>(maxReviews), accent);
        layout->addWidget(bar);
        layout->addWidget(makeCell(row, QStringLiteral("复习 %1").arg(bucket.reviews),
                                   QStringLiteral("rowText"), 84));
        layout->addWidget(makeCell(row, QStringLiteral("新卡 %1").arg(bucket.newCards),
                                   QStringLiteral("rowMuted"), 84));
        layout->addWidget(makeCell(row, QStringLiteral("%1 分钟").arg(bucket.seconds / 60.0, 0, 'f', 0),
                                   QStringLiteral("rowMuted")));
        layout->addStretch(1);
        m_resultsLayout->addWidget(row);
    }
    m_resultsLayout->addStretch(1);
}
