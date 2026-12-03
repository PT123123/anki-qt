#include "browser.h"

#include "addons.h"
#include "anki_backend.h"
#include "settings.h"
#include "audio_player.h"
#include "card_host.h"
#include "cardinfo.h"
#include "cardlink.h"
#include "imageocclusion.h"
#include "notelink.h"
#include "savedsearch.h"
#include "searchbuilder.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QVBoxLayout>

#include <functional>
#include <utility>

namespace {

// Default card columns (BrowserDefaults.CARD_COLUMNS in the official pylib);
// the table headers mirror them in the UI language.
const char *const kDefaultColumns[] = {"noteFld", "template", "cardDue", "deck"};
const char *const kColumnNames[] = {"排序字段", "模板", "到期", "牌组"};

// B27 · optional advanced columns. Backend keys come from
// rslib/src/browser_table.rs, so no Rust or codec change is needed.
struct ColumnSpec
{
    const char *key;
    const char *name;
};
const ColumnSpec kAdvancedColumns[] = {
    {"cardReps", "复习次数"}, {"cardLapses", "遗忘次数"},
    {"cardIvl", "当前间隔"}, {"noteTags", "标签"},
};

QStringList activeColumnKeys()
{
    QStringList keys;
    for (const char *key : kDefaultColumns) keys.push_back(QString::fromUtf8(key));
    if (SettingsDialog::advancedBrowserColumns()) {
        for (const ColumnSpec &spec : kAdvancedColumns) {
            keys.push_back(QString::fromUtf8(spec.key));
        }
    }
    return keys;
}

QStringList activeColumnNames()
{
    QStringList names;
    for (const char *name : kColumnNames) names.push_back(QString::fromUtf8(name));
    if (SettingsDialog::advancedBrowserColumns()) {
        for (const ColumnSpec &spec : kAdvancedColumns) {
            names.push_back(QString::fromUtf8(spec.name));
        }
    }
    return names;
}

constexpr int kMaxRows = 300;

QColor rowTintColor(int color)
{
    switch (color) {
    case 1: return QColor(0xFF, 0xE0, 0x82); // marked
    case 2: return QColor(0xBD, 0xBD, 0xBD); // suspended
    case 3: return QColor(0xEF, 0x9A, 0x9A); // flag red
    case 4: return QColor(0xFF, 0xCC, 0x80); // flag orange
    case 5: return QColor(0xA5, 0xD6, 0xA7); // flag green
    case 6: return QColor(0x90, 0xCA, 0xF9); // flag blue
    case 7: return QColor(0xF4, 0x8F, 0xB1); // flag pink
    case 8: return QColor(0x80, 0xDE, 0xEA); // flag turquoise
    case 9: return QColor(0xCE, 0x93, 0xD8); // flag purple
    case 10: return QColor(0xB3, 0x9D, 0xDB); // buried
    default: return {};
    }
}

// B20 · Find & Replace across the notes behind a set of cards. Preview first,
// then one undoable update_notes call for the changed notes only.
class FindReplaceDialog : public QDialog
{
    Q_OBJECT
public:
    FindReplaceDialog(AnkiBackend *backend, const QVector<qint64> &cardIds, QWidget *parent)
        : QDialog(parent), m_backend(backend)
    {
        setWindowTitle(QStringLiteral("查找替换"));
        QString error;
        QSet<qint64> seen;
        for (qint64 cardId : cardIds) {
            const CardFullData full = m_backend->cardFull(cardId, &error);
            if (!error.isEmpty() || full.noteId <= 0 || seen.contains(full.noteId)) {
                continue;
            }
            seen.insert(full.noteId);
            const NoteData note = m_backend->note(full.noteId, &error);
            if (!error.isEmpty()) {
                break;
            }
            m_notes.push_back(note);
        }

        auto *layout = new QVBoxLayout(this);
        auto *scope = new QLabel(QStringLiteral("作用范围：%1 张卡片对应的 %2 条笔记（全部字段）")
                                     .arg(cardIds.size()).arg(m_notes.size()), this);
        layout->addWidget(scope);
        m_find = new QLineEdit(this);
        m_find->setObjectName(QStringLiteral("frFind"));
        m_find->setPlaceholderText(QStringLiteral("查找内容"));
        layout->addWidget(m_find);
        m_replace = new QLineEdit(this);
        m_replace->setObjectName(QStringLiteral("frReplace"));
        m_replace->setPlaceholderText(QStringLiteral("替换为（可为空）"));
        layout->addWidget(m_replace);
        auto *options = new QHBoxLayout;
        m_case = new QCheckBox(QStringLiteral("区分大小写"), this);
        m_case->setObjectName(QStringLiteral("frCase"));
        m_regex = new QCheckBox(QStringLiteral("正则表达式"), this);
        m_regex->setObjectName(QStringLiteral("frRegex"));
        options->addWidget(m_case);
        options->addWidget(m_regex);
        options->addStretch(1);
        layout->addLayout(options);
        m_status = new QLabel(QStringLiteral("输入后先预览，再替换。替换可撤销。"), this);
        m_status->setObjectName(QStringLiteral("frStatus"));
        m_status->setWordWrap(true);
        layout->addWidget(m_status);
        auto *buttons = new QHBoxLayout;
        auto *preview = new QPushButton(QStringLiteral("预览"), this);
        preview->setObjectName(QStringLiteral("frPreviewBtn"));
        m_apply = new QPushButton(QStringLiteral("替换"), this);
        m_apply->setObjectName(QStringLiteral("frApply"));
        m_apply->setEnabled(false);
        auto *close = new QPushButton(QStringLiteral("关闭"), this);
        buttons->addStretch(1);
        buttons->addWidget(preview);
        buttons->addWidget(m_apply);
        buttons->addWidget(close);
        layout->addLayout(buttons);

        connect(preview, &QPushButton::clicked, this, &FindReplaceDialog::preview);
        connect(m_apply, &QPushButton::clicked, this, &FindReplaceDialog::apply);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        connect(m_find, &QLineEdit::returnPressed, this, &FindReplaceDialog::preview);
    }

signals:
    void applied();

private:
    void preview()
    {
        addons::ReplaceQuery query;
        query.find = m_find->text();
        query.replace = m_replace->text();
        query.caseSensitive = m_case->isChecked();
        query.regex = m_regex->isChecked();
        m_pending.clear();
        m_apply->setEnabled(false);
        if (query.find.isEmpty()) {
            m_status->setText(QStringLiteral("查找内容为空。"));
            return;
        }
        if (query.regex && !QRegularExpression(query.find).isValid()) {
            m_status->setText(QStringLiteral("正则表达式无效，未做任何改动。"));
            return;
        }
        int total = 0;
        for (NoteData note : std::as_const(m_notes)) {
            int noteCount = 0;
            for (int i = 0; i < note.fields.size(); ++i) {
                const addons::ReplaceResult result = addons::replaceInText(note.fields.at(i), query);
                note.fields[i] = result.text;
                noteCount += result.count;
            }
            if (noteCount > 0) {
                m_pending.push_back(note);
                total += noteCount;
            }
        }
        m_status->setText(total > 0
            ? QStringLiteral("将修改 %1 条笔记，共 %2 处。").arg(m_pending.size()).arg(total)
            : QStringLiteral("没有匹配，未做任何改动。"));
        m_apply->setEnabled(total > 0);
    }

    void apply()
    {
        QString error;
        if (!m_backend->updateNotes(m_pending, &error)) {
            m_status->setText(error.isEmpty() ? QStringLiteral("替换失败") : error);
            return;
        }
        emit applied();
        accept();
    }

