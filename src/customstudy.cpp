#include "customstudy.h"

#include "anki_backend.h"

#include <QApplication>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPalette>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {

struct Theme
{
    QString bg;
    QString surface;
    QString border;
    QString text;
    QString muted;
    QString hover;
    QString accent;
    QString accentSoft;
    QString danger;
    QString tile;
};

Theme theme()
{
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    Theme t;
    t.bg = dark ? QStringLiteral("#1b1e23") : QStringLiteral("#f4f5f7");
    t.surface = dark ? QStringLiteral("#24282f") : QStringLiteral("#ffffff");
    t.border = dark ? QStringLiteral("#333941") : QStringLiteral("#e3e6ea");
    t.text = dark ? QStringLiteral("#e7eaef") : QStringLiteral("#1f2933");
    t.muted = dark ? QStringLiteral("#98a1ad") : QStringLiteral("#7b8794");
    t.hover = dark ? QStringLiteral("#2e343c") : QStringLiteral("#eceff3");
    t.accent = dark ? QStringLiteral("#6c97ff") : QStringLiteral("#2f6fed");
    t.accentSoft = dark ? QStringLiteral("#2b3d5c") : QStringLiteral("#e3edff");
    t.danger = dark ? QStringLiteral("#ff8080") : QStringLiteral("#c0392b");
    t.tile = dark ? QStringLiteral("#2a2f37") : QStringLiteral("#f8f9fb");
    return t;
}

QString customStudyStyleSheet()
{
    const Theme t = theme();
    return QStringLiteral(R"(
QDialog#customStudyDialog { background: %1; }
QLabel#csTitle { color: %4; font-size: 22px; font-weight: 600; }
QLabel#csSubtitle { color: %5; font-size: 12px; }
QListWidget#csNav { background: %2; border: 1px solid %3; border-radius: 12px; padding: 8px; outline: 0; }
QListWidget#csNav::item { color: %5; padding: 12px 14px; margin: 1px 0; border-radius: 8px; }
QListWidget#csNav::item:hover { background: %6; color: %4; }
QListWidget#csNav::item:selected { background: %8; color: %7; font-weight: 600; }
QFrame#csPanel { background: %2; border: 1px solid %3; border-radius: 12px; }
QLabel#csPageTitle { color: %4; font-size: 18px; font-weight: 600; }
QLabel#csPageHint { color: %5; font-size: 12px; }
QLabel#csDefaults { background: %10; border: 1px solid %3; border-radius: 8px; padding: 10px 12px; color: %5; font-size: 12px; }
QLabel#csFieldLabel { color: %4; font-size: 12px; font-weight: 600; }
QLabel#csStatus { color: %5; font-size: 12px; }
QLabel#csTip { color: %5; font-size: 12px; }
QStackedWidget { background: transparent; }
QSpinBox, QComboBox, QLineEdit { background: %1; color: %4; border: 1px solid %3; border-radius: 8px; padding: 8px 10px; selection-background-color: %7; }
QSpinBox:focus, QComboBox:focus, QLineEdit:focus { border-color: %7; }
QSpinBox::up-button, QSpinBox::down-button { subcontrol-origin: border; width: 22px; border: none; background: transparent; }
QSpinBox::up-button { subcontrol-position: top right; border-top-right-radius: 8px; }
QSpinBox::down-button { subcontrol-position: bottom right; border-bottom-right-radius: 8px; }
QSpinBox::up-button:hover, QSpinBox::down-button:hover { background: %6; }
QSpinBox::up-arrow { width: 0; height: 0; border-left: 4px solid transparent; border-right: 4px solid transparent; border-bottom: 5px solid %5; }
QSpinBox::down-arrow { width: 0; height: 0; border-left: 4px solid transparent; border-right: 4px solid transparent; border-top: 5px solid %5; }
QComboBox QAbstractItemView { background: %2; color: %4; border: 1px solid %3; selection-background-color: %8; selection-color: %7; }
QPushButton#csPrimary { background: %7; color: #ffffff; border: none; border-radius: 8px; padding: 10px 26px; font-weight: 600; }
QPushButton#csPrimary:hover { background: %9; }
QPushButton#csPrimary:disabled { background: %3; color: %5; }
QPushButton#csSecondary { background: transparent; color: %4; border: 1px solid %3; border-radius: 8px; padding: 10px 20px; }
QPushButton#csSecondary:hover { background: %6; }
)")
        .arg(t.bg, t.surface, t.border, t.text, t.muted, t.hover, t.accent, t.accentSoft,
             t.accent, t.tile);
}

