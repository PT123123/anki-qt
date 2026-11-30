#include "searchbuilder.h"

#include "anki_backend.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {

struct KindSpec
{
    SearchCondition::Kind kind;
    const char *label;
};

const KindSpec kKinds[] = {
    {SearchCondition::Kind::Text, "任意搜索串"},
    {SearchCondition::Kind::Tag, "标签"},
    {SearchCondition::Kind::Deck, "牌组"},
    {SearchCondition::Kind::Notetype, "笔记类型"},
    {SearchCondition::Kind::State, "卡片状态"},
    {SearchCondition::Kind::Flag, "旗标"},
    {SearchCondition::Kind::Rated, "作答记录"},
    {SearchCondition::Kind::Added, "新增于最近 N 天"},
    {SearchCondition::Kind::Edited, "编辑于最近 N 天"},
    {SearchCondition::Kind::Introduced, "引入于最近 N 天"},
    {SearchCondition::Kind::DueOnDay, "到期日在第 N 天"},
    {SearchCondition::Kind::DueInDays, "到期日在未来 N 天内"},
    {SearchCondition::Kind::Field, "字段搜索"},
};

// 输入页顺序必须与 kKinds 的下标一一对应。
enum Page
{
    PageText = 0,
    PageName,
    PageState,
    PageFlag,
    PageDays,
    PageSignedDays,
    PageRated,
    PageField,
    PageCount,
};

const char *const kStateNames[] = {"到期", "新卡", "学习中", "复习", "暂停", "埋藏"};
const char *const kStateValues[] = {"due", "new", "learn", "review", "suspended", "buried"};

const char *const kFlagNames[] = {"无旗标", "任意旗标", "红色", "橙色", "绿色", "蓝色",
                                   "粉色", "青色", "紫色"};

const char *const kRatingNames[] = {"任意评分", "忘记", "困难", "良好", "简单", "重排"};

const char *const kFieldModeNames[] = {"普通", "正则", "忽略组合音标"};

int pageFor(SearchCondition::Kind kind)
{
    switch (kind) {
    case SearchCondition::Kind::Text: return PageText;
    case SearchCondition::Kind::Tag:
    case SearchCondition::Kind::Deck:
    case SearchCondition::Kind::Notetype: return PageName;
    case SearchCondition::Kind::State: return PageState;
    case SearchCondition::Kind::Flag: return PageFlag;
    case SearchCondition::Kind::Rated: return PageRated;
    case SearchCondition::Kind::Added:
    case SearchCondition::Kind::Edited:
    case SearchCondition::Kind::Introduced:
    case SearchCondition::Kind::DueInDays: return PageDays;
    case SearchCondition::Kind::DueOnDay: return PageSignedDays;
    case SearchCondition::Kind::Field: return PageField;
    }
    return PageText;
}

QString cardStateName(int value)
{
    for (int i = 0; i < 6; ++i) {
        if (value == i) {
            return QString::fromUtf8(kStateNames[i]);
        }
    }
    return QStringLiteral("到期");
}

QString flagName(int value)
{
    if (value >= 0 && value < 9) {
        return QString::fromUtf8(kFlagNames[value]);
    }
    return QStringLiteral("任意旗标");
}

QString ratingName(int value)
{
    if (value >= 0 && value < 6) {
        return QString::fromUtf8(kRatingNames[value]);
    }
    return QStringLiteral("任意评分");
}

} // namespace