    AnkiBackend *m_backend;
    QVector<NoteData> m_notes;
    QVector<NoteData> m_pending;
    QLineEdit *m_find = nullptr;
    QLineEdit *m_replace = nullptr;
    QCheckBox *m_case = nullptr;
    QCheckBox *m_regex = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_apply = nullptr;
};

// B50 · 原生标签查找替换（tags.find_and_replace_tag, 45/9）。Anki 把替换词
// 当标签名处理，所以替换词里不能有空格；留空表示删除命中的标签。返回的是
// 「标签发生变化的笔记数」，与 rslib 的实现一致。
class TagFindReplaceDialog : public QDialog
{
    Q_OBJECT
public:
    TagFindReplaceDialog(AnkiBackend *backend, const QVector<qint64> &noteIds, QWidget *parent)
        : QDialog(parent), m_backend(backend), m_noteIds(noteIds)
    {
        setWindowTitle(QStringLiteral("查找替换标签"));
        setObjectName(QStringLiteral("tagFindReplace"));
        auto *layout = new QVBoxLayout(this);
        auto *scope = new QLabel(
            QStringLiteral("作用范围：%1 条笔记的标签").arg(m_noteIds.size()), this);
        scope->setWordWrap(true);
        layout->addWidget(scope);

        m_find = new QLineEdit(this);
        m_find->setObjectName(QStringLiteral("tagFrFind"));
        m_find->setPlaceholderText(QStringLiteral("要查找的标签文本"));
        layout->addWidget(m_find);
        m_replace = new QLineEdit(this);
        m_replace->setObjectName(QStringLiteral("tagFrReplace"));
        m_replace->setPlaceholderText(QStringLiteral("替换为（留空 = 删除标签）"));
        layout->addWidget(m_replace);

        auto *options = new QHBoxLayout;
        m_case = new QCheckBox(QStringLiteral("区分大小写"), this);
        m_case->setObjectName(QStringLiteral("tagFrCase"));
        m_regex = new QCheckBox(QStringLiteral("正则表达式"), this);
        m_regex->setObjectName(QStringLiteral("tagFrRegex"));
        options->addWidget(m_case);
        options->addWidget(m_regex);
        options->addStretch(1);
        layout->addLayout(options);

        m_status = new QLabel(QStringLiteral("替换词按标签名处理，不能包含空格。替换可撤销。"), this);
        m_status->setObjectName(QStringLiteral("tagFrStatus"));
        m_status->setWordWrap(true);
        layout->addWidget(m_status);

        auto *buttons = new QHBoxLayout;
        m_apply = new QPushButton(QStringLiteral("替换"), this);
        m_apply->setObjectName(QStringLiteral("tagFrApply"));
        auto *close = new QPushButton(QStringLiteral("关闭"), this);
        buttons->addStretch(1);
        buttons->addWidget(m_apply);
        buttons->addWidget(close);
        layout->addLayout(buttons);

        connect(m_apply, &QPushButton::clicked, this, &TagFindReplaceDialog::apply);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        connect(m_find, &QLineEdit::returnPressed, this, &TagFindReplaceDialog::apply);
    }

signals:
    void applied();

private:
    void apply()
    {
        const QString search = m_find->text();
        if (search.isEmpty()) {
            m_status->setText(QStringLiteral("查找内容为空。"));
            return;
        }
        if (m_replace->text().contains(QLatin1Char(' '))
            || m_replace->text().contains(QLatin1Char('\t'))
            || m_replace->text().contains(QLatin1Char('\n'))) {
            m_status->setText(QStringLiteral("替换词不能包含空格或换行。"));
            return;
        }
        if (m_regex->isChecked() && !QRegularExpression(search).isValid()) {
            m_status->setText(QStringLiteral("正则表达式无效，未做任何改动。"));
            return;
        }

        QString error;
        const qint64 changed = m_backend->findAndReplaceTags(
            m_noteIds, search, m_replace->text(), m_regex->isChecked(), m_case->isChecked(),
            &error);
        if (changed < 0) {
            m_status->setText(error.isEmpty() ? QStringLiteral("替换失败") : error);
            return;
        }
        emit applied();
        accept();
    }

    AnkiBackend *m_backend;
    QVector<qint64> m_noteIds;
    QLineEdit *m_find = nullptr;
    QLineEdit *m_replace = nullptr;
    QCheckBox *m_case = nullptr;
    QCheckBox *m_regex = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_apply = nullptr;
};

// B30 · 给当前搜索起个名字并存进集合。名字重了由调用方先问一句，
// 官方客户端也是这个规矩（直接覆盖会让用户丢搜索）。
class SaveSearchDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SaveSearchDialog(QWidget *parent)
        : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("保存搜索"));
        setObjectName(QStringLiteral("saveSearchDialog"));
        auto *layout = new QVBoxLayout(this);
        auto *label = new QLabel(QStringLiteral("给这组搜索起个名字："), this);
        layout->addWidget(label);
        m_name = new QLineEdit(this);
        m_name->setObjectName(QStringLiteral("saveSearchName"));
        m_name->setPlaceholderText(QStringLiteral("搜索名称"));
        layout->addWidget(m_name);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(m_name, &QLineEdit::returnPressed, this, &QDialog::accept);
    }

    QString name() const { return m_name->text().trimmed(); }

private:
    QLineEdit *m_name = nullptr;
};

} // namespace

