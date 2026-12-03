#include "filtereddeck.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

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
    QString tile;
    QString danger;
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
    c.tile = dark ? QStringLiteral("#2a2f37") : QStringLiteral("#f8f9fb");
    c.danger = dark ? QStringLiteral("#ff8080") : QStringLiteral("#c0392b");
    return c;
}

QString filteredDialogStyleSheet()
{
    const UiColors c = uiColors();
    return QStringLiteral(R"(
QDialog#filteredDialog { background: %1; }
QLabel#fdTitle { color: %4; font-size: 20px; font-weight: 600; }
QLabel#fdSubtitle { color: %5; font-size: 12px; }
QFrame#fdCard { background: %2; border: 1px solid %3; border-radius: 12px; }
QLabel#fdField { color: %5; font-size: 12px; }
QLineEdit, QSpinBox, QComboBox {
    color: %4; background: %2; border: 1px solid %3; border-radius: 8px;
    padding: 7px 10px; selection-background-color: %6; min-height: 20px;
}
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: %6; }
QComboBox QAbstractItemView {
    color: %4; background: %2; border: 1px solid %3;
    selection-background-color: %6; selection-color: #ffffff; outline: 0;
}
QCheckBox { color: %4; font-size: 12px; spacing: 8px; }
QCheckBox::indicator {
    width: 15px; height: 15px; border: 1px solid %3; border-radius: 4px;
    background: %2;
}
QCheckBox::indicator:checked { background: %6; border-color: %6; }
QPushButton#primary {
    color: #ffffff; background: %6; border: none; border-radius: 8px;
    padding: 9px 22px; font-weight: 600;
}
QPushButton#primary:hover { background: %7; }
QPushButton#ghost {
    color: %4; background: %2; border: 1px solid %3; border-radius: 8px;
    padding: 9px 20px;
}
QPushButton#ghost:hover { border-color: %6; }
QLabel#fdHint { color: %5; font-size: 12px; }
QLabel#fdError { color: %9; font-size: 12px; }
)")
        .arg(c.bg, c.surface, c.border, c.text, c.muted, c.accent,
             c.bg == QStringLiteral("#1b1e23") ? QStringLiteral("#82a5ff")
                                               : QStringLiteral("#2560d8"),
             c.tile, c.danger);
}

QComboBox *makeOrderCombo(QWidget *parent)
{
    auto *combo = new QComboBox(parent);
    static const char *const kNames[11] = {
        "最早复习优先", "随机",         "间隔升序",       "间隔降序",
        "遗忘次数",     "添加顺序",     "到期顺序",       "添加顺序（反向）",
        "回忆概率升序", "回忆概率降序", "相对逾期程度",
    };
    for (int i = 0; i < 11; ++i) {
        combo->addItem(QString::fromUtf8(kNames[i]), i);
    }
    combo->setCurrentIndex(1); // RANDOM, same default as the gpui form
    return combo;
}

QLabel *fieldLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("fdField"));
    return label;
}

} // namespace

FilteredDeckDialog::FilteredDeckDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent)
    , m_backend(backend)
{
    setObjectName(QStringLiteral("filteredDialog"));
    setWindowTitle(QStringLiteral("新建筛选牌组"));
    setMinimumWidth(560);
    buildUi();
    setStyleSheet(filteredDialogStyleSheet());
    updateSecondRow();
}