QJsonObject SearchCondition::toJson() const
{
    QJsonObject node;
    switch (kind) {
    case Kind::Text:
        node.insert(QStringLiteral("kind"), QStringLiteral("text"));
        node.insert(QStringLiteral("text"), text);
        break;
    case Kind::Tag:
        node.insert(QStringLiteral("kind"), QStringLiteral("tag"));
        node.insert(QStringLiteral("name"), text);
        break;
    case Kind::Deck:
        node.insert(QStringLiteral("kind"), QStringLiteral("deck"));
        node.insert(QStringLiteral("name"), text);
        break;
    case Kind::Notetype:
        node.insert(QStringLiteral("kind"), QStringLiteral("notetype"));
        node.insert(QStringLiteral("name"), text);
        break;
    case Kind::State:
        node.insert(QStringLiteral("kind"), QStringLiteral("state"));
        node.insert(QStringLiteral("state"), QString::fromUtf8(kStateValues[qBound(0, number, 5)]));
        break;
    case Kind::Flag:
        node.insert(QStringLiteral("kind"), QStringLiteral("flag"));
        node.insert(QStringLiteral("flag"), number);
        break;
    case Kind::Rated:
        node.insert(QStringLiteral("kind"), QStringLiteral("rated"));
        node.insert(QStringLiteral("days"), number);
        node.insert(QStringLiteral("rating"), secondary.toInt());
        break;
    case Kind::Added:
        node.insert(QStringLiteral("kind"), QStringLiteral("added"));
        node.insert(QStringLiteral("days"), number);
        break;
    case Kind::Edited:
        node.insert(QStringLiteral("kind"), QStringLiteral("edited"));
        node.insert(QStringLiteral("days"), number);
        break;
    case Kind::Introduced:
        node.insert(QStringLiteral("kind"), QStringLiteral("introduced"));
        node.insert(QStringLiteral("days"), number);
        break;
    case Kind::DueOnDay:
        node.insert(QStringLiteral("kind"), QStringLiteral("dueOnDay"));
        node.insert(QStringLiteral("day"), number);
        break;
    case Kind::DueInDays:
        node.insert(QStringLiteral("kind"), QStringLiteral("dueInDays"));
        node.insert(QStringLiteral("days"), number);
        break;
    case Kind::Field:
        node.insert(QStringLiteral("kind"), QStringLiteral("field"));
        node.insert(QStringLiteral("name"), secondary);
        node.insert(QStringLiteral("text"), text);
        node.insert(QStringLiteral("mode"), QString::fromLatin1(
            mode == 1 ? "regex" : (mode == 2 ? "nocombining" : "normal")));
        break;
    }
    return node;
}

QString SearchCondition::describe() const
{
    QString base;
    switch (kind) {
    case Kind::Text: base = QStringLiteral("搜索串 %1").arg(text); break;
    case Kind::Tag: base = QStringLiteral("标签 %1").arg(text); break;
    case Kind::Deck: base = QStringLiteral("牌组 %1").arg(text); break;
    case Kind::Notetype: base = QStringLiteral("笔记类型 %1").arg(text); break;
    case Kind::State: base = QStringLiteral("状态 %1").arg(cardStateName(number)); break;
    case Kind::Flag: base = QStringLiteral("旗标 %1").arg(flagName(number)); break;
    case Kind::Rated:
        base = QStringLiteral("最近 %1 天评分为 %2")
                   .arg(number)
                   .arg(ratingName(secondary.toInt()));
        break;
    case Kind::Added: base = QStringLiteral("最近 %1 天新增").arg(number); break;
    case Kind::Edited: base = QStringLiteral("最近 %1 天编辑").arg(number); break;
    case Kind::Introduced: base = QStringLiteral("最近 %1 天引入").arg(number); break;
    case Kind::DueOnDay:
        base = QStringLiteral("到期日在第 %1 天").arg(number);
        break;
    case Kind::DueInDays: base = QStringLiteral("到期日在未来 %1 天内").arg(number); break;
    case Kind::Field: {
        const char *modeName = mode == 1 ? "正则" : (mode == 2 ? "忽略组合音标" : "普通");
        base = QStringLiteral("字段 %1 %2 %3（%4）")
                   .arg(secondary)
                   .arg(mode == 1 ? "匹配" : "包含")
                   .arg(text)
                   .arg(QString::fromUtf8(modeName));
        break;
    }
    }
    if (negate) {
        base = QStringLiteral("非 ") + base;
    }
    return base;
}

QJsonObject searchTreeFromConditions(const QVector<SearchCondition> &conditions)
{
    if (conditions.isEmpty()) {
        return {};
    }

    // 按「或者」切段：段内是 AND，段之间是 OR。
    QVector<QVector<QJsonObject>> segments;
    QVector<QJsonObject> current;
    for (const SearchCondition &condition : conditions) {
        if (condition.orJoin && !current.isEmpty()) {
            segments.push_back(current);
            current.clear();
        }
        QJsonObject node = condition.toJson();
        if (condition.negate) {
            QJsonObject negated;
            negated.insert(QStringLiteral("kind"), QStringLiteral("negated"));
            negated.insert(QStringLiteral("child"), node);
            node = negated;
        }
        current.push_back(node);
    }
    segments.push_back(current);

    QJsonArray segmentNodes;
    for (const QVector<QJsonObject> &segment : segments) {
        if (segment.size() == 1) {
            segmentNodes.append(segment.first());
            continue;
        }
        QJsonObject group;
        group.insert(QStringLiteral("kind"), QStringLiteral("group"));
        group.insert(QStringLiteral("joiner"), QStringLiteral("and"));
        QJsonArray children;
        for (const QJsonObject &child : segment) {
            children.append(child);
        }
        group.insert(QStringLiteral("children"), children);
        segmentNodes.append(group);
    }

    if (segmentNodes.size() == 1) {
        return segmentNodes.first().toObject();
    }
    QJsonObject root;
    root.insert(QStringLiteral("kind"), QStringLiteral("group"));
    root.insert(QStringLiteral("joiner"), QStringLiteral("or"));
    root.insert(QStringLiteral("children"), segmentNodes);
    return root;
}