BrowserView::BrowserView(AnkiBackend *backend, QWidget *parent)
    : QWidget(parent), m_backend(backend)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *top = new QWidget(this);
    auto *topLayout = new QHBoxLayout(top);
    topLayout->setContentsMargins(6, 6, 6, 6);
    m_back = new QPushButton(QStringLiteral("返回"), top);
    m_search = new QLineEdit(top);
    m_search->setPlaceholderText(QStringLiteral("搜索词，如 deck:* 或字段文本"));
    m_searchButton = new QPushButton(QStringLiteral("搜索"), top);
    m_replace = new QPushButton(QStringLiteral("查找替换…"), top);
    m_replace->setObjectName(QStringLiteral("browserReplace"));

    // B31 · 搜索构造器：挑条件 → rslib 生成搜索串 → 直接搜。
    m_builder = new QPushButton(QStringLiteral("搜索构造器…"), top);
    m_builder->setObjectName(QStringLiteral("browserSearchBuilder"));
    m_builder->setToolTip(QStringLiteral(
        "按条件拼搜索（状态、旗标、评分、字段…），搜索串由 Anki 自己的引擎生成。"));

    // B30 · 已保存搜索（存集合里，与官方客户端互通）+ 最近搜索（只存本机）。
    m_savedStore = new SavedSearchStore(backend);
    m_history = new SearchHistory();
    m_savedMenu = new QMenu(top);
    m_savedButton = new QToolButton(top);
    m_savedButton->setObjectName(QStringLiteral("browserSavedSearches"));
    m_savedButton->setText(QStringLiteral("已保存搜索"));
    m_savedButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_savedButton->setPopupMode(QToolButton::InstantPopup);
    m_savedButton->setMenu(m_savedMenu);
    m_savedButton->setToolTip(QStringLiteral(
        "保存的搜索存在集合里，用的是官方 Anki 的 savedFilters 键，桌面版和安卓版看到的是同一批。"));
    m_historyMenu = new QMenu(top);
    m_historyButton = new QToolButton(top);
    m_historyButton->setObjectName(QStringLiteral("browserSearchHistory"));
    m_historyButton->setText(QStringLiteral("最近搜索"));
    m_historyButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_historyButton->setPopupMode(QToolButton::InstantPopup);
    m_historyButton->setMenu(m_historyMenu);
    m_historyButton->setToolTip(QStringLiteral("最近用过的搜索，只存在本机，最多 30 条。"));

    // B44 · Bulk actions: ExtendedSelection turns the table into a work queue.
    m_bulk = new QToolButton(top);
    m_bulk->setObjectName(QStringLiteral("browserBulkActions"));
    m_bulk->setText(QStringLiteral("批量操作"));
    m_bulk->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_bulk->setPopupMode(QToolButton::InstantPopup);
    auto *bulkMenu = new QMenu(m_bulk);
    m_bulk->setMenu(bulkMenu);
    m_bulk->setToolTip(QStringLiteral("选中多行后批量暂停/恢复/埋藏、加移标签或删除笔记"));
    auto addBulkAction = [bulkMenu](const QString &text, QObject *receiver, const std::function<void()> &fn) {
        auto *action = bulkMenu->addAction(text);
        QObject::connect(action, &QAction::triggered, receiver, fn);
    };
    addBulkAction(QStringLiteral("暂停选中"), this, [this]() {
        const QVector<qint64> ids = selectedCardIds();
        if (ids.isEmpty()) {
            return;
        }
        QString error;
        if (!m_backend->suspendCards(ids, &error)) {
            QMessageBox::warning(this, QStringLiteral("批量操作"), error);
            return;
        }
        runSearch();
    });
    addBulkAction(QStringLiteral("恢复选中"), this, [this]() {
        const QVector<qint64> ids = selectedCardIds();
        if (ids.isEmpty()) {
            return;
        }
        QString error;
        if (!m_backend->unsuspendCards(ids, &error)) {
            QMessageBox::warning(this, QStringLiteral("批量操作"), error);
            return;
        }
        runSearch();
    });
    addBulkAction(QStringLiteral("埋藏选中"), this, [this]() {
        const QVector<qint64> ids = selectedCardIds();
        if (ids.isEmpty()) {
            return;
        }
        QString error;
        if (!m_backend->buryCards(ids, &error)) {
            QMessageBox::warning(this, QStringLiteral("批量操作"), error);
            return;
        }
        runSearch();
    });
    auto *flagMenu = bulkMenu->addMenu(QStringLiteral("设置旗帜"));
    flagMenu->setObjectName(QStringLiteral("bulkFlagMenu"));
    auto addFlagAction = [this, flagMenu](const QString &text, uint32_t flag) {
        QAction *action = flagMenu->addAction(text);
        action->setObjectName(QStringLiteral("bulkFlag%1").arg(flag));
        connect(action, &QAction::triggered, this, [this, flag]() { bulkSetFlag(flag); });
    };
    addFlagAction(QStringLiteral("无旗帜"), 0);
    for (uint32_t flag = 1; flag <= 7; ++flag) {
        addFlagAction(QStringLiteral("旗帜 %1").arg(flag), flag);
    }
    QAction *dueAction = bulkMenu->addAction(QStringLiteral("设置到期…"));
    dueAction->setObjectName(QStringLiteral("bulkSetDue"));
    connect(dueAction, &QAction::triggered, this, &BrowserView::bulkSetDue);
    QAction *forgetAction = bulkMenu->addAction(QStringLiteral("忘记（重排为新卡）"));
    forgetAction->setObjectName(QStringLiteral("bulkForget"));
    connect(forgetAction, &QAction::triggered, this, &BrowserView::bulkForget);
    QAction *moveAction = bulkMenu->addAction(QStringLiteral("移动到牌组…"));
    moveAction->setObjectName(QStringLiteral("bulkMoveToDeck"));
    connect(moveAction, &QAction::triggered, this, &BrowserView::bulkMoveToDeck);
    QAction *repositionAction = bulkMenu->addAction(QStringLiteral("重新定位新卡…"));
    repositionAction->setObjectName(QStringLiteral("bulkReposition"));
    connect(repositionAction, &QAction::triggered, this, &BrowserView::bulkReposition);
    auto *gradeMenu = bulkMenu->addMenu(QStringLiteral("立即评分"));
    gradeMenu->setObjectName(QStringLiteral("bulkGradeMenu"));
    struct GradeEntry
    {
        const char *text;
        int rating;
        const char *objectName;
    };
    const GradeEntry grades[] = {
        {"重来 (1)", 1, "bulkGrade1"},
        {"困难 (2)", 2, "bulkGrade2"},
        {"良好 (3)", 3, "bulkGrade3"},
        {"简单 (4)", 4, "bulkGrade4"},
    };
    for (const auto &grade : grades) {
        QAction *action = gradeMenu->addAction(QString::fromUtf8(grade.text));
        action->setObjectName(QString::fromLatin1(grade.objectName));
        const int rating = grade.rating;
        connect(action, &QAction::triggered, this, [this, rating]() { bulkGradeNow(rating); });
    }
    QAction *notetypeAction = bulkMenu->addAction(QStringLiteral("更改笔记类型…"));
    notetypeAction->setObjectName(QStringLiteral("bulkChangeNotetype"));
    connect(notetypeAction, &QAction::triggered, this, &BrowserView::bulkChangeNotetype);
    // B64 · 编辑已有图像遮挡：37/1 读回图片与形状，对话框保存走 37/5。
    QAction *editIoAction = bulkMenu->addAction(QStringLiteral("编辑图像遮挡…"));
    editIoAction->setObjectName(QStringLiteral("bulkEditImageOcclusion"));
    editIoAction->setToolTip(QStringLiteral("选中一条图像遮挡笔记，重新绘制遮挡或修改标题/标签"));
    connect(editIoAction, &QAction::triggered, this, &BrowserView::editImageOcclusion);
    addBulkAction(QStringLiteral("加标签…"), this, [this]() { bulkTag(true); });
    addBulkAction(QStringLiteral("移出标签…"), this, [this]() { bulkTag(false); });
    addBulkAction(QStringLiteral("删除选中笔记"), this, [this]() {
        const QVector<qint64> noteIds = selectedNoteIds();
        if (noteIds.isEmpty()) {
            return;
        }
        if (QMessageBox::question(this, QStringLiteral("批量删除"),
                                  QStringLiteral("删除选中的 %1 条笔记及其卡片？").arg(noteIds.size()))
            != QMessageBox::Yes) {
            return;
        }
        QString error;
        if (!m_backend->removeNotes(noteIds, &error)) {
            QMessageBox::warning(this, QStringLiteral("批量操作"), error);
        }
        runSearch();
    });

    // B45 · CSV 导入导出：元数据由后端嗅探，原样回传，shell 不复制字段映射。
    auto *csvButton = new QToolButton(top);
    csvButton->setObjectName(QStringLiteral("browserCsvActions"));
    csvButton->setText(QStringLiteral("CSV"));
    csvButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    csvButton->setPopupMode(QToolButton::InstantPopup);
    auto *csvMenu = new QMenu(csvButton);
    csvButton->setMenu(csvMenu);
    csvButton->setToolTip(QStringLiteral("导入/导出 CSV；导出覆盖整个集合"));
    csvMenu->addAction(QStringLiteral("导入 CSV…"), this, [this]() { importCsvFile(); });
    csvMenu->addAction(QStringLiteral("导出笔记 CSV…"), this, [this]() { exportNoteCsvFile(); });
    csvMenu->addAction(QStringLiteral("导出卡片 CSV…"), this, [this]() { exportCardCsvFile(); });
    QAction *jsonImport = csvMenu->addAction(QStringLiteral("导入 JSON…"), this,
                                             [this]() { importJsonFile(); });
    jsonImport->setObjectName(QStringLiteral("browserImportJson"));

    // B47 · 集合维护：媒体检查/回收站、数据库检查、空卡片、备份。
    auto *maintenanceButton = new QToolButton(top);
    maintenanceButton->setObjectName(QStringLiteral("browserMaintenance"));
    maintenanceButton->setText(QStringLiteral("维护"));
    maintenanceButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    maintenanceButton->setPopupMode(QToolButton::InstantPopup);
    auto *maintenanceMenu = new QMenu(maintenanceButton);
    maintenanceButton->setMenu(maintenanceMenu);
    maintenanceButton->setToolTip(QStringLiteral("检查媒体/数据库、清理空卡片、创建备份"));
    maintenanceMenu->addAction(QStringLiteral("检查媒体…"), this, &BrowserView::checkMedia);
    maintenanceMenu->addAction(QStringLiteral("清空媒体回收站"), this, &BrowserView::emptyMediaTrash);
    maintenanceMenu->addAction(QStringLiteral("还原媒体回收站"), this, &BrowserView::restoreMediaTrash);
    maintenanceMenu->addSeparator();
    maintenanceMenu->addAction(QStringLiteral("检查数据库…"), this, &BrowserView::checkDatabase);
    maintenanceMenu->addAction(QStringLiteral("查找并删除空卡片…"), this, &BrowserView::findEmptyCards);
    maintenanceMenu->addSeparator();
    maintenanceMenu->addAction(QStringLiteral("立即备份…"), this, &BrowserView::createCollectionBackup);
    maintenanceMenu->addAction(QStringLiteral("打开媒体文件夹"), this, &BrowserView::openMediaFolder);
    maintenanceMenu->addSeparator();
    maintenanceMenu->addAction(QStringLiteral("清理未使用标签"), this, &BrowserView::clearUnusedTags);
    maintenanceMenu->addAction(QStringLiteral("重命名标签前缀…"), this, &BrowserView::renameTagPrefix);
    maintenanceMenu->addAction(QStringLiteral("移动标签到新父标签…"), this, &BrowserView::reparentTag);
    maintenanceMenu->addAction(QStringLiteral("查找替换标签…"), this, &BrowserView::findReplaceTags);
    maintenanceMenu->addAction(QStringLiteral("查看标签树…"), this, &BrowserView::showTagTree);

    m_status = new QLabel(top);
    topLayout->addWidget(m_back);
    topLayout->addWidget(m_search, 1);
    topLayout->addWidget(m_searchButton);
    topLayout->addWidget(m_savedButton);
    topLayout->addWidget(m_historyButton);
    topLayout->addWidget(m_bulk);
    auto *linksButton = new QPushButton(QStringLiteral("双链关系…"), top);
    linksButton->setObjectName(QStringLiteral("browserNoteLinks"));
    linksButton->setToolTip(QStringLiteral("查看选中笔记（或当前预览卡片）的出链与回链"));
    connect(linksButton, &QPushButton::clicked, this, &BrowserView::openSelectedNoteLinks);
    topLayout->addWidget(linksButton);
    topLayout->addWidget(csvButton);
    topLayout->addWidget(maintenanceButton);
    topLayout->addWidget(m_builder);
    topLayout->addWidget(m_replace);
    topLayout->addWidget(m_status);
    layout->addWidget(top);

    m_table = new QTableWidget(this);
    const QStringList headers = activeColumnNames();
    m_table->setColumnCount(headers.size());
    m_table->setHorizontalHeaderLabels(headers);
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setShowGrid(false);
    connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int) {
        Q_UNUSED(row)
        onRowSelected();
    });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        Q_UNUSED(row)
        showPreview(!m_showingAnswer);
    });

    m_audio = new AudioPlayer(this);
    m_audio->setBackend(backend);

    m_card = new CardHost(this);
    connect(m_card, &CardHost::webMessageReceived, this, [this](const QString &json) {
        bool answerSide = false;
        int index = -1;
        if (decodeCardAudioMessage(json, &answerSide, &index)) {
            const ExtractedAvTags &face = answerSide ? m_answerAv : m_questionAv;
            if (index >= 0 && index < face.tags.size()) {
                m_audio->playTag(face.tags.at(index));
            }
            return;
        }
        qint64 cardId = 0;
        if (decodeCardLinkMessage(json, &cardId)) {
            CardInfoDialog dialog(m_backend, cardId, this);
            dialog.exec();
            return;
        }
        QString title;
        if (decodeNoteLinkMessage(json, &title)) {
            QString error;
            const qint64 noteId = noteIdByTitle(m_backend, title, &error);
            if (!error.isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("双链关系"), error);
                return;
            }
            if (noteId <= 0) {
                QMessageBox::information(this, QStringLiteral("双链关系"),
                                         QStringLiteral("没有找到首字段为「%1」的笔记。").arg(title));
                return;
            }
            NoteLinkDialog dialog(m_backend, noteId, this);
            dialog.exec();
        }
    });
    m_flip = new QPushButton(QStringLiteral("显示答案"), this);
    m_flip->setVisible(false);
    connect(m_flip, &QPushButton::clicked, this, [this]() { showPreview(!m_showingAnswer); });
    m_info = new QPushButton(QStringLiteral("卡片信息…"), this);
    m_info->setVisible(false);
    connect(m_info, &QPushButton::clicked, this, [this]() {
        if (m_currentCardId > 0) {
            CardInfoDialog dialog(m_backend, m_currentCardId, this);
            dialog.exec();
        }
    });
    m_copyLink = new QPushButton(QStringLiteral("复制卡片链接"), this);
    m_copyLink->setVisible(false);
    connect(m_copyLink, &QPushButton::clicked, this, [this]() {
        if (m_currentCardId > 0) {
            QApplication::clipboard()->setText(cardLinkText(m_currentCardId));
        }
    });

    auto *split = new QSplitter(Qt::Vertical, this);
    split->addWidget(m_table);
    auto *previewPane = new QWidget(split);
    auto *previewLayout = new QVBoxLayout(previewPane);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    previewLayout->setSpacing(0);
    auto *previewButtons = new QHBoxLayout;
    previewButtons->setContentsMargins(0, 0, 0, 0);
    previewButtons->addStretch(1);
    previewButtons->addWidget(m_copyLink);
    previewButtons->addWidget(m_info);
    previewButtons->addWidget(m_flip);
    previewLayout->addLayout(previewButtons);
    previewLayout->addWidget(m_card, 1);
    split->addWidget(previewPane);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    layout->addWidget(split, 1);

    connect(m_back, &QPushButton::clicked, this, &BrowserView::finished);
    connect(m_searchButton, &QPushButton::clicked, this, [this]() { search(m_search->text()); });
    connect(m_search, &QLineEdit::returnPressed, this, [this]() { search(m_search->text()); });
    connect(m_replace, &QPushButton::clicked, this, &BrowserView::openFindReplace);
    connect(m_builder, &QPushButton::clicked, this, &BrowserView::openSearchBuilder);

    refreshSavedSearchMenu();
    refreshHistoryMenu();
}