struct ModeSpec
{
    const char *nav;
    const char *title;
    const char *hint;
    const char *amount;
    const char *suffix;
    int minimum;
    int maximum;
    int value;
};

const ModeSpec kModes[6] = {
    {"增加新卡", "增加今日新卡",
     "临时提高今天的新卡上限，不创建筛选牌组；明天自动恢复原上限。",
     "增加数量", " 张", 1, 999, 10},
    {"增加复习", "增加今日复习",
     "临时提高今天的复习上限，不拆散原有排期；明天自动恢复原上限。",
     "增加数量", " 张", 1, 999, 10},
    {"复习遗忘", "复习最近遗忘的卡",
     "把最近若干天里评为「忘记」的卡片收进筛选牌组，适合集中补漏。",
     "最近天数", " 天", 1, 365, 1},
    {"提前复习", "提前复习到期卡",
     "把未来若干天内到期的卡片提前到今天；作答会按原计划重新排期。",
     "提前天数", " 天", 1, 365, 7},
    {"预览新卡", "预览最近的新卡",
     "只看最近若干天新增的新卡，不改变它们原来的到期时间。",
     "最近天数", " 天", 1, 365, 7},
    {"按标签突击", "按标签突击",
     "按标签挑一批卡片突击练习，可限定卡片状态并排除不想练的标签。",
     nullptr, nullptr, 0, 0, 0},
};

const char *const kTips[6] = {
    "· 只提高今天的新卡上限\n· 明天自动恢复原上限\n· 可以多次追加",
    "· 只提高今天的复习上限\n· 不拆散原有排期\n· 可以多次追加",
    "· 收进「自定义学习进程」筛选牌组\n· 作答记录正常保存\n· 学完可在右键清空",
    "· 把未来到期卡提前到今天\n· 作答会按原计划重新排期\n· 学完可在右键清空",
    "· 只预览最近新增的新卡\n· 不改变原到期时间\n· 学完可在右键清空",
    "· 按标签组合筛选卡片\n· 可排除不想练的标签\n· 不打乱原有排期",
};

QStringList splitTags(const QString &text)
{
    QStringList tags;
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("\\s+")),
                                         Qt::SkipEmptyParts);
    for (QString tag : parts) {
        if (tag.startsWith(QLatin1Char('#'))) {
            tag.remove(0, 1);
        }
        if (!tag.isEmpty()) {
            tags << tag;
        }
    }
    return tags;
}

} // namespace

CustomStudyDialog::CustomStudyDialog(AnkiBackend *backend, qint64 deckId,
                                     const QString &deckName, QWidget *parent)
    : QDialog(parent), m_backend(backend), m_deckId(deckId)
{
    setObjectName(QStringLiteral("customStudyDialog"));
    setWindowTitle(QStringLiteral("自定义学习"));
    setMinimumSize(720, 520);
    resize(780, 560);
    buildUi(deckName);
    // Apply after the children and list items exist: item sub-control rules
    // (rounded selection) only polish once the view has content.
    setStyleSheet(customStudyStyleSheet());
    refreshDefaults();
}