SearchBuilderDialog::SearchBuilderDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent), m_backend(backend)
{
    setWindowTitle(QStringLiteral("搜索构造器"));
    setObjectName(QStringLiteral("searchBuilderDialog"));
    resize(760, 520);

    auto *layout = new QVBoxLayout(this);

    auto *body = new QHBoxLayout;
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("searchBuilderList"));
    m_list->setMinimumWidth(280);
    body->addWidget(m_list, 1);

    auto *side = new QVBoxLayout;
    m_kind = new QComboBox(this);
    m_kind->setObjectName(QStringLiteral("searchBuilderKind"));
    for (const KindSpec &spec : kKinds) {
        m_kind->addItem(QString::fromUtf8(spec.label), static_cast<int>(spec.kind));
    }
    side->addWidget(new QLabel(QStringLiteral("条件类型："), this));
    side->addWidget(m_kind);

    m_inputs = new QStackedWidget(this);
    m_inputs->setObjectName(QStringLiteral("searchBuilderInputs"));

    auto *textPage = new QWidget(m_inputs);
    auto *textLayout = new QVBoxLayout(textPage);
    textLayout->setContentsMargins(0, 0, 0, 0);
    m_textInput = new QLineEdit(textPage);
    m_textInput->setObjectName(QStringLiteral("searchBuilderText"));
    m_textInput->setPlaceholderText(QStringLiteral("如 is:due、prop:ivl>21、tag:重要"));
    textLayout->addWidget(m_textInput);
    m_inputs->addWidget(textPage);

    auto *namePage = new QWidget(m_inputs);
    auto *nameLayout = new QVBoxLayout(namePage);
    nameLayout->setContentsMargins(0, 0, 0, 0);
    m_nameInput = new QLineEdit(namePage);
    m_nameInput->setObjectName(QStringLiteral("searchBuilderName"));
    nameLayout->addWidget(m_nameInput);
    m_inputs->addWidget(namePage);

    auto *statePage = new QWidget(m_inputs);
    auto *stateLayout = new QVBoxLayout(statePage);
    stateLayout->setContentsMargins(0, 0, 0, 0);
    m_stateInput = new QComboBox(statePage);
    m_stateInput->setObjectName(QStringLiteral("searchBuilderState"));
    for (int i = 0; i < 6; ++i) {
        m_stateInput->addItem(QString::fromUtf8(kStateNames[i]));
    }
    stateLayout->addWidget(m_stateInput);
    m_inputs->addWidget(statePage);

    auto *flagPage = new QWidget(m_inputs);
    auto *flagLayout = new QVBoxLayout(flagPage);
    flagLayout->setContentsMargins(0, 0, 0, 0);
    m_flagInput = new QComboBox(flagPage);
    m_flagInput->setObjectName(QStringLiteral("searchBuilderFlag"));
    for (int i = 0; i < 9; ++i) {
        m_flagInput->addItem(QString::fromUtf8(kFlagNames[i]));
    }
    flagLayout->addWidget(m_flagInput);
    m_inputs->addWidget(flagPage);

    auto *daysPage = new QWidget(m_inputs);
    auto *daysLayout = new QVBoxLayout(daysPage);
    daysLayout->setContentsMargins(0, 0, 0, 0);
    m_daysInput = new QSpinBox(daysPage);
    m_daysInput->setObjectName(QStringLiteral("searchBuilderDays"));
    m_daysInput->setRange(0, 3650);
    m_daysInput->setValue(7);
    daysLayout->addWidget(m_daysInput);
    m_inputs->addWidget(daysPage);

    auto *signedPage = new QWidget(m_inputs);
    auto *signedLayout = new QVBoxLayout(signedPage);
    signedLayout->setContentsMargins(0, 0, 0, 0);
    m_signedDaysInput = new QSpinBox(signedPage);
    m_signedDaysInput->setObjectName(QStringLiteral("searchBuilderSignedDays"));
    m_signedDaysInput->setRange(-3650, 3650);
    m_signedDaysInput->setValue(0);
    signedLayout->addWidget(m_signedDaysInput);
    m_inputs->addWidget(signedPage);

    auto *ratedPage = new QWidget(m_inputs);
    auto *ratedLayout = new QVBoxLayout(ratedPage);
    ratedLayout->setContentsMargins(0, 0, 0, 0);
    m_ratedDaysInput = new QSpinBox(ratedPage);
    m_ratedDaysInput->setObjectName(QStringLiteral("searchBuilderRatedDays"));
    m_ratedDaysInput->setRange(0, 3650);
    m_ratedDaysInput->setValue(7);
    ratedLayout->addWidget(m_ratedDaysInput);
    m_ratingInput = new QComboBox(ratedPage);
    m_ratingInput->setObjectName(QStringLiteral("searchBuilderRating"));
    for (int i = 0; i < 6; ++i) {
        m_ratingInput->addItem(QString::fromUtf8(kRatingNames[i]));
    }
    ratedLayout->addWidget(m_ratingInput);
    m_inputs->addWidget(ratedPage);

    auto *fieldPage = new QWidget(m_inputs);
    auto *fieldLayout = new QFormLayout(fieldPage);
    m_fieldNameInput = new QLineEdit(fieldPage);
    m_fieldNameInput->setObjectName(QStringLiteral("searchBuilderFieldName"));
    m_fieldNameInput->setPlaceholderText(QStringLiteral("字段名，如 Front"));
    fieldLayout->addRow(QStringLiteral("字段："), m_fieldNameInput);
    m_fieldTextInput = new QLineEdit(fieldPage);
    m_fieldTextInput->setObjectName(QStringLiteral("searchBuilderFieldText"));
    m_fieldTextInput->setPlaceholderText(QStringLiteral("匹配内容"));
    fieldLayout->addRow(QStringLiteral("内容："), m_fieldTextInput);
    m_fieldModeInput = new QComboBox(fieldPage);
    m_fieldModeInput->setObjectName(QStringLiteral("searchBuilderFieldMode"));
    for (int i = 0; i < 3; ++i) {
        m_fieldModeInput->addItem(QString::fromUtf8(kFieldModeNames[i]));
    }
    fieldLayout->addRow(QStringLiteral("方式："), m_fieldModeInput);
    m_inputs->addWidget(fieldPage);

    side->addWidget(m_inputs);

    m_join = new QComboBox(this);
    m_join->setObjectName(QStringLiteral("searchBuilderJoin"));
    m_join->addItem(QStringLiteral("并且"), false);
    m_join->addItem(QStringLiteral("或者"), true);
    side->addWidget(new QLabel(QStringLiteral("与上一条的关系："), this));
    side->addWidget(m_join);

    m_negate = new QCheckBox(QStringLiteral("排除这个条件"), this);
    m_negate->setObjectName(QStringLiteral("searchBuilderNegate"));
    side->addWidget(m_negate);

    m_add = new QPushButton(QStringLiteral("添加条件"), this);
    m_add->setObjectName(QStringLiteral("searchBuilderAdd"));
    side->addWidget(m_add);
    m_remove = new QPushButton(QStringLiteral("删除选中条件"), this);
    m_remove->setObjectName(QStringLiteral("searchBuilderRemove"));
    side->addWidget(m_remove);
    m_clear = new QPushButton(QStringLiteral("清空条件"), this);
    m_clear->setObjectName(QStringLiteral("searchBuilderClear"));
    side->addWidget(m_clear);
    side->addStretch(1);

    body->addLayout(side);
    layout->addLayout(body, 1);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("searchBuilderPreview"));
    m_preview->setWordWrap(true);
    m_preview->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_preview);

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("searchBuilderStatus"));
    layout->addWidget(m_status);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("搜索"));
    buttons->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("searchBuilderRun"));
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_add, &QPushButton::clicked, this, &SearchBuilderDialog::addCondition);
    connect(m_remove, &QPushButton::clicked, this, &SearchBuilderDialog::removeSelected);
    connect(m_clear, &QPushButton::clicked, this, &SearchBuilderDialog::clearConditions);
    connect(m_kind, &QComboBox::currentIndexChanged, this,
            &SearchBuilderDialog::applyKindToInputs);
    applyKindToInputs();
    refreshPreview();
}