void BrowserView::refreshSavedSearchMenu()
{
    m_savedMenu->clear();

    QString error;
    const QMap<QString, QString> saved = m_savedStore->load(&error);
    if (!error.isEmpty()) {
        QAction *failed = m_savedMenu->addAction(QStringLiteral("读取失败：%1").arg(error));
        failed->setEnabled(false);
    } else if (saved.isEmpty()) {
        QAction *empty = m_savedMenu->addAction(QStringLiteral("（还没有保存的搜索）"));
        empty->setEnabled(false);
    } else {
        for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
            const QString name = it.key();
            QMenu *entry = m_savedMenu->addMenu(name);
            entry->setObjectName(QStringLiteral("savedSearchEntry"));
            QAction *apply = entry->addAction(QStringLiteral("应用"));
            apply->setObjectName(QStringLiteral("savedSearchApply"));
            connect(apply, &QAction::triggered, this, [this, name]() { applySavedSearch(name); });
            QAction *remove = entry->addAction(QStringLiteral("删除"));
            remove->setObjectName(QStringLiteral("savedSearchDelete"));
            connect(remove, &QAction::triggered, this, [this, name]() { deleteSavedSearch(name); });
        }
    }

    m_savedMenu->addSeparator();
    QAction *save = m_savedMenu->addAction(QStringLiteral("保存当前搜索…"));
    save->setObjectName(QStringLiteral("savedSearchSaveCurrent"));
    connect(save, &QAction::triggered, this, &BrowserView::saveCurrentSearch);
}

void BrowserView::refreshHistoryMenu()
{
    m_historyMenu->clear();

    const QStringList entries = m_history->load();
    if (entries.isEmpty()) {
        QAction *empty = m_historyMenu->addAction(QStringLiteral("（还没有搜索记录）"));
        empty->setEnabled(false);
    } else {
        for (const QString &query : entries) {
            QAction *action = m_historyMenu->addAction(query);
            action->setObjectName(QStringLiteral("historySearch"));
            connect(action, &QAction::triggered, this, [this, query]() { applyHistorySearch(query); });
        }
    }

    m_historyMenu->addSeparator();
    QAction *clear = m_historyMenu->addAction(QStringLiteral("清空搜索历史"));
    clear->setObjectName(QStringLiteral("historyClear"));
    clear->setEnabled(!entries.isEmpty());
    connect(clear, &QAction::triggered, this, [this]() {
        m_history->clear();
        refreshHistoryMenu();
    });
}

void BrowserView::saveCurrentSearch()
{
    const QString query = m_search->text().trimmed();
    if (query.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("保存搜索"),
                                 QStringLiteral("当前没有搜索内容。"));
        return;
    }

    SaveSearchDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString name = dialog.name();
    if (name.isEmpty()) {
        return;
    }

    QString error;
    const QMap<QString, QString> existing = m_savedStore->load(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("保存搜索"), error);
        return;
    }
    if (existing.contains(name)) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("保存搜索"),
            QStringLiteral("已经有同名的保存搜索「%1」，要覆盖吗？").arg(name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return;
        }
    }

    if (!m_savedStore->save(name, query, &error)) {
        QMessageBox::warning(this, QStringLiteral("保存搜索"),
                             error.isEmpty() ? QStringLiteral("保存失败。") : error);
        return;
    }
    refreshSavedSearchMenu();
    m_status->setText(QStringLiteral("已保存搜索：%1").arg(name));
}

void BrowserView::deleteSavedSearch(const QString &name)
{
    QString error;
    if (!m_savedStore->remove(name, &error)) {
        QMessageBox::warning(this, QStringLiteral("删除保存搜索"),
                             error.isEmpty() ? QStringLiteral("删除失败。") : error);
        return;
    }
    refreshSavedSearchMenu();
    m_status->setText(QStringLiteral("已删除保存搜索：%1").arg(name));
}