void CustomStudyDialog::buildUi(const QString &deckName)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 18);
    root->setSpacing(16);

    auto *title = new QLabel(QStringLiteral("自定义学习"), this);
    title->setObjectName(QStringLiteral("csTitle"));
    auto *subtitle = new QLabel(
        QStringLiteral("为「%1」临时调整今天的学习内容").arg(deckName), this);
    subtitle->setObjectName(QStringLiteral("csSubtitle"));
    root->addWidget(title);
    root->addWidget(subtitle);

    auto *body = new QHBoxLayout;
    body->setSpacing(18);

    m_nav = new QListWidget(this);
    m_nav->setObjectName(QStringLiteral("csNav"));
    m_nav->setFixedWidth(190);
    m_nav->setFrameShape(QFrame::NoFrame);
    for (const ModeSpec &mode : kModes) {
        auto *item = new QListWidgetItem(QString::fromUtf8(mode.nav), m_nav);
        item->setSizeHint(QSize(0, 46));
    }
    body->addWidget(m_nav);

    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("csPanel"));
    auto *panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(22, 20, 22, 18);
    panelLayout->setSpacing(12);

    m_pageTitle = new QLabel(panel);
    m_pageTitle->setObjectName(QStringLiteral("csPageTitle"));
    m_pageHint = new QLabel(panel);
    m_pageHint->setObjectName(QStringLiteral("csPageHint"));
    m_pageHint->setWordWrap(true);
    m_defaultsLabel = new QLabel(panel);
    m_defaultsLabel->setObjectName(QStringLiteral("csDefaults"));
    m_defaultsLabel->setWordWrap(true);
    panelLayout->addWidget(m_pageTitle);
    panelLayout->addWidget(m_pageHint);
    panelLayout->addWidget(m_defaultsLabel);

    m_pages = new QStackedWidget(panel);
    for (int i = 0; i < 5; ++i) {
        auto *page = new QWidget(m_pages);
        auto *layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 6, 0, 0);
        layout->setSpacing(8);
        auto *label = new QLabel(QString::fromUtf8(kModes[i].amount), page);
        label->setObjectName(QStringLiteral("csFieldLabel"));
        m_amount[i] = new QSpinBox(page);
        m_amount[i]->setRange(kModes[i].minimum, kModes[i].maximum);
        m_amount[i]->setValue(kModes[i].value);
        m_amount[i]->setSuffix(QString::fromUtf8(kModes[i].suffix));
        layout->addWidget(label);
        layout->addWidget(m_amount[i]);
        auto *tip = new QLabel(QString::fromUtf8(kTips[i]), page);
        tip->setObjectName(QStringLiteral("csTip"));
        tip->setWordWrap(true);
        layout->addSpacing(6);
        layout->addWidget(tip);
        layout->addStretch(1);
        m_pages->addWidget(page);
    }

    auto *cramPage = new QWidget(m_pages);
    auto *cramLayout = new QVBoxLayout(cramPage);
    cramLayout->setContentsMargins(0, 6, 0, 0);
    cramLayout->setSpacing(8);
    auto addField = [this, cramPage, cramLayout](const QString &text, QWidget *widget) {
        auto *label = new QLabel(text, cramPage);
        label->setObjectName(QStringLiteral("csFieldLabel"));
        cramLayout->addWidget(label);
        cramLayout->addWidget(widget);
    };
    m_cramKind = new QComboBox(cramPage);
    m_cramKind->addItem(QStringLiteral("到期卡片"), QStringLiteral("due"));
    m_cramKind->addItem(QStringLiteral("新卡"), QStringLiteral("new"));
    m_cramKind->addItem(QStringLiteral("复习卡"), QStringLiteral("review"));
    m_cramKind->addItem(QStringLiteral("全部卡片"), QStringLiteral("all"));
    addField(QStringLiteral("卡片范围"), m_cramKind);
    m_cramLimit = new QSpinBox(cramPage);
    m_cramLimit->setRange(1, 9999);
    m_cramLimit->setValue(100);
    m_cramLimit->setSuffix(QStringLiteral(" 张"));
    addField(QStringLiteral("最多抽取"), m_cramLimit);
    m_includeTags = new QLineEdit(cramPage);
    m_includeTags->setPlaceholderText(QStringLiteral("包含标签，空格分隔，可留空"));
    addField(QStringLiteral("包含标签"), m_includeTags);
    m_excludeTags = new QLineEdit(cramPage);
    m_excludeTags->setPlaceholderText(QStringLiteral("排除标签，空格分隔，可留空"));
    addField(QStringLiteral("排除标签"), m_excludeTags);
    auto *cramTip = new QLabel(QString::fromUtf8(kTips[5]), cramPage);
    cramTip->setObjectName(QStringLiteral("csTip"));
    cramTip->setWordWrap(true);
    cramLayout->addSpacing(6);
    cramLayout->addWidget(cramTip);
    cramLayout->addStretch(1);
    m_pages->addWidget(cramPage);

    panelLayout->addWidget(m_pages, 1);
    body->addWidget(panel, 1);
    root->addLayout(body, 1);

    auto *footer = new QHBoxLayout;
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("csStatus"));
    footer->addWidget(m_status, 1);
    auto *cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setObjectName(QStringLiteral("csSecondary"));
    cancel->setCursor(Qt::PointingHandCursor);
    m_create = new QPushButton(QStringLiteral("开始学习"), this);
    m_create->setObjectName(QStringLiteral("csPrimary"));
    m_create->setCursor(Qt::PointingHandCursor);
    m_create->setDefault(true);
    footer->addWidget(cancel);
    footer->addWidget(m_create);
    root->addLayout(footer);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_create, &QPushButton::clicked, this, &CustomStudyDialog::createSession);
    connect(m_nav, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= m_pages->count()) {
            return;
        }
        m_pages->setCurrentIndex(row);
        m_pageTitle->setText(QString::fromUtf8(kModes[row].title));
        m_pageHint->setText(QString::fromUtf8(kModes[row].hint));
        m_status->setStyleSheet(QString());
        m_status->clear();
        updateDefaultsText();
    });
    m_nav->setCurrentRow(0);
}