void SearchBuilderDialog::applyKindToInputs()
{
    const auto kind = static_cast<SearchCondition::Kind>(m_kind->currentData().toInt());
    m_inputs->setCurrentIndex(pageFor(kind));
}

SearchCondition SearchBuilderDialog::currentCondition() const
{
    SearchCondition condition;
    condition.kind = static_cast<SearchCondition::Kind>(m_kind->currentData().toInt());
    condition.negate = m_negate->isChecked();
    condition.orJoin = m_join->currentData().toBool();

    switch (condition.kind) {
    case SearchCondition::Kind::Text:
        condition.text = m_textInput->text().trimmed();
        break;
    case SearchCondition::Kind::Tag:
    case SearchCondition::Kind::Deck:
    case SearchCondition::Kind::Notetype:
        condition.text = m_nameInput->text().trimmed();
        break;
    case SearchCondition::Kind::State:
        condition.number = m_stateInput->currentIndex();
        break;
    case SearchCondition::Kind::Flag:
        condition.number = m_flagInput->currentIndex();
        break;
    case SearchCondition::Kind::Rated:
        condition.number = m_ratedDaysInput->value();
        condition.secondary = QString::number(m_ratingInput->currentIndex());
        break;
    case SearchCondition::Kind::Added:
    case SearchCondition::Kind::Edited:
    case SearchCondition::Kind::Introduced:
    case SearchCondition::Kind::DueInDays:
        condition.number = m_daysInput->value();
        break;
    case SearchCondition::Kind::DueOnDay:
        condition.number = m_signedDaysInput->value();
        break;
    case SearchCondition::Kind::Field:
        condition.secondary = m_fieldNameInput->text().trimmed();
        condition.text = m_fieldTextInput->text();
        condition.mode = m_fieldModeInput->currentIndex();
        break;
    }
    return condition;
}