void BrowserView::applySavedSearch(const QString &name)
{
    QString error;
    const QMap<QString, QString> saved = m_savedStore->load(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("保存搜索"), error);
        return;
    }
    const auto it = saved.constFind(name);
    if (it == saved.constEnd()) {
        refreshSavedSearchMenu();
        return;
    }
    search(it.value());
}

void BrowserView::applyHistorySearch(const QString &query)
{
    search(query);
}

void BrowserView::openFindReplace()
{
    if (m_ids.isEmpty()) {
        return;
    }
    // Selected card when there is one, otherwise the visible list (capped the
    // same way the table is).
    QVector<qint64> scope;
    const int row = m_table->currentRow();
    if (row >= 0 && row < m_ids.size()) {
        scope.push_back(m_ids.at(row));
    } else {
        scope = m_ids.mid(0, qMin(int(m_ids.size()), kMaxRows));
    }
    FindReplaceDialog dialog(m_backend, scope, this);
    dialog.setObjectName(QStringLiteral("findReplace"));
    connect(&dialog, &FindReplaceDialog::applied, this, [this]() { runSearch(); });
    dialog.exec();
}

void BrowserView::openSearchBuilder()
{
    SearchBuilderDialog dialog(m_backend, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString query = dialog.searchQuery().trimmed();
    if (query.isEmpty()) {
        return;
    }
    search(query);
}

void BrowserView::setMediaDirectory(const QString &dir)
{
    m_mediaDir = dir;
    m_card->setMediaDirectory(dir);
    m_audio->setMediaDirectory(dir);
}

void BrowserView::browse(const QString &query)
{
    m_search->setText(query);
    runSearch();
}

void BrowserView::search(const QString &query)
{
    // 用户主动发起的搜索要进历史；打开浏览器时的默认查询不走这条路。
    m_history->push(query);
    refreshHistoryMenu();
    browse(query);
}

void BrowserView::setSearchHistoryFile(const QString &iniPath)
{
    delete m_history;
    m_history = new SearchHistory(iniPath);
    refreshHistoryMenu();
}

QVector<qint64> BrowserView::selectedCardIds()
{
    QVector<qint64> ids;
    const auto rows = m_table->selectionModel()->selectedRows();
    for (const QModelIndex &index : rows) {
        const int row = index.row();
        if (row >= 0 && row < m_ids.size()) {
            ids.push_back(m_ids.at(row));
        }
    }
    if (ids.isEmpty()) {
        const int row = m_table->currentRow();
        if (row >= 0 && row < m_ids.size()) {
            ids.push_back(m_ids.at(row));
        }
    }
    return ids;
}

QVector<qint64> BrowserView::selectedNoteIds()
{
    QVector<qint64> noteIds;
    QString error;
    for (qint64 cardId : selectedCardIds()) {
        const CardFullData full = m_backend->cardFull(cardId, &error);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("批量操作"), error);
            error.clear();
            continue;
        }
        if (full.noteId > 0 && !noteIds.contains(full.noteId)) {
            noteIds.push_back(full.noteId);
        }
    }
    return noteIds;
}

void BrowserView::bulkTag(bool add)
{
    const QVector<qint64> noteIds = selectedNoteIds();
    if (noteIds.isEmpty()) {
        return;
    }
    bool ok = false;
    const QString tags = QInputDialog::getText(
        this, add ? QStringLiteral("添加标签") : QStringLiteral("移除标签"),
        add ? QStringLiteral("要添加的标签（空格分隔）") : QStringLiteral("要移除的标签（空格分隔）"),
        QLineEdit::Normal, QString(), &ok);
    if (!ok || tags.trimmed().isEmpty()) {
        return;
    }
    QString error;
    const bool done = add ? m_backend->addNoteTags(noteIds, tags, &error)
                          : m_backend->removeNoteTags(noteIds, tags, &error);
    if (!done) {
        QMessageBox::warning(this, QStringLiteral("批量操作"), error);
        return;
    }
    runSearch();
}

void BrowserView::bulkSetFlag(uint32_t flag)
{
    const QVector<qint64> ids = selectedCardIds();
    if (ids.isEmpty()) {
        return;
    }
    QString error;
    if (!m_backend->setFlags(ids, flag, &error)) {
        QMessageBox::warning(this, QStringLiteral("批量操作"), error);
        return;
    }
    runSearch();
}

void BrowserView::bulkSetDue()
{
    const QVector<qint64> ids = selectedCardIds();
    if (ids.isEmpty()) {
        return;
    }
    bool ok = false;
    const QString days = QInputDialog::getText(
        this, QStringLiteral("设置到期"),
        QStringLiteral("到期天（绝对天数，支持 \"N\"、\"N-M\"、\"N!\"）"),
        QLineEdit::Normal, QStringLiteral("0"), &ok);
    if (!ok || days.trimmed().isEmpty()) {
        return;
    }
    QString error;
    if (!m_backend->setDueDate(ids, days.trimmed(), &error)) {
        QMessageBox::warning(this, QStringLiteral("设置到期"), error);
        return;
    }
    runSearch();
}

void BrowserView::bulkForget()
{
    const QVector<qint64> ids = selectedCardIds();
    if (ids.isEmpty()) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("忘记"),
                              QStringLiteral("把选中的 %1 张卡片重排为新卡？").arg(ids.size()))
        != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_backend->scheduleCardsAsNew(ids, &error)) {
        QMessageBox::warning(this, QStringLiteral("忘记"), error);
        return;
    }
    runSearch();
}

void BrowserView::bulkMoveToDeck()
{
    const QVector<qint64> ids = selectedCardIds();
    if (ids.isEmpty()) {
        return;
    }
    QString error;
    const auto decks = m_backend->deckNames(&error);
    if (!error.isEmpty() || decks.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("移动到牌组"),
                             error.isEmpty() ? QStringLiteral("没有可用牌组。") : error);
        return;
    }
    QStringList names;
    for (const auto &deck : decks) {
        names << deck.name;
    }
    bool ok = false;
    const QString name = QInputDialog::getItem(this, QStringLiteral("移动到牌组"),
                                                QStringLiteral("目标牌组"), names, 0, false, &ok);
    if (!ok || name.isEmpty()) {
        return;
    }
    qint64 deckId = 0;
    for (const auto &deck : decks) {
        if (deck.name == name) {
            deckId = deck.id;
            break;
        }
    }
    if (deckId <= 0) {
        return;
    }
    if (m_backend->setCardDeck(ids, deckId, &error) < 0) {
        QMessageBox::warning(this, QStringLiteral("移动到牌组"), error);
        return;
    }
    runSearch();
}

void BrowserView::bulkReposition()
{
    const QVector<qint64> ids = selectedCardIds();
    if (ids.isEmpty()) {
        return;
    }
    QString error;
    const ankodec::RepositionDefaults defaults = m_backend->repositionDefaults(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("重新定位新卡"), error);
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("重新定位新卡"));
    dialog.setObjectName(QStringLiteral("bulkRepositionDialog"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *fromBox = new QSpinBox(&dialog);
    fromBox->setObjectName(QStringLiteral("repositionFrom"));
    fromBox->setRange(0, 1000000);
    fromBox->setValue(1000);
    auto *stepBox = new QSpinBox(&dialog);
    stepBox->setObjectName(QStringLiteral("repositionStep"));
    stepBox->setRange(0, 10000);
    stepBox->setValue(1);
    auto *random = new QCheckBox(QStringLiteral("随机顺序"), &dialog);
    random->setObjectName(QStringLiteral("repositionRandom"));
    random->setChecked(defaults.random);
    auto *shift = new QCheckBox(QStringLiteral("顺移已有新卡"), &dialog);
    shift->setObjectName(QStringLiteral("repositionShift"));
    shift->setChecked(defaults.shift);
    layout->addWidget(new QLabel(QStringLiteral("起始位置"), &dialog));
    layout->addWidget(fromBox);
    layout->addWidget(new QLabel(QStringLiteral("步长"), &dialog));
    layout->addWidget(stepBox);
    layout->addWidget(random);
    layout->addWidget(shift);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (m_backend->sortCards(ids, static_cast<uint32_t>(fromBox->value()),
                             static_cast<uint32_t>(stepBox->value()), random->isChecked(),
                             shift->isChecked(), &error)
        < 0) {
        QMessageBox::warning(this, QStringLiteral("重新定位新卡"), error);
        return;
    }
    runSearch();
}

void BrowserView::bulkGradeNow(int rating)
{
    const QVector<qint64> ids = selectedCardIds();
    if (ids.isEmpty()) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("立即评分"),
                              QStringLiteral("对选中的 %1 张卡片立即评分为 %2？")
                                  .arg(ids.size())
                                  .arg(rating))
        != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_backend->gradeNow(ids, rating, &error)) {
        QMessageBox::warning(this, QStringLiteral("立即评分"), error);
        return;
    }
    runSearch();
}

