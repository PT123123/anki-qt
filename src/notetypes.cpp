#include "notetypes.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include "anki_backend.h"

namespace {

const char *kindLabel(int kind)
{
    return kind == 1 ? "填空题" : "标准";
}

} // namespace

NotetypeManagerDialog::NotetypeManagerDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent)
    , m_backend(backend)
{
    setWindowTitle(QStringLiteral("笔记类型管理"));
    resize(980, 720);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 16);
    root->setSpacing(14);

    auto *left = new QVBoxLayout;
    auto *listTitle = new QLabel(QStringLiteral("笔记类型"), this);
    left->addWidget(listTitle);
    m_list = new QListWidget(this);
    m_list->setMinimumWidth(210);
    left->addWidget(m_list, 1);

    auto *listButtons = new QHBoxLayout;
    auto *addBasic = new QPushButton(QStringLiteral("新建基础"), this);
    auto *addCloze = new QPushButton(QStringLiteral("新建填空"), this);
    auto *remove = new QPushButton(QStringLiteral("删除"), this);
    listButtons->addWidget(addBasic);
    listButtons->addWidget(addCloze);
    listButtons->addWidget(remove);
    left->addLayout(listButtons);
    auto *restore = new QPushButton(QStringLiteral("恢复标准模板"), this);
    left->addWidget(restore);
    root->addLayout(left);

    auto *right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(10);
    root->addLayout(right, 1);

    auto *split = new QSplitter(Qt::Vertical, this);
    right->addWidget(split, 1);

    auto *top = new QWidget(split);
    auto *form = new QVBoxLayout(top);
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(8);

    auto *nameRow = new QHBoxLayout;
    nameRow->addWidget(new QLabel(QStringLiteral("名称"), top));
    m_name = new QLineEdit(top);
    nameRow->addWidget(m_name, 1);
    m_kind = new QLabel(top);
    nameRow->addWidget(m_kind);
    form->addLayout(nameRow);

    auto *sortRow = new QHBoxLayout;
    sortRow->addWidget(new QLabel(QStringLiteral("排序字段"), top));
    m_sortField = new QComboBox(top);
    sortRow->addWidget(m_sortField, 1);
    auto *addField = new QPushButton(QStringLiteral("添加字段"), top);
    auto *removeField = new QPushButton(QStringLiteral("删除字段"), top);
    auto *moveUp = new QPushButton(QStringLiteral("上移"), top);
    auto *moveDown = new QPushButton(QStringLiteral("下移"), top);
    sortRow->addWidget(addField);
    sortRow->addWidget(removeField);
    sortRow->addWidget(moveUp);
    sortRow->addWidget(moveDown);
    form->addLayout(sortRow);

    form->addWidget(new QLabel(QStringLiteral("字段（双击名称可编辑，顺序即字段序号）"), top));
    m_fields = new QTableWidget(0, 1, top);
    m_fields->setHorizontalHeaderLabels({QStringLiteral("字段名")});
    m_fields->horizontalHeader()->setStretchLastSection(true);
    m_fields->verticalHeader()->setVisible(false);
    form->addWidget(m_fields, 1);
    split->addWidget(top);

    auto *bottom = new QWidget(split);
    auto *templLayout = new QVBoxLayout(bottom);
    templLayout->setContentsMargins(0, 0, 0, 0);
    templLayout->setSpacing(6);

    auto *templRow = new QHBoxLayout;
    templRow->addWidget(new QLabel(QStringLiteral("模板"), bottom));
    templRow->addStretch(1);
    auto *addTemplate = new QPushButton(QStringLiteral("添加模板"), bottom);
    auto *removeTemplate = new QPushButton(QStringLiteral("删除模板"), bottom);
    templRow->addWidget(addTemplate);
    templRow->addWidget(removeTemplate);
    templLayout->addLayout(templRow);

    m_templates = new QTableWidget(0, 1, bottom);
    m_templates->setHorizontalHeaderLabels({QStringLiteral("模板名")});
    m_templates->horizontalHeader()->setStretchLastSection(true);
    m_templates->verticalHeader()->setVisible(false);
    m_templates->setMaximumHeight(120);
    templLayout->addWidget(m_templates);

    auto *templNameRow = new QHBoxLayout;
    templNameRow->addWidget(new QLabel(QStringLiteral("模板名"), bottom));
    m_templateName = new QLineEdit(bottom);
    templNameRow->addWidget(m_templateName, 1);
    templLayout->addLayout(templNameRow);

    auto *formatRow = new QHBoxLayout;
    auto *frontColumn = new QVBoxLayout;
    frontColumn->addWidget(new QLabel(QStringLiteral("正面模板"), bottom));
    m_templateFront = new QPlainTextEdit(bottom);
    frontColumn->addWidget(m_templateFront);
    auto *backColumn = new QVBoxLayout;
    backColumn->addWidget(new QLabel(QStringLiteral("背面模板"), bottom));
    m_templateBack = new QPlainTextEdit(bottom);
    backColumn->addWidget(m_templateBack);
    formatRow->addLayout(frontColumn);
    formatRow->addLayout(backColumn);
    templLayout->addLayout(formatRow, 1);

    templLayout->addWidget(new QLabel(QStringLiteral("样式 CSS"), bottom));
    m_css = new QPlainTextEdit(bottom);
    m_css->setMaximumHeight(120);
    templLayout->addWidget(m_css);
    split->addWidget(bottom);

    auto *footer = new QHBoxLayout;
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    footer->addWidget(m_status, 1);
    auto *closeButton = new QPushButton(QStringLiteral("关闭"), this);
    auto *saveButton = new QPushButton(QStringLiteral("保存"), this);
    saveButton->setDefault(true);
    footer->addWidget(closeButton);
    footer->addWidget(saveButton);
    right->addLayout(footer);

    connect(closeButton, &QPushButton::clicked, this, [this]() {
        if (confirmDiscard()) {
            reject();
        }
    });
    connect(saveButton, &QPushButton::clicked, this, &NotetypeManagerDialog::saveCurrent);
    connect(addBasic, &QPushButton::clicked, this, [this]() { addStock(0); });
    connect(addCloze, &QPushButton::clicked, this, [this]() { addStock(4); });
    connect(remove, &QPushButton::clicked, this, &NotetypeManagerDialog::deleteCurrent);
    connect(restore, &QPushButton::clicked, this, &NotetypeManagerDialog::restoreCurrent);
    connect(addField, &QPushButton::clicked, this, [this]() {
        if (!m_currentId) {
            return;
        }
        NotetypeFieldData field;
        field.ord = static_cast<uint32_t>(m_current.fields.size());
        field.name = QStringLiteral("字段 %1").arg(m_current.fields.size() + 1);
        field.fontName = QStringLiteral("Arial");
        field.fontSize = 20;
        m_current.fields.push_back(field);
        populateFields();
        markDirty();
    });
    connect(removeField, &QPushButton::clicked, this, [this]() {
        const int row = m_fields->currentRow();
        if (row < 0) {
            return;
        }
        if (m_current.fields.size() <= 1) {
            m_status->setText(QStringLiteral("至少保留一个字段。"));
            return;
        }
        m_current.fields.remove(row);
        for (int i = 0; i < m_current.fields.size(); ++i) {
            m_current.fields[i].ord = static_cast<uint32_t>(i);
        }
        populateFields();
        markDirty();
    });
    connect(moveUp, &QPushButton::clicked, this, [this]() {
        const int row = m_fields->currentRow();
        if (row > 0) {
            m_current.fields.swapItemsAt(row, row - 1);
            for (int i = 0; i < m_current.fields.size(); ++i) {
                m_current.fields[i].ord = static_cast<uint32_t>(i);
            }
            populateFields();
            m_fields->setCurrentCell(row - 1, 0);
            markDirty();
        }
    });
    connect(moveDown, &QPushButton::clicked, this, [this]() {
        const int row = m_fields->currentRow();
        if (row >= 0 && row + 1 < m_current.fields.size()) {
            m_current.fields.swapItemsAt(row, row + 1);
            for (int i = 0; i < m_current.fields.size(); ++i) {
                m_current.fields[i].ord = static_cast<uint32_t>(i);
            }
            populateFields();
            m_fields->setCurrentCell(row + 1, 0);
            markDirty();
        }
    });
    connect(addTemplate, &QPushButton::clicked, this, [this]() {
        if (!m_currentId) {
            return;
        }
        flushTemplateEditors();
        NotetypeTemplateData templ;
        templ.ord = static_cast<uint32_t>(m_current.templates.size());
        templ.name = QStringLiteral("模板 %1").arg(m_current.templates.size() + 1);
        const QString first = m_current.fields.isEmpty() ? QStringLiteral("Front")
                                                         : m_current.fields.first().name;
        templ.qFormat = QStringLiteral("{{%1}}").arg(first);
        templ.aFormat = QStringLiteral("{{FrontSide}}\n\n<hr id=answer>\n\n{{%1}}").arg(first);
        m_current.templates.push_back(templ);
        populateTemplates();
        m_templates->setCurrentCell(m_current.templates.size() - 1, 0);
        markDirty();
    });
    connect(removeTemplate, &QPushButton::clicked, this, [this]() {
        const int row = m_templates->currentRow();
        if (row < 0) {
            return;
        }
        if (m_current.templates.size() <= 1) {
            m_status->setText(QStringLiteral("至少保留一个模板。"));
            return;
        }
        flushTemplateEditors();
        m_current.templates.remove(row);
        for (int i = 0; i < m_current.templates.size(); ++i) {
            m_current.templates[i].ord = static_cast<uint32_t>(i);
        }
        m_templateRow = -1;
        populateTemplates();
        markDirty();
    });

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_populating || row < 0) {
            return;
        }
        selectNotetype(m_list->item(row)->data(Qt::UserRole).toLongLong());
    });
    connect(m_name, &QLineEdit::textEdited, this, &NotetypeManagerDialog::markDirty);
    connect(m_templateName, &QLineEdit::textEdited, this, &NotetypeManagerDialog::markDirty);
    connect(m_templateFront, &QPlainTextEdit::textChanged, this, &NotetypeManagerDialog::markDirty);
    connect(m_templateBack, &QPlainTextEdit::textChanged, this, &NotetypeManagerDialog::markDirty);
    connect(m_css, &QPlainTextEdit::textChanged, this, &NotetypeManagerDialog::markDirty);
    connect(m_sortField, &QComboBox::currentIndexChanged, this, [this](int) { markDirty(); });
    connect(m_fields, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (m_populating) {
            return;
        }
        const int row = item->row();
        if (row >= 0 && row < m_current.fields.size()) {
            m_current.fields[row].name = item->text();
            markDirty();
        }
    });
    connect(m_templates, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (m_populating) {
            return;
        }
        const int row = item->row();
        if (row >= 0 && row < m_current.templates.size()) {
            m_current.templates[row].name = item->text();
            if (row == m_templateRow) {
                const QSignalBlocker block(m_templateName);
                m_templateName->setText(item->text());
            }
            markDirty();
        }
    });
    connect(m_templates, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (m_populating) {
            return;
        }
        flushTemplateEditors();
        m_templateRow = row;
        if (row >= 0 && row < m_current.templates.size()) {
            m_populating = true;
            const auto &templ = m_current.templates[row];
            m_templateName->setText(templ.name);
            m_templateFront->setPlainText(templ.qFormat);
            m_templateBack->setPlainText(templ.aFormat);
            m_populating = false;
        }
    });

    refresh();
}