void SearchBuilderDialog::addCondition()
{
    const SearchCondition condition = currentCondition();
    if (condition.needsValue()) {
        bool empty = false;
        switch (condition.kind) {
        case SearchCondition::Kind::Text:
        case SearchCondition::Kind::Tag:
        case SearchCondition::Kind::Deck:
        case SearchCondition::Kind::Notetype:
            empty = condition.text.isEmpty();
            break;
        case SearchCondition::Kind::Field:
            empty = condition.secondary.isEmpty() || condition.text.isEmpty();
            break;
        default:
            empty = false;
            break;
        }
        if (empty) {
            QMessageBox::information(this, QStringLiteral("搜索构造器"),
                                     QStringLiteral("这个条件还缺内容。"));
            return;
        }
    }

    m_conditions.push_back(condition);
    rebuildList();
    refreshPreview();
}

void SearchBuilderDialog::removeSelected()
{
    const int row = m_list->currentRow();
    if (row < 0 || row >= m_conditions.size()) {
        return;
    }
    m_conditions.removeAt(row);
    rebuildList();
    refreshPreview();
}

void SearchBuilderDialog::clearConditions()
{
    m_conditions.clear();
    rebuildList();
    refreshPreview();
}

void SearchBuilderDialog::rebuildList()
{
    m_list->clear();
    for (int i = 0; i < m_conditions.size(); ++i) {
        const SearchCondition &condition = m_conditions.at(i);
        const QString prefix = i == 0 ? QString() : (condition.orJoin ? QStringLiteral("或者 ")
                                                                    : QStringLiteral("并且 "));
        m_list->addItem(prefix + condition.describe());
    }
}

void SearchBuilderDialog::refreshPreview()
{
    m_query.clear();
    if (m_conditions.isEmpty()) {
        m_preview->setText(QStringLiteral("搜索串：（还没有条件）"));
        m_status->setText(QString());
        return;
    }
    if (!m_backend) {
        m_preview->setText(QStringLiteral("搜索串：（没有后端，只能看条件）"));
        return;
    }

    const QJsonObject tree = searchTreeFromConditions(m_conditions);
    QString error;
    const QString query = m_backend->buildSearchString(tree, &error);
    if (!error.isEmpty()) {
        m_preview->setText(QStringLiteral("搜索串：生成失败"));
        m_status->setText(error);
        return;
    }
    m_query = query;
    m_preview->setText(QStringLiteral("搜索串：%1").arg(query));
    m_status->setText(QString());
}