void CustomStudyDialog::refreshDefaults()
{
    m_filteredBefore = filteredDeckIds();
    QString error;
    const CustomStudyDefaults defaults = m_backend->customStudyDefaults(m_deckId, &error);
    if (!error.isEmpty()) {
        m_defaultsLabel->setText(
            QStringLiteral("读取学习上限失败：%1。仍可直接创建。").arg(error));
        return;
    }
    m_knownTags.clear();
    for (const CustomStudyDefaults::Tag &tag : defaults.tags) {
        if (!tag.name.isEmpty()) {
            m_knownTags << tag.name;
        }
    }
    if (!m_knownTags.isEmpty()) {
        const QString preview = m_knownTags.mid(0, 6).join(QStringLiteral(" · "));
        m_includeTags->setPlaceholderText(
            QStringLiteral("包含标签，例如 %1").arg(preview));
    }
    m_defaultsLabel->setProperty("availableNew", defaults.availableNew);
    m_defaultsLabel->setProperty("availableReview", defaults.availableReview);
    m_defaultsLabel->setProperty("extendNew", defaults.extendNew);
    m_defaultsLabel->setProperty("extendReview", defaults.extendReview);
    m_defaultsLabel->setProperty("childrenNew", defaults.availableNewInChildren);
    m_defaultsLabel->setProperty("childrenReview", defaults.availableReviewInChildren);
    updateDefaultsText();
}