void NotetypeManagerDialog::markDirty()
{
    if (m_populating) {
        return;
    }
    setDirty(true);
}

void NotetypeManagerDialog::setDirty(bool dirty)
{
    m_dirty = dirty;
    if (m_dirty) {
        m_status->setText(QStringLiteral("有未保存的修改。"));
    }
}

bool NotetypeManagerDialog::confirmDiscard()
{
    if (!m_dirty) {
        return true;
    }
    const auto answer = QMessageBox::question(this, QStringLiteral("放弃修改？"),
                                              QStringLiteral("当前笔记类型有未保存的修改，确定放弃吗？"));
    return answer == QMessageBox::Yes;
}

void NotetypeManagerDialog::refresh()
{
    const qint64 keep = m_currentId;
    const auto counts = m_backend->notetypeUseCounts(&m_lastError);
    m_populating = true;
    m_list->clear();
    for (const auto &count : counts) {
        auto *item = new QListWidgetItem(
            QStringLiteral("%1  ·  %2 条").arg(count.name).arg(count.useCount), m_list);
        item->setData(Qt::UserRole, count.id);
        item->setData(Qt::UserRole + 1, count.useCount);
    }
    if (counts.isEmpty()) {
        m_populating = false;
        m_current = {};
        m_currentId = 0;
        m_name->clear();
        m_fields->setRowCount(0);
        m_templates->setRowCount(0);
        m_css->clear();
        m_status->setText(m_lastError.isEmpty() ? QStringLiteral("没有笔记类型。") : m_lastError);
        return;
    }
    int row = 0;
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(Qt::UserRole).toLongLong() == keep) {
            row = i;
            break;
        }
    }
    m_list->setCurrentRow(row);
    loadCurrent(row < m_list->count() ? m_list->item(row)->data(Qt::UserRole).toLongLong() : 0);
}