void BrowserView::bulkChangeNotetype()
{
    const QVector<qint64> noteIds = selectedNoteIds();
    if (noteIds.isEmpty()) {
        return;
    }
    QString error;
    qint64 oldNotetypeId = 0;
    for (qint64 noteId : noteIds) {
        const NoteData note = m_backend->note(noteId, &error);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("更改笔记类型"), error);
            return;
        }
        if (oldNotetypeId == 0) {
            oldNotetypeId = note.notetypeId;
        } else if (note.notetypeId != oldNotetypeId) {
            QMessageBox::information(
                this, QStringLiteral("更改笔记类型"),
                QStringLiteral("选中的笔记不属于同一种笔记类型，只能同时修改同一种类型的笔记。"));
            return;
        }
    }
    if (oldNotetypeId <= 0) {
        return;
    }
    const auto notetypes = m_backend->notetypeNames(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("更改笔记类型"), error);
        return;
    }
    QStringList options;
    QVector<qint64> targetIds;
    for (const auto &notetype : notetypes) {
        if (notetype.id != oldNotetypeId) {
            options << notetype.name;
            targetIds << notetype.id;
        }
    }
    if (options.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("更改笔记类型"),
                                 QStringLiteral("没有其它可用的笔记类型。"));
        return;
    }
    bool ok = false;
    const QString targetName = QInputDialog::getItem(this, QStringLiteral("更改笔记类型"),
                                                      QStringLiteral("目标笔记类型"), options, 0,
                                                      false, &ok);
    if (!ok || targetName.isEmpty()) {
        return;
    }
    const int targetIndex = options.indexOf(targetName);
    if (targetIndex < 0) {
        return;
    }
    ChangeNotetypeInfo info =
        m_backend->changeNotetypeInfo(oldNotetypeId, targetIds.at(targetIndex), &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("更改笔记类型"), error);
        return;
    }
    if (info.newFieldNames.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("更改笔记类型"),
                             QStringLiteral("后端没有给出字段映射。"));
        return;
    }
    if (info.oldNotetypeId <= 0) {
        info.oldNotetypeId = oldNotetypeId;
    }
    if (info.newNotetypeId <= 0) {
        info.newNotetypeId = targetIds.at(targetIndex);
    }
    if (info.oldNotetypeName.isEmpty()) {
        info.oldNotetypeName = targetName;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("更改笔记类型"));
    dialog.setObjectName(QStringLiteral("changeNotetypeDialog"));
    auto *layout = new QVBoxLayout(&dialog);
    QVector<QComboBox *> fieldBoxes;
    QVector<QComboBox *> templateBoxes;
    const int blankIndex = info.oldFieldNames.size();
    for (int i = 0; i < info.newFieldNames.size(); ++i) {
        layout->addWidget(new QLabel(
            QStringLiteral("新字段「%1」取自：").arg(info.newFieldNames.at(i)), &dialog));
        auto *box = new QComboBox(&dialog);
        box->setObjectName(QStringLiteral("changeField%1").arg(i));
        for (const QString &name : info.oldFieldNames) {
            box->addItem(name);
        }
        box->addItem(QStringLiteral("（空白）"));
        const int current = i < info.newFields.size() ? info.newFields.at(i) : -1;
        box->setCurrentIndex(current >= 0 && current < blankIndex ? current : blankIndex);
        layout->addWidget(box);
        fieldBoxes << box;
    }
    const int noneIndex = info.oldTemplateNames.size();
    for (int i = 0; i < info.newTemplateNames.size(); ++i) {
        layout->addWidget(new QLabel(
            QStringLiteral("新模板「%1」取自：").arg(info.newTemplateNames.at(i)), &dialog));
        auto *box = new QComboBox(&dialog);
        box->setObjectName(QStringLiteral("changeTemplate%1").arg(i));
        for (const QString &name : info.oldTemplateNames) {
            box->addItem(name);
        }
        box->addItem(QStringLiteral("（不创建）"));
        const int current = i < info.newTemplates.size() ? info.newTemplates.at(i) : -1;
        box->setCurrentIndex(current >= 0 && current < noneIndex ? current : noneIndex);
        layout->addWidget(box);
        templateBoxes << box;
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    info.newFields.clear();
    for (QComboBox *box : fieldBoxes) {
        const int index = box->currentIndex();
        info.newFields.push_back(index == blankIndex ? -1 : index);
    }
    info.newTemplates.clear();
    for (QComboBox *box : templateBoxes) {
        const int index = box->currentIndex();
        info.newTemplates.push_back(index == noneIndex ? -1 : index);
    }
    if (!m_backend->changeNotetype(noteIds, info, &error)) {
        QMessageBox::warning(this, QStringLiteral("更改笔记类型"), error);
        return;
    }
    runSearch();
}

void BrowserView::editImageOcclusion()
{
    const QVector<qint64> noteIds = selectedNoteIds();
    if (noteIds.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("编辑图像遮挡"),
                                 QStringLiteral("先在表格里选中一条图像遮挡笔记。"));
        return;
    }
    if (noteIds.size() != 1) {
        QMessageBox::information(this, QStringLiteral("编辑图像遮挡"),
                                 QStringLiteral("一次只能编辑一条笔记。"));
        return;
    }
    QString error;
    const ankio::ImageOcclusionNote note = m_backend->imageOcclusionNote(noteIds.first(), &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("编辑图像遮挡"), error);
        return;
    }
    if (!note.error.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("编辑图像遮挡"), note.error);
        return;
    }
    ImageOcclusionDialog dialog(m_backend, 0, this);
    if (!dialog.loadNote(noteIds.first(), note)) {
        return;
    }
    if (dialog.exec() == QDialog::Accepted) {
        runSearch();
    }
}

void BrowserView::openSelectedNoteLinks()
{
    qint64 noteId = 0;
    const QVector<qint64> noteIds = selectedNoteIds();
    if (!noteIds.isEmpty()) {
        noteId = noteIds.first();
    } else if (m_currentCardId > 0) {
        QString error;
        const CardFullData full = m_backend->cardFull(m_currentCardId, &error);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("双链关系"), error);
            return;
        }
        noteId = full.noteId;
    }
    if (noteId <= 0) {
        QMessageBox::information(this, QStringLiteral("双链关系"),
                                 QStringLiteral("先在表格里选中一条笔记，或在预览里点一张卡片。"));
        return;
    }
    NoteLinkDialog dialog(m_backend, noteId, this);
    dialog.exec();
}

void BrowserView::importCsvFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入 CSV"), QString(),
        QStringLiteral("CSV 文件 (*.csv *.txt);;所有文件 (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const QByteArray metadata = m_backend->csvMetadata(path, &error);
    if (!error.isEmpty() || metadata.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入 CSV"),
                             error.isEmpty() ? QStringLiteral("无法识别 CSV 文件。") : error);
        return;
    }
    const ImportLogCounts counts = m_backend->importCsv(path, metadata, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入 CSV"), error);
        return;
    }
    QMessageBox::information(
        this, QStringLiteral("导入 CSV"),
        QStringLiteral("新增 %1 条，更新 %2 条，重复 %3 条，冲突 %4 条。")
            .arg(counts.newNotes).arg(counts.updated).arg(counts.duplicate).arg(counts.conflicting));
    runSearch();
}

void BrowserView::importJsonFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入 JSON"), QString(),
        QStringLiteral("JSON 文件 (*.json);;所有文件 (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const ImportLogCounts counts = m_backend->importJsonFile(path, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入 JSON"), error);
        return;
    }
    QMessageBox::information(
        this, QStringLiteral("导入 JSON"),
        QStringLiteral("导入 %1 条，更新 %2 条，重复 %3 条，冲突 %4 条")
            .arg(counts.newNotes).arg(counts.updated).arg(counts.duplicate).arg(counts.conflicting));
    runSearch();
}