void CustomStudyDialog::updateDefaultsText()
{
    const int row = m_nav ? m_nav->currentRow() : 0;
    if (row != 0 && row != 1) {
        m_defaultsLabel->setText(
            QStringLiteral("会创建或复用「自定义学习进程」筛选牌组，学习结束后可随时清空。"));
        return;
    }
    const uint newLeft = m_defaultsLabel->property("availableNew").toUInt();
    const uint reviewLeft = m_defaultsLabel->property("availableReview").toUInt();
    const uint extendedNew = m_defaultsLabel->property("extendNew").toUInt();
    const uint extendedReview = m_defaultsLabel->property("extendReview").toUInt();
    const uint childNew = m_defaultsLabel->property("childrenNew").toUInt();
    const uint childReview = m_defaultsLabel->property("childrenReview").toUInt();
    if (row == 0) {
        QString text = QStringLiteral("今日还可增加新卡 %1 张").arg(newLeft);
        if (childNew > 0) {
            text += QStringLiteral("（子牌组另有 %1 张）").arg(childNew);
        }
        if (extendedNew > 0) {
            text += QStringLiteral(" · 今天已额外增加 %1 张").arg(extendedNew);
        }
        m_defaultsLabel->setText(text);
    } else {
        QString text = QStringLiteral("今日还可增加复习 %1 张").arg(reviewLeft);
        if (childReview > 0) {
            text += QStringLiteral("（子牌组另有 %1 张）").arg(childReview);
        }
        if (extendedReview > 0) {
            text += QStringLiteral(" · 今天已额外增加 %1 张").arg(extendedReview);
        }
        m_defaultsLabel->setText(text);
    }
}

QSet<qint64> CustomStudyDialog::filteredDeckIds()
{
    QSet<qint64> ids;
    QString error;
    const QVector<DeckEntry> decks = m_backend->deckNames(&error);
    if (!error.isEmpty()) {
        return ids;
    }
    for (const DeckEntry &deck : decks) {
        if (m_backend->deckIsFiltered(deck.id, &error)) {
            ids.insert(deck.id);
        }
    }
    return ids;
}

void CustomStudyDialog::createSession()
{
    const int row = m_nav->currentRow();
    if (row < 0 || row > 5) {
        return;
    }
    CustomStudyRequestData request;
    request.deckId = m_deckId;
    if (row < 5) {
        request.mode = static_cast<CustomStudyRequestData::Mode>(row);
        request.amount = m_amount[row]->value();
    } else {
        request.mode = CustomStudyRequestData::Mode::Cram;
        request.amount = m_cramLimit->value();
        request.cramKind = m_cramKind->currentIndex();
        request.includeTags = splitTags(m_includeTags->text());
        request.excludeTags = splitTags(m_excludeTags->text());
    }
    if (request.amount <= 0) {
        m_status->setText(QStringLiteral("数量必须大于 0。"));
        return;
    }

    m_create->setEnabled(false);
    m_status->setStyleSheet(QString());
    m_status->setText(QStringLiteral("正在创建…"));
    QString error;
    const bool ok = m_backend->customStudy(request, &error);
    m_create->setEnabled(true);
    if (!ok) {
        m_status->setStyleSheet(QStringLiteral("color:%1;").arg(theme().danger));
        m_status->setText(QStringLiteral("创建失败：%1")
                              .arg(error.isEmpty() ? QStringLiteral("未知错误") : error));
        return;
    }

    if (request.mode == CustomStudyRequestData::Mode::NewLimitDelta
        || request.mode == CustomStudyRequestData::Mode::ReviewLimitDelta) {
        m_createdDeckId = 0;
        accept();
        return;
    }

    // 找到刚创建（或复用）的筛选牌组，让调用方直接进入学习。
    const QSet<qint64> after = filteredDeckIds();
    for (qint64 id : after) {
        if (!m_filteredBefore.contains(id)) {
            m_createdDeckId = id;
            break;
        }
    }
    if (m_createdDeckId == 0) {
        QString nameError;
        for (const DeckEntry &deck : m_backend->deckNames(&nameError)) {
            if (!after.contains(deck.id)) {
                continue;
            }
            if (deck.name.contains(QStringLiteral("自定义学习"))
                || deck.name.contains(QStringLiteral("Custom Study"))) {
                m_createdDeckId = deck.id;
                break;
            }
        }
    }
    accept();
}