void NotetypeManagerDialog::selectNotetype(qint64 id)
{
    if (id == m_currentId) {
        return;
    }
    if (!confirmDiscard()) {
        // put the selection back without re-entering loadCurrent
        m_populating = true;
        for (int i = 0; i < m_list->count(); ++i) {
            if (m_list->item(i)->data(Qt::UserRole).toLongLong() == m_currentId) {
                m_list->setCurrentRow(i);
                break;
            }
        }
        m_populating = false;
        return;
    }
    loadCurrent(id);
}

void NotetypeManagerDialog::loadCurrent(qint64 id)
{
    m_currentId = id;
    m_current = m_backend->notetype(id, &m_lastError);
    if (!m_lastError.isEmpty()) {
        m_status->setText(m_lastError);
    } else if (m_current.fields.isEmpty() || m_current.templates.isEmpty()) {
        m_status->setText(QStringLiteral("后端返回的笔记类型不完整。"));
    } else {
        m_status->setText(QString());
    }
    m_populating = true;
    m_name->setText(m_current.name);
    m_kind->setText(QString::fromUtf8(kindLabel(m_current.kind)));
    m_css->setPlainText(m_current.css);
    populateFields();
    populateTemplates();
    m_populating = false;
    setDirty(false);
}

void NotetypeManagerDialog::populateFields()
{
    m_populating = true;
    m_fields->setRowCount(static_cast<int>(m_current.fields.size()));
    for (int i = 0; i < m_current.fields.size(); ++i) {
        auto *item = new QTableWidgetItem(m_current.fields[i].name);
        m_fields->setItem(i, 0, item);
    }
    const QSignalBlocker block(m_sortField);
    m_sortField->clear();
    for (const auto &field : m_current.fields) {
        m_sortField->addItem(field.name);
    }
    m_sortField->setCurrentIndex(m_current.sortFieldIdx < m_current.fields.size()
                                     ? static_cast<int>(m_current.sortFieldIdx)
                                     : 0);
    m_populating = false;
}