void BrowserView::browseMissingMedia(const QVector<qint64> &noteIds)
{
    if (noteIds.isEmpty()) {
        return;
    }
    QStringList ids;
    for (qint64 id : noteIds) {
        ids << QString::number(id);
    }
    browse(QStringLiteral("nid:%1").arg(ids.join(QLatin1Char(','))));
}

void BrowserView::tagMissingMedia(const QVector<qint64> &noteIds)
{
    if (noteIds.isEmpty()) {
        return;
    }
    QString error;
    if (!m_backend->addNoteTags(noteIds, QStringLiteral("缺失媒体文件"), &error)) {
        QMessageBox::warning(this, QStringLiteral("标记缺失媒体"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("标记缺失媒体"),
                             QStringLiteral("已为 %1 条笔记添加「缺失媒体文件」标签。")
                                 .arg(noteIds.size()));
    runSearch();
}

void BrowserView::exportNoteCsvFile()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出笔记 CSV"), QDir::homePath() + QStringLiteral("/notes.csv"),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const qint64 rows = m_backend->exportNoteCsv(path, true, true, true, true, false, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导出笔记 CSV"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("导出笔记 CSV"),
                             QStringLiteral("已导出 %1 条笔记到\n%2").arg(rows).arg(path));
}

void BrowserView::exportCardCsvFile()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出卡片 CSV"), QDir::homePath() + QStringLiteral("/cards.csv"),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const qint64 rows = m_backend->exportCardCsv(path, true, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导出卡片 CSV"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("导出卡片 CSV"),
                             QStringLiteral("已导出 %1 张卡片到\n%2").arg(rows).arg(path));
}

void BrowserView::checkMedia()
{
    QString error;
    const MediaCheckData data = m_backend->checkMedia(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("检查媒体"), error);
        return;
    }
    QString report = data.report;
    if (report.isEmpty()) {
        report = QStringLiteral("媒体检查完成：%1 个缺失文件，%2 个未使用文件。")
                     .arg(data.missing.size()).arg(data.unused.size());
    }
    if (!data.haveTrash) {
        report += QStringLiteral("\n媒体回收站为空。");
    }
    QMessageBox::information(this, QStringLiteral("检查媒体"), report);
    if (!data.missingMediaNotes.isEmpty()) {
        QMessageBox prompt(QMessageBox::Question, QStringLiteral("检查媒体"),
                           QStringLiteral("有 %1 条笔记引用了缺失的媒体文件。")
                               .arg(data.missingMediaNotes.size()),
                           QMessageBox::NoButton, this);
        QPushButton *browseButton =
            prompt.addButton(QStringLiteral("浏览笔记"), QMessageBox::ActionRole);
        QPushButton *tagButton =
            prompt.addButton(QStringLiteral("添加标签"), QMessageBox::ActionRole);
        prompt.addButton(QMessageBox::Close);
        prompt.exec();
        if (prompt.clickedButton() == browseButton) {
            browseMissingMedia(data.missingMediaNotes);
        } else if (prompt.clickedButton() == tagButton) {
            tagMissingMedia(data.missingMediaNotes);
        }
    }
    if (data.unused.isEmpty()) {
        return;
    }
    if (QMessageBox::question(
            this, QStringLiteral("检查媒体"),
            QStringLiteral("有 %1 个未使用媒体文件。将它们移到媒体回收站？")
                .arg(data.unused.size()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes)
        == QMessageBox::Yes) {
        trashUnusedMedia(data.unused);
    }
}