void FilteredDeckDialog::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("新建筛选牌组"), this);
    title->setObjectName(QStringLiteral("fdTitle"));
    root->addWidget(title);

    auto *subtitle = new QLabel(
        QStringLiteral("用搜索条件临时组织卡片；筛选牌组不会移动原始卡片。"), this);
    subtitle->setObjectName(QStringLiteral("fdSubtitle"));
    subtitle->setWordWrap(true);
    root->addWidget(subtitle);

    auto *card = new QFrame(this);
    card->setObjectName(QStringLiteral("fdCard"));
    auto *form = new QFormLayout(card);
    form->setContentsMargins(16, 14, 16, 14);
    form->setSpacing(10);

    m_name = new QLineEdit(card);
    m_name->setText(QStringLiteral("筛选牌组"));
    m_search = new QLineEdit(card);
    m_search->setText(QStringLiteral("is:due"));
    m_search->setPlaceholderText(QStringLiteral("例如 is:due、deck:日语、tag:动词"));
    m_limit = new QSpinBox(card);
    m_limit->setRange(1, 100000);
    m_limit->setValue(100);
    m_order = makeOrderCombo(card);

    form->addRow(fieldLabel(QStringLiteral("名称"), card), m_name);
    form->addRow(fieldLabel(QStringLiteral("搜索条件"), card), m_search);
    auto *firstNumbers = new QHBoxLayout;
    firstNumbers->setSpacing(8);
    firstNumbers->addWidget(m_limit, 1);
    firstNumbers->addWidget(fieldLabel(QStringLiteral("排序"), card));
    firstNumbers->addWidget(m_order, 2);
    form->addRow(fieldLabel(QStringLiteral("卡片上限"), card), firstNumbers);
    root->addWidget(card);

    m_secondEnabled = new QCheckBox(QStringLiteral("添加第二条筛选条件"), this);
    root->addWidget(m_secondEnabled);

    m_secondRow = new QFrame(this);
    m_secondRow->setObjectName(QStringLiteral("fdCard"));
    auto *secondForm = new QFormLayout(m_secondRow);
    secondForm->setContentsMargins(16, 14, 16, 14);
    secondForm->setSpacing(10);
    m_search2 = new QLineEdit(m_secondRow);
    m_search2->setText(QStringLiteral("is:new"));
    m_limit2 = new QSpinBox(m_secondRow);
    m_limit2->setRange(1, 100000);
    m_limit2->setValue(100);
    m_order2 = makeOrderCombo(m_secondRow);
    secondForm->addRow(fieldLabel(QStringLiteral("搜索条件"), m_secondRow), m_search2);
    auto *secondNumbers = new QHBoxLayout;
    secondNumbers->setSpacing(8);
    secondNumbers->addWidget(m_limit2, 1);
    secondNumbers->addWidget(fieldLabel(QStringLiteral("排序"), m_secondRow));
    secondNumbers->addWidget(m_order2, 2);
    secondForm->addRow(fieldLabel(QStringLiteral("卡片上限"), m_secondRow), secondNumbers);
    root->addWidget(m_secondRow);

    m_reschedule = new QCheckBox(
        QStringLiteral("复习后按当前牌组选项重新安排卡片（会改变到期时间）"), this);
    root->addWidget(m_reschedule);

    auto *hint = new QLabel(
        QStringLiteral("提示：同一张卡片可以同时出现在多个筛选牌组中。"), this);
    hint->setObjectName(QStringLiteral("fdHint"));
    hint->setWordWrap(true);
    root->addWidget(hint);

    m_error = new QLabel(this);
    m_error->setObjectName(QStringLiteral("fdError"));
    m_error->setWordWrap(true);
    m_error->hide();
    root->addWidget(m_error);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setObjectName(QStringLiteral("ghost"));
    cancel->setCursor(Qt::PointingHandCursor);
    auto *create = new QPushButton(QStringLiteral("创建筛选牌组"), this);
    create->setObjectName(QStringLiteral("primary"));
    create->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(cancel);
    buttons->addWidget(create);
    root->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(create, &QPushButton::clicked, this, &FilteredDeckDialog::submit);
    connect(m_secondEnabled, &QCheckBox::toggled, this, &FilteredDeckDialog::updateSecondRow);
}

void FilteredDeckDialog::updateSecondRow()
{
    m_secondRow->setVisible(m_secondEnabled->isChecked());
    adjustSize();
}

void FilteredDeckDialog::setError(const QString &message)
{
    m_error->setText(message);
    m_error->setVisible(!message.isEmpty());
}

void FilteredDeckDialog::submit()
{
    const QString name = m_name->text().trimmed();
    if (name.isEmpty()) {
        setError(QStringLiteral("请输入筛选牌组名称。"));
        return;
    }
    const QString search = m_search->text().trimmed();
    if (search.isEmpty()) {
        setError(QStringLiteral("请输入搜索条件。"));
        return;
    }

    FilteredDeckUpdate update;
    update.name = name;
    update.reschedule = m_reschedule->isChecked();
    FilteredSearchTerm first;
    first.search = search;
    first.limit = static_cast<uint32_t>(m_limit->value());
    first.order = m_order->currentData().toInt();
    update.terms.push_back(first);

    if (m_secondEnabled->isChecked()) {
        const QString search2 = m_search2->text().trimmed();
        if (search2.isEmpty()) {
            setError(QStringLiteral("第二条搜索条件不能为空。"));
            return;
        }
        FilteredSearchTerm second;
        second.search = search2;
        second.limit = static_cast<uint32_t>(m_limit2->value());
        second.order = m_order2->currentData().toInt();
        update.terms.push_back(second);
    }

    setError(QString());
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();
    QString error;
    const qint64 id = m_backend->createFilteredDeck(update, &error);
    QApplication::restoreOverrideCursor();
    if (id <= 0) {
        setError(error.isEmpty() ? QStringLiteral("创建筛选牌组失败。")
                                 : QStringLiteral("创建筛选牌组失败：%1").arg(error));
        return;
    }
    m_createdDeckId = id;
    accept();
}