void NotetypeManagerDialog::populateTemplates()
{
    m_populating = true;
    m_templates->setRowCount(static_cast<int>(m_current.templates.size()));
    for (int i = 0; i < m_current.templates.size(); ++i) {
        auto *item = new QTableWidgetItem(m_current.templates[i].name);
        m_templates->setItem(i, 0, item);
    }
    if (m_current.templates.isEmpty()) {
        m_templateRow = -1;
        m_templateName->clear();
        m_templateFront->clear();
        m_templateBack->clear();
    } else {
        const int row = m_templates->currentRow() >= 0 ? m_templates->currentRow() : 0;
        m_templates->setCurrentCell(row, 0);
        m_templateRow = row;
        const auto &templ = m_current.templates[row];
        m_templateName->setText(templ.name);
        m_templateFront->setPlainText(templ.qFormat);
        m_templateBack->setPlainText(templ.aFormat);
    }
    m_populating = false;
}

void NotetypeManagerDialog::flushTemplateEditors()
{
    if (m_templateRow < 0 || m_templateRow >= m_current.templates.size()) {
        return;
    }
    auto &templ = m_current.templates[m_templateRow];
    templ.name = m_templateName->text();
    templ.qFormat = m_templateFront->toPlainText();
    templ.aFormat = m_templateBack->toPlainText();
    if (auto *item = m_templates->item(m_templateRow, 0)) {
        if (item->text() != templ.name) {
            const QSignalBlocker block(m_templates);
            item->setText(templ.name);
        }
    }
}