void BrowserView::trashUnusedMedia(const QStringList &unused)
{
    if (unused.isEmpty()) {
        return;
    }
    QString error;
    if (!m_backend->trashMediaFiles(unused, &error)) {
        QMessageBox::warning(this, QStringLiteral("清理未使用媒体"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("清理未使用媒体"),
                             QStringLiteral("已将 %1 个未使用媒体文件移到回收站。").arg(unused.size()));
}

void BrowserView::emptyMediaTrash()
{
    if (QMessageBox::question(this, QStringLiteral("清空媒体回收站"),
                              QStringLiteral("永久删除媒体回收站中的文件？此操作不可撤销。"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_backend->emptyMediaTrash(&error)) {
        QMessageBox::warning(this, QStringLiteral("清空媒体回收站"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("清空媒体回收站"),
                             QStringLiteral("媒体回收站已清空。"));
}

void BrowserView::restoreMediaTrash()
{
    QString error;
    if (!m_backend->restoreMediaTrash(&error)) {
        QMessageBox::warning(this, QStringLiteral("还原媒体回收站"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("还原媒体回收站"),
                             QStringLiteral("媒体回收站中的文件已还原。"));
}

void BrowserView::checkDatabase()
{
    QStringList problems;
    QString error;
    if (!m_backend->checkDatabase(&problems, &error)) {
        QMessageBox::warning(this, QStringLiteral("检查数据库"), error);
        return;
    }
    if (problems.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("检查数据库"),
                                 QStringLiteral("数据库检查完成，未发现问题。"));
        return;
    }
    const int shown = qMin(problems.size(), 20);
    QString text = problems.mid(0, shown).join(QStringLiteral("\n"));
    if (problems.size() > shown) {
        text += QStringLiteral("\n… 另有 %1 条问题").arg(problems.size() - shown);
    }
    QMessageBox::warning(this, QStringLiteral("检查数据库"),
                         QStringLiteral("发现 %1 个问题：\n%2").arg(problems.size()).arg(text));
}

void BrowserView::findEmptyCards()
{
    QString error;
    const EmptyCardsData report = m_backend->emptyCards(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("空卡片"), error);
        return;
    }
    const QVector<qint64> cardIds = report.allCardIds();
    if (cardIds.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("空卡片"),
                                 report.report.isEmpty()
                                     ? QStringLiteral("没有发现空卡片。")
                                     : report.report);
        return;
    }
    QString summary = report.report;
    if (summary.isEmpty()) {
        summary = QStringLiteral("发现 %1 条笔记的 %2 张空卡片。")
                      .arg(report.notes.size()).arg(cardIds.size());
    }
    if (QMessageBox::question(
            this, QStringLiteral("空卡片"),
            summary + QStringLiteral("\n\n删除这些空卡片？没有剩余卡片的笔记会按 Anki 规则一并移除（可撤销）。"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    const qint64 removed = m_backend->removeCards(cardIds, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("空卡片"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("空卡片"),
                             QStringLiteral("已删除 %1 张空卡片。").arg(removed));
    runSearch();
}

void BrowserView::createCollectionBackup()
{
    const QString collectionRoot = m_mediaDir.isEmpty()
        ? QDir::homePath() + QStringLiteral("/anki-qt-backups")
        : QFileInfo(m_mediaDir).dir().path() + QStringLiteral("/backups");
    const QString folder = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择备份文件夹"), collectionRoot);
    if (folder.isEmpty()) {
        return;
    }
    QDir().mkpath(folder);
    QString error;
    const bool created = m_backend->createBackup(folder, true, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("集合备份"), error);
        return;
    }
    QMessageBox::information(
        this, QStringLiteral("集合备份"),
        created ? QStringLiteral("集合备份已完成：\n%1").arg(folder)
                : QStringLiteral("后端判断当前不需要创建备份。"));
}

void BrowserView::openMediaFolder()
{
    if (m_mediaDir.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("打开媒体文件夹"),
                             QStringLiteral("尚未设置媒体文件夹。"));
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(m_mediaDir))) {
        QMessageBox::warning(this, QStringLiteral("打开媒体文件夹"),
                             QStringLiteral("无法打开 %1").arg(m_mediaDir));
    }
}

void BrowserView::clearUnusedTags()
{
    if (QMessageBox::question(this, QStringLiteral("清理未使用标签"),
                              QStringLiteral("删除没有任何笔记使用的标签？可使用撤销恢复。"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes)
        != QMessageBox::Yes) {
        return;
    }
    QString error;
    const qint64 removed = m_backend->clearUnusedTags(&error);
    if (!error.isEmpty() || removed < 0) {
        QMessageBox::warning(this, QStringLiteral("清理未使用标签"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("清理未使用标签"),
                             QStringLiteral("已清理 %1 个未使用标签。").arg(removed));
    runSearch();
}

void BrowserView::renameTagPrefix()
{
    const QString current = QInputDialog::getText(
        this, QStringLiteral("重命名标签前缀"), QStringLiteral("当前标签或前缀："),
        QLineEdit::Normal, QString(), nullptr).trimmed();
    if (current.isEmpty()) {
        return;
    }
    const QString next = QInputDialog::getText(
        this, QStringLiteral("重命名标签前缀"), QStringLiteral("新的标签或前缀："),
        QLineEdit::Normal, current, nullptr).trimmed();
    if (next.isEmpty()) {
        return;
    }
    if (current == next) {
        QMessageBox::information(this, QStringLiteral("重命名标签前缀"),
                                 QStringLiteral("新旧前缀相同，无需更改。"));
        return;
    }
    QString error;
    const qint64 affected = m_backend->renameTagPrefix(current, next, &error);
    if (!error.isEmpty() || affected < 0) {
        QMessageBox::warning(this, QStringLiteral("重命名标签前缀"), error);
        return;
    }
    QMessageBox::information(this, QStringLiteral("重命名标签前缀"),
                             QStringLiteral("已更新 %1 条笔记的标签。").arg(affected));
    runSearch();
}

void BrowserView::reparentTag()
{
    const QString tag = QInputDialog::getText(
        this, QStringLiteral("移动标签"), QStringLiteral("要移动的标签："),
        QLineEdit::Normal, QString(), nullptr).trimmed();
    if (tag.isEmpty()) {
        return;
    }
    const QString parent = QInputDialog::getText(
        this, QStringLiteral("移动标签"), QStringLiteral("新的父标签（留空移到顶层）："),
        QLineEdit::Normal, QString(), nullptr).trimmed();
    QString error;
    const qint64 affected = m_backend->reparentTags({tag}, parent, &error);
    if (!error.isEmpty() || affected < 0) {
        QMessageBox::warning(this, QStringLiteral("移动标签"), error);
        return;
    }
    QMessageBox::information(
        this, QStringLiteral("移动标签"),
        parent.isEmpty()
            ? QStringLiteral("已将 %1 移到顶层（影响 %2 条笔记）。").arg(tag).arg(affected)
            : QStringLiteral("已将 %1 移到 %2 下（影响 %3 条笔记）。")
                  .arg(tag, parent).arg(affected));
    runSearch();
}

void BrowserView::showTagTree()
{
    QString error;
    const TagTreeNode root = m_backend->tagTree(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("标签树"), error);
        return;
    }
    if (root.children.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("标签树"),
                                 QStringLiteral("集合中还没有标签。"));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("标签树"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *tree = new QTreeWidget(&dialog);
    tree->setObjectName(QStringLiteral("browserTagTree"));
    tree->setHeaderLabels({QStringLiteral("标签"), QStringLiteral("层级"), QStringLiteral("折叠")});
    tree->setRootIsDecorated(true);
    std::function<void(QTreeWidgetItem *, const TagTreeNode &)> addNode =
        [&](QTreeWidgetItem *parentItem, const TagTreeNode &node) {
            auto *item = new QTreeWidgetItem(parentItem);
            item->setText(0, node.name);
            item->setText(1, QString::number(node.level));
            item->setText(2, node.collapsed ? QStringLiteral("是") : QStringLiteral("否"));
            for (const auto &child : node.children) {
                addNode(item, child);
            }
        };
    for (const auto &child : root.children) {
        addNode(tree->invisibleRootItem(), child);
    }
    tree->expandAll();
    layout->addWidget(tree);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(520, 480);
    dialog.exec();
}

void BrowserView::findReplaceTags()
{
    // Selected rows win; with no selection the whole current query is the
    // scope, matching the native browser's "replace in all matching notes"
    // workflow. search_notes keeps this from loading every card in the set.
    QVector<qint64> noteIds;
    if (!m_table->selectionModel()->selectedRows().isEmpty()) {
        noteIds = selectedNoteIds();
    } else {
        QString error;
        noteIds = m_backend->searchNotes(m_search->text().trimmed(), &error);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("查找替换标签"), error);
            return;
        }
    }
    if (noteIds.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("查找替换标签"),
                                 QStringLiteral("当前范围内没有笔记。"));
        return;
    }
    TagFindReplaceDialog dialog(m_backend, noteIds, this);
    connect(&dialog, &TagFindReplaceDialog::applied, this, [this]() { runSearch(); });
    dialog.exec();
}

void BrowserView::runSearch()
{
    QString error;
    if (!m_backend->setActiveBrowserColumns(activeColumnKeys(), &error)) {
        QMessageBox::warning(this, QStringLiteral("浏览卡片"),
                             error.isEmpty() ? QStringLiteral("列初始化失败") : error);
        return;
    }

    const QVector<qint64> ids = m_backend->searchCards(m_search->text().trimmed(), &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("搜索"), error);
        return;
    }

    m_ids = ids;
    m_table->clearContents();
    const int rowCount = qMin(m_ids.size(), kMaxRows);
    m_table->setRowCount(rowCount);
    m_currentCardId = 0;
    m_showingAnswer = false;
    m_flip->setVisible(false);
    m_info->setVisible(false);
    m_copyLink->setVisible(false);
    m_card->setHtml(QStringLiteral(
        "<!doctype html><meta charset=\"utf-8\"><body style=\"color:#888;font-family:"
        "'Microsoft YaHei',sans-serif;margin:12px\">从上方选择一张卡片预览。</body>"));

    for (int row = 0; row < rowCount; ++row) {
        const BrowserRowData row_ = m_backend->browserRowForId(m_ids.at(row), &error);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("浏览卡片"), error);
            return;
        }
        const int columnCount = qMin(row_.cells.size(), m_table->columnCount());
        for (int column = 0; column < columnCount; ++column) {
            m_table->setItem(row, column, new QTableWidgetItem(row_.cells.at(column)));
        }
        applyRowTint(row, row_.color);
    }

    m_status->setText(m_ids.size() > kMaxRows
        ? QStringLiteral("共 %1 条（显示前 %2）").arg(m_ids.size()).arg(kMaxRows)
        : QStringLiteral("共 %1 条").arg(m_ids.size()));
}

void BrowserView::onRowSelected()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_ids.size()) {
        return;
    }
    m_currentCardId = m_ids.at(row);
    m_showingAnswer = false;
    m_audio->stop();
    m_questionAv = {};
    m_answerAv = {};

    QString error;
    m_rendered = m_backend->renderExistingCard(m_currentCardId, true, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("预览"), error);
        return;
    }
    // Same split as the reviewer: the shell plays, the page only draws buttons.
    auto extract = [this](const QString &html, bool questionSide, ExtractedAvTags *out) {
        QString avError;
        *out = m_backend->extractAvTags(html, questionSide, &avError);
        return avError.isEmpty() ? out->text : html;
    };
    m_questionText = extract(m_rendered.questionHtml, true, &m_questionAv);
    m_answerText = extract(m_rendered.answerHtml, false, &m_answerAv);
    showPreview(false);
}

void BrowserView::showPreview(bool showAnswer)
{
    if (m_currentCardId <= 0) {
        return;
    }
    m_showingAnswer = showAnswer;
    m_flip->setVisible(true);
    m_info->setVisible(true);
    m_copyLink->setVisible(true);
    m_flip->setText(showAnswer ? QStringLiteral("显示问题") : QStringLiteral("显示答案"));
    m_audio->stop();
    const QString body = showAnswer ? m_answerText : m_questionText;
    QString html = QStringLiteral("<!doctype html><html><head><meta charset=\"utf-8\">"
                                  "<base href=\"http://%1/\">")
                       .arg(mediaVirtualHost());
    if (!m_rendered.css.isEmpty()) {
        html += QStringLiteral("<style>") + m_rendered.css + QStringLiteral("</style>");
    }
    html += QStringLiteral("</head><body class=\"card\"><div id=\"qa\">") + body
        + QStringLiteral("</div><script>") + cardAudioMarkersScript() + cardLinkMarkersScript()
        + noteLinkMarkersScript() + QStringLiteral("</script></body></html>");
    m_card->setHtml(html);
}

void BrowserView::applyRowTint(int row, int color)
{
    const QColor tint = rowTintColor(color);
    if (!tint.isValid()) {
        return;
    }
    for (int column = 0; column < m_table->columnCount(); ++column) {
        if (auto *item = m_table->item(row, column)) {
            item->setBackground(tint);
        }
    }
}

#include "browser.moc"