void NotetypeManagerDialog::saveCurrent()
{
    if (!m_currentId) {
        return;
    }
    flushTemplateEditors();
    m_current.name = m_name->text();
    m_current.sortFieldIdx = static_cast<uint32_t>(m_sortField->currentIndex());
    m_current.css = m_css->toPlainText();
    for (int i = 0; i < m_current.fields.size() && i < m_fields->rowCount(); ++i) {
        if (auto *item = m_fields->item(i, 0)) {
            m_current.fields[i].name = item->text();
        }
    }
    if (!m_backend->updateNotetype(m_current, &m_lastError)) {
        m_status->setText(m_lastError);
        QMessageBox::warning(this, QStringLiteral("保存失败"), m_lastError);
        return;
    }
    m_status->setText(QStringLiteral("已保存。"));
    setDirty(false);
    refresh();
}

void NotetypeManagerDialog::addStock(int kind)
{
    if (!confirmDiscard()) {
        return;
    }
    const qint64 id = m_backend->addStockNotetype(kind, &m_lastError);
    if (id < 0) {
        m_status->setText(m_lastError);
        QMessageBox::warning(this, QStringLiteral("新建失败"), m_lastError);
        return;
    }
    m_currentId = id;
    setDirty(false);
    refresh();
}

void NotetypeManagerDialog::deleteCurrent()
{
    if (!m_currentId) {
        return;
    }
    if (!confirmDiscard()) {
        return;
    }
    uint32_t useCount = 0;
    for (int i = 0; i < m_list->count(); ++i) {
        auto *item = m_list->item(i);
        if (item->data(Qt::UserRole).toLongLong() == m_currentId) {
            useCount = item->data(Qt::UserRole + 1).toUInt();
            break;
        }
    }
    QString question = QStringLiteral("确定删除笔记类型「%1」吗？").arg(m_current.name);
    if (useCount > 0) {
        question += QStringLiteral("\n它还有 %1 条笔记，笔记与卡片会被一起删除。").arg(useCount);
    }
    const auto answer = QMessageBox::warning(this, QStringLiteral("删除笔记类型"), question,
                                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        return;
    }
    if (!m_backend->removeNotetype(m_currentId, &m_lastError)) {
        m_status->setText(m_lastError);
        QMessageBox::warning(this, QStringLiteral("删除失败"), m_lastError);
        return;
    }
    m_currentId = 0;
    m_current = {};
    setDirty(false);
    refresh();
}

void NotetypeManagerDialog::restoreCurrent()
{
    if (!m_currentId) {
        return;
    }
    if (!confirmDiscard()) {
        return;
    }
    const auto answer = QMessageBox::question(this, QStringLiteral("恢复标准模板"),
                                              QStringLiteral("把「%1」的字段、模板和样式恢复为 Anki 内置版本？")
                                                  .arg(m_current.name));
    if (answer != QMessageBox::Yes) {
        return;
    }
    if (!m_backend->restoreNotetypeToStock(m_currentId, -1, &m_lastError)) {
        m_status->setText(m_lastError);
        QMessageBox::warning(this, QStringLiteral("恢复失败"), m_lastError);
        return;
    }
    setDirty(false);
    loadCurrent(m_currentId);
}
