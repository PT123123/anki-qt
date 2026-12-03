#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QIcon>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QMainWindow>
#include <QPalette>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QSettings>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "addon_tools.h"
#include "anki_backend.h"
#include "ankiconnect.h"
#include "lansync_node.h"
#include "lansync_ui.h"
#include "browser.h"
#include "corner_review.h"
#include "customstudy.h"
#include "deckoptions.h"
#include "editor.h"
#include "filtereddeck.h"
#include "fsrssim.h"
#include "imageocclusion.h"
#include "notetypes.h"
#include "reviewer.h"
#include "settings.h"
#include "stats.h"

#include <memory>
#include <thread>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

QString backendDllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv)) {
        return fromEnv;
    }
    const QString besideExe = QCoreApplication::applicationDirPath() + QStringLiteral("/anki_cxx.dll");
    if (QFileInfo::exists(besideExe)) {
        return besideExe;
    }
    return QStringLiteral(ANKI_CXX_DLL_DEFAULT);
}

QString collectionDir()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_COL_DIR");
    const QString base = fromEnv.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/anki-qt")
        : fromEnv;
    QDir().mkpath(base);
    return base;
}

/// Deck-browser styling. Colors follow the current palette so the light and
/// dark themes stay coherent; nothing here touches the reviewer or browser.
QString deckPageStyleSheet()
{
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    const QString bg = dark ? QStringLiteral("#1b1e23") : QStringLiteral("#f4f5f7");
    const QString surface = dark ? QStringLiteral("#24282f") : QStringLiteral("#ffffff");
    const QString border = dark ? QStringLiteral("#333941") : QStringLiteral("#e3e6ea");
    const QString text = dark ? QStringLiteral("#e7eaef") : QStringLiteral("#1f2933");
    const QString muted = dark ? QStringLiteral("#98a1ad") : QStringLiteral("#7b8794");
    const QString hover = dark ? QStringLiteral("#2e343c") : QStringLiteral("#eceff3");
    const QString selected = dark ? QStringLiteral("#2b3d5c") : QStringLiteral("#e3edff");
    const QString accent = dark ? QStringLiteral("#6c97ff") : QStringLiteral("#2f6fed");
    const QString accentHover = dark ? QStringLiteral("#82a5ff") : QStringLiteral("#2560d8");
    const QString danger = dark ? QStringLiteral("#ff8080") : QStringLiteral("#c0392b");
    const QString tile = dark ? QStringLiteral("#2a2f37") : QStringLiteral("#f8f9fb");

    return QStringLiteral(R"(
#deckPage { background: %1; }
#deckPage QFrame#topBar { background: %2; border: none; border-bottom: 1px solid %3; }
#deckPage QLabel#pageTitle { color: %4; font-size: 22px; font-weight: 600; }
#deckPage QLabel#pageSubtitle { color: %5; font-size: 12px; }
#deckPage QFrame#deckPanel, #deckPage QFrame#detailPanel { background: %2; border: 1px solid %3; border-radius: 12px; }
#deckPage QLabel#panelTitle { color: %5; font-size: 11px; font-weight: 600; letter-spacing: 1px; }
#deckPage QListWidget#deckList { background: transparent; border: none; outline: 0; }
#deckPage QListWidget#deckList::item { color: %4; padding: 11px 12px; margin: 1px 0; border-radius: 8px; }
#deckPage QListWidget#deckList::item:hover { background: %6; }
#deckPage QListWidget#deckList::item:selected { background: %7; color: %8; font-weight: 600; }
#deckPage QLineEdit { background: %2; color: %4; border: 1px solid %3; border-radius: 8px; padding: 8px 10px; selection-background-color: %8; }
#deckPage QLineEdit:focus { border-color: %8; }
#deckPage QLabel#deckBadge { background: qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 %8, stop:1 %9); color: #ffffff; border-radius: 14px; font-size: 24px; font-weight: 600; }
#deckPage QLabel#deckTitle { color: %4; font-size: 26px; font-weight: 600; }
#deckPage QLabel#deckHint { color: %5; font-size: 13px; }
#deckPage QFrame#statTile { background: %11; border: 1px solid %3; border-radius: 10px; }
#deckPage QLabel#statValue { color: %4; font-size: 24px; font-weight: 600; }
#deckPage QLabel#statLabel { color: %5; font-size: 12px; }
#deckPage QFrame#divider { background: %3; border: none; min-height: 1px; max-height: 1px; }
#deckPage QPushButton#primary { background: %8; color: #ffffff; border: none; border-radius: 8px; padding: 10px 24px; font-weight: 600; }
#deckPage QPushButton#primary:hover { background: %9; }
#deckPage QPushButton#primary:disabled { background: %3; color: %5; }
#deckPage QPushButton#secondary { background: transparent; color: %4; border: 1px solid %3; border-radius: 8px; padding: 9px 16px; }
#deckPage QPushButton#secondary:hover { background: %6; }
#deckPage QPushButton#secondary:disabled { color: %5; border-color: %3; }
#deckPage QPushButton#danger { background: transparent; color: %10; border: 1px solid %3; border-radius: 8px; padding: 9px 16px; }
#deckPage QPushButton#danger:hover { border-color: %10; }
#deckPage QPushButton#danger:disabled { color: %5; }
)")
        .arg(bg)
        .arg(surface)
        .arg(border)
        .arg(text)
        .arg(muted)
        .arg(hover)
        .arg(selected)
        .arg(accent)
        .arg(accentHover)
        .arg(danger)
        .arg(tile);
}

} // namespace

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(AnkiBackend *backend, QWidget *parent = nullptr)
        : QMainWindow(parent), m_backend(backend)
    {
        setWindowTitle(QStringLiteral("anki-qt"));
        resize(900, 600);
        SettingsDialog::applyTheme();

        // page 0: deck browser. Native Qt only: no WebView, no sample card.
        auto *browserPage = new QWidget(this);
        browserPage->setObjectName(QStringLiteral("deckPage"));
        browserPage->setStyleSheet(deckPageStyleSheet());
        auto *layout = new QVBoxLayout(browserPage);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *topBar = new QFrame(browserPage);
        topBar->setObjectName(QStringLiteral("topBar"));
        auto *topLayout = new QHBoxLayout(topBar);
        topLayout->setContentsMargins(24, 14, 18, 14);
        topLayout->setSpacing(10);

        auto *titleColumn = new QVBoxLayout;
        titleColumn->setSpacing(2);
        auto *pageTitle = new QLabel(QStringLiteral("牌组"), topBar);
        pageTitle->setObjectName(QStringLiteral("pageTitle"));
        m_pageSubtitle = new QLabel(topBar);
        m_pageSubtitle->setObjectName(QStringLiteral("pageSubtitle"));
        titleColumn->addWidget(pageTitle);
        titleColumn->addWidget(m_pageSubtitle);
        topLayout->addLayout(titleColumn);
        topLayout->addStretch(1);

        m_import = new QPushButton(QStringLiteral("导入 apkg"), topBar);
        m_import->setObjectName(QStringLiteral("secondary"));
        m_import->setCursor(Qt::PointingHandCursor);
        m_import->setToolTip(QStringLiteral("把 .apkg/.colpkg 牌组包导入当前牌库"));
        m_export = new QPushButton(QStringLiteral("导出备份"), topBar);
        m_export->setObjectName(QStringLiteral("secondary"));
        m_export->setCursor(Qt::PointingHandCursor);
        m_export->setToolTip(QStringLiteral("全库导出为 .apkg（含调度与媒体）"));
        m_tools = new QPushButton(QStringLiteral("工具箱"), topBar);
        m_tools->setObjectName(QStringLiteral("secondary"));
        m_tools->setCursor(Qt::PointingHandCursor);
        m_tools->setToolTip(QStringLiteral("批量语音 / 考试计划 / 调度增强"));
        m_settings = new QPushButton(QStringLiteral("设置"), topBar);
        m_settings->setObjectName(QStringLiteral("secondary"));
        m_settings->setCursor(Qt::PointingHandCursor);
        topLayout->addWidget(m_import);
        topLayout->addWidget(m_export);
        topLayout->addWidget(m_tools);
        topLayout->addWidget(m_settings);
        layout->addWidget(topBar);

        auto *body = new QWidget(browserPage);
        auto *bodyLayout = new QHBoxLayout(body);
        bodyLayout->setContentsMargins(18, 18, 18, 18);
        bodyLayout->setSpacing(16);

        auto *deckPanel = new QFrame(body);
        deckPanel->setObjectName(QStringLiteral("deckPanel"));
        deckPanel->setMinimumWidth(250);
        deckPanel->setMaximumWidth(320);
        auto *deckLayout = new QVBoxLayout(deckPanel);
        deckLayout->setContentsMargins(12, 14, 12, 12);
        deckLayout->setSpacing(8);

        auto *deckHeading = new QLabel(QStringLiteral("我的牌组"), deckPanel);
        deckHeading->setObjectName(QStringLiteral("panelTitle"));
        deckLayout->addWidget(deckHeading);

        m_decks = new QListWidget(deckPanel);
        m_decks->setObjectName(QStringLiteral("deckList"));
        m_decks->setFrameShape(QFrame::NoFrame);
        m_decks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_decks->setSelectionMode(QAbstractItemView::SingleSelection);
        deckLayout->addWidget(m_decks, 1);

        auto *newDeckRow = new QHBoxLayout;
        newDeckRow->setSpacing(6);
        m_newName = new QLineEdit(deckPanel);
        m_newName->setPlaceholderText(QStringLiteral("输入牌组名…"));
        m_add = new QPushButton(QStringLiteral("新建"), deckPanel);
        m_add->setObjectName(QStringLiteral("secondary"));
        m_add->setCursor(Qt::PointingHandCursor);
        newDeckRow->addWidget(m_newName, 1);
        newDeckRow->addWidget(m_add);
        deckLayout->addLayout(newDeckRow);

        auto *filteredButton = new QPushButton(QStringLiteral("新建筛选牌组…"), deckPanel);
        filteredButton->setObjectName(QStringLiteral("secondary"));
        filteredButton->setCursor(Qt::PointingHandCursor);
        connect(filteredButton, &QPushButton::clicked, this,
                [this]() { openFilteredDeckDialog(); });
        deckLayout->addWidget(filteredButton);

        auto *detailPanel = new QFrame(body);
        detailPanel->setObjectName(QStringLiteral("detailPanel"));
        auto *detailLayout = new QVBoxLayout(detailPanel);
        detailLayout->setContentsMargins(32, 28, 32, 24);
        detailLayout->setSpacing(10);

        auto *heroRow = new QHBoxLayout;
        heroRow->setSpacing(16);
        m_deckBadge = new QLabel(QStringLiteral("—"), detailPanel);
        m_deckBadge->setObjectName(QStringLiteral("deckBadge"));
        m_deckBadge->setAlignment(Qt::AlignCenter);
        m_deckBadge->setFixedSize(56, 56);
        auto *heroText = new QVBoxLayout;
        heroText->setSpacing(4);
        m_detailTitle = new QLabel(QStringLiteral("选择一个牌组"), detailPanel);
        m_detailTitle->setObjectName(QStringLiteral("deckTitle"));
        m_detailTitle->setWordWrap(true);
        m_detailHint = new QLabel(
            QStringLiteral("从左侧选择牌组，双击或点「开始复习」进入学习。"), detailPanel);
        m_detailHint->setObjectName(QStringLiteral("deckHint"));
        m_detailHint->setWordWrap(true);
        heroText->addWidget(m_detailTitle);
        heroText->addWidget(m_detailHint);
        heroRow->addWidget(m_deckBadge);
        heroRow->addLayout(heroText, 1);
        detailLayout->addLayout(heroRow);

        auto *divider = new QFrame(detailPanel);
        divider->setObjectName(QStringLiteral("divider"));
        detailLayout->addSpacing(8);
        detailLayout->addWidget(divider);
        detailLayout->addSpacing(8);

        auto *statsLayout = new QHBoxLayout;
        statsLayout->setSpacing(12);
        auto addStat = [&](const QString &label, QLabel **value) {
            auto *tile = new QFrame(detailPanel);
            tile->setObjectName(QStringLiteral("statTile"));
            auto *tileLayout = new QVBoxLayout(tile);
            tileLayout->setContentsMargins(16, 12, 16, 12);
            tileLayout->setSpacing(2);
            *value = new QLabel(QStringLiteral("—"), tile);
            (*value)->setObjectName(QStringLiteral("statValue"));
            auto *keyLabel = new QLabel(label, tile);
            keyLabel->setObjectName(QStringLiteral("statLabel"));
            tileLayout->addWidget(*value);
            tileLayout->addWidget(keyLabel);
            statsLayout->addWidget(tile, 1);
        };
        addStat(QStringLiteral("牌组总数"), &m_infoDeckCount);
        addStat(QStringLiteral("新卡"), &m_countNew);
        addStat(QStringLiteral("学习中"), &m_countLearning);
        addStat(QStringLiteral("待复习"), &m_countReview);
        detailLayout->addLayout(statsLayout);
        detailLayout->addStretch(1);

        auto *actions = new QHBoxLayout;
        actions->setSpacing(10);
        m_startReview = new QPushButton(QStringLiteral("开始复习"), detailPanel);
        m_startReview->setObjectName(QStringLiteral("primary"));
        m_startReview->setCursor(Qt::PointingHandCursor);
        m_customStudy = new QPushButton(QStringLiteral("自定义学习…"), detailPanel);
        m_customStudy->setObjectName(QStringLiteral("secondary"));
        m_customStudy->setCursor(Qt::PointingHandCursor);
        m_customStudy->setToolTip(QStringLiteral("临时加量、复习遗忘卡、提前复习或按标签突击"));
        m_addNote = new QPushButton(QStringLiteral("添加卡片"), detailPanel);
        m_addNote->setObjectName(QStringLiteral("secondary"));
        m_addNote->setCursor(Qt::PointingHandCursor);
        m_addNote->setToolTip(QStringLiteral("新建一张卡片"));
        m_imageOcclusion = new QPushButton(QStringLiteral("图像遮挡"), detailPanel);
        m_imageOcclusion->setObjectName(QStringLiteral("secondary"));
        m_imageOcclusion->setCursor(Qt::PointingHandCursor);
        m_imageOcclusion->setToolTip(QStringLiteral("在图片上画遮挡并生成图像遮挡笔记"));
        m_browse = new QPushButton(QStringLiteral("浏览卡片"), detailPanel);
        m_browse->setObjectName(QStringLiteral("secondary"));
        m_browse->setCursor(Qt::PointingHandCursor);
        m_browse->setToolTip(QStringLiteral("搜索并预览所有卡片"));
        m_deckOptions = new QPushButton(QStringLiteral("牌组选项…"), detailPanel);
        m_deckOptions->setObjectName(QStringLiteral("secondary"));
        m_deckOptions->setCursor(Qt::PointingHandCursor);
        m_notetypes = new QPushButton(QStringLiteral("笔记类型…"), detailPanel);
        m_notetypes->setObjectName(QStringLiteral("secondary"));
        m_notetypes->setCursor(Qt::PointingHandCursor);
        m_notetypes->setToolTip(QStringLiteral("管理笔记类型、字段、模板与样式"));
        m_stats = new QPushButton(QStringLiteral("统计"), detailPanel);
        m_stats->setObjectName(QStringLiteral("secondary"));
        m_stats->setCursor(Qt::PointingHandCursor);
        m_stats->setToolTip(QStringLiteral("复习热力图与真实保持率（整库统计）"));
        m_lansyncBtn = new QPushButton(QStringLiteral("局域网同步"), detailPanel);
        m_lansyncBtn->setObjectName(QStringLiteral("secondary"));
        m_lansyncBtn->setCursor(Qt::PointingHandCursor);
        m_lansyncBtn->setToolTip(QStringLiteral("与同局域网的 Anki Plus 手机自动同步（免配对码）"));
        m_delete = new QPushButton(QStringLiteral("删除牌组"), detailPanel);
        m_delete->setObjectName(QStringLiteral("danger"));
        m_delete->setCursor(Qt::PointingHandCursor);
        actions->addWidget(m_startReview);
        actions->addWidget(m_customStudy);
        actions->addWidget(m_addNote);
        actions->addWidget(m_imageOcclusion);
        actions->addWidget(m_browse);
        actions->addWidget(m_deckOptions);
        actions->addWidget(m_notetypes);
        actions->addWidget(m_stats);
        actions->addWidget(m_lansyncBtn);
        actions->addStretch(1);
        actions->addWidget(m_delete);
        detailLayout->addLayout(actions);

        bodyLayout->addWidget(deckPanel);
        bodyLayout->addWidget(detailPanel, 1);
        layout->addWidget(body, 1);

        // page 1: reviewer
        m_reviewer = new ReviewerView(backend, this);
        m_reviewer->setMediaDirectory(collectionDir() + QStringLiteral("/media"));
        // page 2: card browser
        m_browser = new BrowserView(backend, this);
        m_browser->setMediaDirectory(collectionDir() + QStringLiteral("/media"));
        m_stack = new QStackedWidget(this);
        m_stack->addWidget(browserPage);
        m_stack->addWidget(m_reviewer);
        m_stack->addWidget(m_browser);
        setCentralWidget(m_stack);

        connect(m_add, &QPushButton::clicked, this, &MainWindow::addDeck);
        connect(m_newName, &QLineEdit::returnPressed, this, &MainWindow::addDeck);
        connect(m_import, &QPushButton::clicked, this, &MainWindow::importApkg);
        connect(m_export, &QPushButton::clicked, this, &MainWindow::exportApkg);
        connect(m_addNote, &QPushButton::clicked, this, [this]() {
            AddNoteDialog dialog(m_backend, this);
            const int result = dialog.exec();
            // frozen-field mode keeps the dialog open after saving, so notes
            // can exist even when it was closed without accept()
            if (result == QDialog::Accepted || dialog.addedCount() > 0) {
                refresh();
            }
        });
        connect(m_imageOcclusion, &QPushButton::clicked, this, [this]() {
            const qint64 deckId = selectedDeckId();
            if (deckId <= 0) {
                QMessageBox::information(this, QStringLiteral("图像遮挡"),
                                         QStringLiteral("先选择一个牌组。"));
                return;
            }
            ImageOcclusionDialog dialog(m_backend, deckId, this);
            if (dialog.exec() == QDialog::Accepted) {
                refresh();
            }
        });
        connect(m_startReview, &QPushButton::clicked, this, &MainWindow::startSelectedDeck);
        connect(m_customStudy, &QPushButton::clicked, this,
                [this]() { openCustomStudyFor(m_decks->currentItem()); });
        connect(m_deckOptions, &QPushButton::clicked, this, &MainWindow::showDeckOptions);
        connect(m_notetypes, &QPushButton::clicked, this, [this]() {
            NotetypeManagerDialog dialog(m_backend, this);
            dialog.exec();
        });
        connect(m_stats, &QPushButton::clicked, this, [this]() {
            StatsDialog dialog(m_backend, QString(), this);
            dialog.exec();
        });
        connect(m_lansyncBtn, &QPushButton::clicked, this, [this]() {
            LanSyncDialog dialog(m_backend, m_lansync, this);
            dialog.exec();
        });
        connect(m_delete, &QPushButton::clicked, this, &MainWindow::deleteCurrentDeck);
        connect(m_browse, &QPushButton::clicked, this, [this]() {
            m_stack->setCurrentWidget(m_browser);
            m_browser->browse(QStringLiteral("deck:*"));
        });
        connect(m_tools, &QPushButton::clicked, this, [this]() {
            AddonToolsDialog dialog(m_backend, this);
            connect(&dialog, &AddonToolsDialog::changed, this, &MainWindow::refresh);
            dialog.exec();
        });
        connect(m_settings, &QPushButton::clicked, this, [this, browserPage]() {
            SettingsDialog dialog(this);
            dialog.exec();
            browserPage->setStyleSheet(deckPageStyleSheet());
            startAnkiConnectServer(); // picks up enable/port changes at once
        });
        connect(m_browser, &BrowserView::finished, this, [this]() {
            m_stack->setCurrentIndex(0);
        });
        m_decks->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_decks, &QListWidget::customContextMenuRequested,
                this, &MainWindow::onDeckContextMenu);
        connect(m_decks, &QListWidget::currentItemChanged, this,
                [this](QListWidgetItem *, QListWidgetItem *) { updateDetail(); });
        connect(m_decks, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
            startDeck(item);
        });
        connect(m_reviewer, &ReviewerView::finished, this, [this]() {
            m_stack->setCurrentIndex(0);
            refresh();
        });
        // B28 · a tag chip opens the browser filtered by that tag.
        connect(m_reviewer, &ReviewerView::tagClicked, this, [this](const QString &query) {
            m_stack->setCurrentWidget(m_browser);
            // 用户主动点的标签，算一次搜索，进「最近搜索」。
            m_browser->search(query);
        });
        // B36 · 复习中按 `O`：打开当前牌组的选项面板（与牌组页同一入口）。
        connect(m_reviewer, &ReviewerView::deckOptionsRequested, this, [this](qint64 deckId) {
            if (deckId <= 0) {
                return;
            }
            DeckOptionsDialog dialog(m_backend, deckId, this);
            dialog.exec();
        });
        // B38 · 复习中 Ctrl+Alt+E：把当前笔记字段带进新增笔记对话框。
        connect(m_reviewer, &ReviewerView::copyNoteRequested, this,
                [this](qint64 notetypeId, const QStringList &fields) {
                    AddNoteDialog dialog(m_backend, this);
                    dialog.prefill(notetypeId, fields);
                    dialog.exec();
                    if (dialog.addedCount() > 0) {
                        refresh();
                    }
                });
        // B41 · 复习中按 `E`：编辑当前笔记字段（保存走 notes update_notes）。
        connect(m_reviewer, &ReviewerView::editNoteRequested, this, [this](qint64 noteId) {
            EditNoteDialog dialog(m_backend, noteId, this);
            dialog.exec();
        });

        // Long backend jobs (import/export) run off the UI thread; poll the
        // backend's localized progress text while they run.
        m_progressTimer = new QTimer(this);
        m_progressTimer->setInterval(400);
        connect(m_progressTimer, &QTimer::timeout, this, [this]() {
            QString error;
            const QString text = m_backend->latestProgress(&error);
            if (error.isEmpty() && !text.isEmpty() && m_progressDialog) {
                m_progressDialog->setLabelText(text);
            }
        });

        // B25: Corner Review evaluates its policy on a coarse tick; the
        // interval/max-per-day guards live in addons::cornerDue.
        m_cornerTimer = new QTimer(this);
        m_cornerTimer->setInterval(30 * 1000);
        connect(m_cornerTimer, &QTimer::timeout, this, &MainWindow::onCornerTick);
        m_cornerTimer->start();

        startLanSync();
        refresh();
        startAnkiConnectServer();
    }

private:
    /// B20/B21 · 零配置局域网同步：启动即运行（lansync/enabled 默认开）。
    /// 发现/自动配对/60s 轮次全部在 LanSyncNode 内部，UI 只读状态。
    void startLanSync()
    {
        const QString enabledKey = QStringLiteral("lansync/enabled");
        QSettings preferences(QStringLiteral("PT123123"), QStringLiteral("Anki Qt"));
        if (!preferences.value(enabledKey, true).toBool()) {
            return;
        }
        m_lansync = new lansync::LanSyncNode(this);
        m_lansync->setBackend(m_backend);
        // §12 同网段信任直连默认开（与 gpui / Android 一致）。关掉后立刻回到
        // 只接受配对设备的 v2 行为；设置项存在同一份 QSettings 里。
        m_lansync->setDirectMode(preferences.value(QStringLiteral("lansync/direct"), true).toBool());
        QString error;
        if (!m_lansync->start(collectionDir(), 5600, &error)) {
            statusBar()->showMessage(error, 8000);
            m_lansync->deleteLater();
            m_lansync = nullptr;
        }
    }

private:
    /// B15 · AnkiConnect local API. Restarts itself from the current settings
    /// (app startup and after every settings-accept); a listen failure only
    /// surfaces as a status-bar notice, it never blocks the app.
    void startAnkiConnectServer()
    {
        if (m_ankiConnect) {
            m_ankiConnect->stop();
            m_ankiConnect->deleteLater();
            m_ankiConnect = nullptr;
        }
        if (!SettingsDialog::ankiConnectEnabled()) {
            statusBar()->showMessage(QStringLiteral("AnkiConnect 已关闭"), 4000);
            return;
        }
        m_ankiConnect = new AnkiConnectServer(m_backend,
                                              static_cast<quint16>(SettingsDialog::ankiConnectPort()),
                                              this);
        QString error;
        if (!m_ankiConnect->start(&error)) {
            statusBar()->showMessage(error, 8000);
            m_ankiConnect->deleteLater();
            m_ankiConnect = nullptr;
            return;
        }
        statusBar()->showMessage(
            QStringLiteral("AnkiConnect：127.0.0.1:%1").arg(m_ankiConnect->port()), 4000);
    }

    qint64 selectedDeckId() const
    {
        QListWidgetItem *item = m_decks->currentItem();
        return item ? item->data(Qt::UserRole).toLongLong() : 0;
    }

    void updateDetail()
    {
        QListWidgetItem *item = m_decks->currentItem();
        const bool hasDeck = item != nullptr;
        m_detailTitle->setText(hasDeck ? item->text() : QStringLiteral("还没有牌组"));
        m_detailHint->setText(hasDeck
            ? QStringLiteral("双击左侧牌组，或点「开始复习」进入学习。")
            : QStringLiteral("在左下角输入名字，新建第一个牌组。"));
        if (hasDeck && !item->text().isEmpty()) {
            const QString name = item->text();
            m_deckBadge->setText(name.left(name.at(0).isHighSurrogate() && name.size() > 1 ? 2 : 1));
        } else {
            m_deckBadge->setText(QStringLiteral("—"));
        }
        m_infoDeckCount->setText(QString::number(m_decks->count()));

        QueuedCards queued;
        bool countsKnown = false;
        if (hasDeck) {
            QString error;
            // Selecting a deck sets it as the collection's current deck, which
            // is also what double-clicking does; the counts then describe the
            // queue the user is about to study.
            if (m_backend->setCurrentDeck(item->data(Qt::UserRole).toLongLong(), &error)) {
                queued = m_backend->getQueuedCards(1, false, &error);
                countsKnown = error.isEmpty();
            }
        }
        m_countNew->setText(countsKnown ? QString::number(queued.newCount) : QStringLiteral("—"));
        m_countLearning->setText(countsKnown ? QString::number(queued.learningCount) : QStringLiteral("—"));
        m_countReview->setText(countsKnown ? QString::number(queued.reviewCount) : QStringLiteral("—"));

        m_startReview->setEnabled(hasDeck);
        m_customStudy->setEnabled(hasDeck);
        m_addNote->setEnabled(hasDeck);
        m_imageOcclusion->setEnabled(hasDeck);
        m_browse->setEnabled(hasDeck);
        m_deckOptions->setEnabled(hasDeck);
        m_delete->setEnabled(hasDeck);
    }

    void refresh()
    {
        // B22: any data mutation is worth a LAN sync round (debounced inside).
        if (m_lansync) {
            m_lansync->noteLocalWrite();
        }
        const qint64 previous = selectedDeckId();
        m_decks->blockSignals(true);
        m_decks->clear();

        QString error;
        const auto decks = m_backend->deckNames(&error);
        for (const auto &deck : decks) {
            auto *item = new QListWidgetItem(deck.name, m_decks);
            item->setData(Qt::UserRole, deck.id);
        }
        if (m_decks->count() > 0) {
            int row = 0;
            for (int i = 0; i < m_decks->count(); ++i) {
                if (m_decks->item(i)->data(Qt::UserRole).toLongLong() == previous) {
                    row = i;
                    break;
                }
            }
            m_decks->setCurrentRow(row);
        }
        m_decks->blockSignals(false);

        m_pageSubtitle->setText(QStringLiteral("共 %1 个牌组 · 双击牌组直接开始复习")
                                    .arg(static_cast<int>(decks.size())));
        updateDetail();

        if (!error.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("读取牌组失败：%1").arg(error));
            return;
        }
        statusBar()->showMessage(QStringLiteral("牌组 %1 个 · backend %2")
                                     .arg(static_cast<int>(decks.size()))
                                     .arg(m_backend->buildhash()));
    }

    void startDeck(QListWidgetItem *item)
    {
        if (!item) {
            return;
        }
        if (m_reviewer->start(item->data(Qt::UserRole).toLongLong())) {
            m_stack->setCurrentWidget(m_reviewer);
        }
    }

    void startSelectedDeck()
    {
        startDeck(m_decks->currentItem());
    }

    /// B56 · 自定义学习。额度模式只刷新计数；筛选牌组模式创建后直接进入学习。
    void openCustomStudyFor(QListWidgetItem *item)
    {
        if (!item) {
            return;
        }
        const qint64 deckId = item->data(Qt::UserRole).toLongLong();
        QString error;
        if (m_backend->deckIsFiltered(deckId, &error)) {
            QMessageBox::information(
                this, QStringLiteral("自定义学习"),
                QStringLiteral("自定义学习只能在普通牌组上使用。\n"
                               "筛选牌组请在右键菜单里重建或清空。"));
            return;
        }
        CustomStudyDialog dialog(m_backend, deckId, item->text(), this);
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }
        refresh();
        const qint64 created = dialog.createdDeckId();
        if (created <= 0) {
            statusBar()->showMessage(QStringLiteral("已调整今日学习额度"), 4000);
            return;
        }
        for (int row = 0; row < m_decks->count(); ++row) {
            if (m_decks->item(row)->data(Qt::UserRole).toLongLong() == created) {
                m_decks->setCurrentRow(row);
                startDeck(m_decks->item(row));
                break;
            }
        }
    }

    void showDeckOptions()
    {
        QListWidgetItem *item = m_decks->currentItem();
        if (!item) {
            return;
        }
        DeckOptionsDialog dialog(m_backend, item->data(Qt::UserRole).toLongLong(), this);
        dialog.exec();
    }

    void deleteCurrentDeck()
    {
        QListWidgetItem *item = m_decks->currentItem();
        if (item) {
            deleteDeck(item);
        }
    }

    void addDeck()
    {
        const QString name = m_newName->text().trimmed();
        if (name.isEmpty()) {
            return;
        }
        QString error;
        const qint64 id = m_backend->addDeck(name, &error);
        if (id <= 0) {
            QMessageBox::warning(this, QStringLiteral("新建牌组"),
                                 error.isEmpty() ? QStringLiteral("失败") : error);
            return;
        }
        m_newName->clear();
        refresh();
    }

    void openFilteredDeckDialog()
    {
        FilteredDeckDialog dialog(m_backend, this);
        if (dialog.exec() == QDialog::Accepted) {
            refresh();
            const qint64 created = dialog.createdDeckId();
            for (int i = 0; i < m_decks->count(); ++i) {
                if (m_decks->item(i)->data(Qt::UserRole).toLongLong() == created) {
                    m_decks->setCurrentRow(i);
                    break;
                }
            }
        }
    }

    void onDeckContextMenu(const QPoint &pos)
    {
        QListWidgetItem *item = m_decks->itemAt(pos);
        if (!item) {
            return;
        }
        const qint64 deckId = item->data(Qt::UserRole).toLongLong();
        QString filterError;
        const bool filtered = m_backend->deckIsFiltered(deckId, &filterError);

        QMenu menu(this);
        QAction *studyAction = menu.addAction(QStringLiteral("开始复习"));
        QAction *customAction = nullptr;
        if (!filtered) {
            customAction = menu.addAction(QStringLiteral("自定义学习…"));
        }
        QAction *fsrsAction = menu.addAction(QStringLiteral("FSRS 学习量模拟器…"));
        QAction *newFilteredAction = menu.addAction(QStringLiteral("新建筛选牌组…"));
        menu.addSeparator();
        QAction *renameAction = menu.addAction(QStringLiteral("重命名牌组…"));
        QAction *moveAction = menu.addAction(QStringLiteral("移动到…"));
        QAction *unburyAction = menu.addAction(QStringLiteral("取消该牌组卡片的埋藏"));
        QAction *exportAction = menu.addAction(QStringLiteral("导出此牌组 .apkg…"));
        QAction *rebuildAction = nullptr;
        QAction *emptyAction = nullptr;
        if (filtered) {
            menu.addSeparator();
            rebuildAction = menu.addAction(QStringLiteral("重建筛选牌组"));
            emptyAction = menu.addAction(QStringLiteral("清空筛选牌组…"));
        }
        menu.addSeparator();
        QAction *optionsAction = menu.addAction(QStringLiteral("牌组选项…"));
        QAction *removeAction = menu.addAction(QStringLiteral("删除牌组"));
        QAction *chosen = menu.exec(m_decks->viewport()->mapToGlobal(pos));
        if (chosen == studyAction) {
            startDeck(item);
        } else if (chosen == customAction) {
            openCustomStudyFor(item);
        } else if (chosen == fsrsAction) {
            FsrsSimulatorDialog dialog(m_backend, deckId, item->text(), this);
            dialog.exec();
        } else if (chosen == newFilteredAction) {
            openFilteredDeckDialog();
        } else if (chosen == renameAction) {
            renameDeck(item);
        } else if (chosen == moveAction) {
            moveDeck(item);
        } else if (chosen == unburyAction) {
            unburyDeck(item);
        } else if (chosen == exportAction) {
            exportDeck(item);
        } else if (chosen == rebuildAction) {
            rebuildFilteredDeck(item);
        } else if (chosen == emptyAction) {
            emptyFilteredDeck(item);
        } else if (chosen == removeAction) {
            deleteDeck(item);
        } else if (chosen == optionsAction) {
            DeckOptionsDialog dialog(m_backend, deckId, this);
            dialog.exec();
        }
    }

    void renameDeck(QListWidgetItem *item)
    {
        if (!item) {
            return;
        }
        const qint64 deckId = item->data(Qt::UserRole).toLongLong();
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, QStringLiteral("重命名牌组"), QStringLiteral("新的牌组名："),
            QLineEdit::Normal, item->text(), &ok);
        if (!ok || name.trimmed().isEmpty() || name.trimmed() == item->text()) {
            return;
        }
        QString error;
        if (!m_backend->renameDeck(deckId, name.trimmed(), &error)) {
            QMessageBox::warning(this, QStringLiteral("重命名牌组"),
                                 error.isEmpty() ? QStringLiteral("失败") : error);
            return;
        }
        refresh();
    }

    void moveDeck(QListWidgetItem *item)
    {
        if (!item) {
            return;
        }
        const qint64 deckId = item->data(Qt::UserRole).toLongLong();
        const QString deckName = item->text();
        QString error;
        const auto decks = m_backend->deckNames(&error);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("移动牌组"), error);
            return;
        }
        QStringList names{QStringLiteral("（顶层）")};
        QVector<qint64> ids{0};
        for (const auto &deck : decks) {
            if (deck.id == deckId) {
                continue;
            }
            names << deck.name;
            ids << deck.id;
        }
        bool ok = false;
        const QString chosen = QInputDialog::getItem(
            this, QStringLiteral("移动牌组"), QStringLiteral("移到："), names, 0, false, &ok);
        if (!ok || chosen.isEmpty()) {
            return;
        }
        const int index = names.indexOf(chosen);
        if (index < 0 || index >= ids.size()) {
            return;
        }
        QString moveError;
        const qint64 changed = m_backend->reparentDecks({deckId}, ids.at(index), &moveError);
        if (changed < 0) {
            QMessageBox::warning(this, QStringLiteral("移动牌组"),
                                 moveError.isEmpty() ? QStringLiteral("失败") : moveError);
            return;
        }
        refresh();
        statusBar()->showMessage(
            QStringLiteral("已移动「%1」，影响 %2 条笔记").arg(deckName).arg(changed), 4000);
    }

    void unburyDeck(QListWidgetItem *item)
    {
        if (!item) {
            return;
        }
        const QString deckName = item->text();
        QString error;
        if (!m_backend->unburyDeck(item->data(Qt::UserRole).toLongLong(), &error)) {
            QMessageBox::warning(this, QStringLiteral("取消埋藏"),
                                 error.isEmpty() ? QStringLiteral("失败") : error);
            return;
        }
        refresh();
        statusBar()->showMessage(QStringLiteral("已取消「%1」中埋藏的卡片").arg(deckName), 4000);
    }

    void rebuildFilteredDeck(QListWidgetItem *item)
    {
        if (!item) {
            return;
        }
        const QString deckName = item->text();
        QString error;
        const qint64 count = m_backend->rebuildFilteredDeck(item->data(Qt::UserRole).toLongLong(),
                                                            &error);
        if (count < 0) {
            QMessageBox::warning(this, QStringLiteral("重建筛选牌组"),
                                 error.isEmpty() ? QStringLiteral("失败") : error);
            return;
        }
        refresh();
        statusBar()->showMessage(
            QStringLiteral("已重建「%1」，收进 %2 张卡").arg(deckName).arg(count), 4000);
    }

    void emptyFilteredDeck(QListWidgetItem *item)
    {
        if (!item) {
            return;
        }
        if (QMessageBox::question(
                this, QStringLiteral("清空筛选牌组"),
                QStringLiteral("清空「%1」，把卡片放回原牌组？").arg(item->text()),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes)
            != QMessageBox::Yes) {
            return;
        }
        QString error;
        if (!m_backend->emptyFilteredDeck(item->data(Qt::UserRole).toLongLong(), &error)) {
            QMessageBox::warning(this, QStringLiteral("清空筛选牌组"),
                                 error.isEmpty() ? QStringLiteral("失败") : error);
            return;
        }
        refresh();
    }

    void exportDeck(QListWidgetItem *item)
    {
        if (!item || m_jobThread.joinable()) {
            return;
        }
        const qint64 deckId = item->data(Qt::UserRole).toLongLong();
        QString suggested = item->text();
        suggested.replace(QStringLiteral("::"), QStringLiteral("-"));
        suggested.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")),
                          QStringLiteral("_"));
        if (!suggested.endsWith(QStringLiteral(".apkg"), Qt::CaseInsensitive)) {
            suggested += QStringLiteral(".apkg");
        }
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("导出牌组"), suggested,
            QStringLiteral("Anki 牌组包 (*.apkg)"));
        if (path.isEmpty()) {
            return;
        }

        setJobBusy(true, QStringLiteral("导出牌组"));
        m_jobThread = std::thread([this, path, deckId]() {
            QString jobError;
            const qint64 notes = m_backend->exportDeckApkg(path, deckId, &jobError);
            QMetaObject::invokeMethod(this, [this, jobError, notes, path]() {
                finishJob(jobError);
                if (jobError.isEmpty()) {
                    QMessageBox::information(
                        this, QStringLiteral("导出完成"),
                        QStringLiteral("已导出 %1 张笔记到\n%2")
                            .arg(notes)
                            .arg(QDir::toNativeSeparators(path)));
                }
            }, Qt::QueuedConnection);
        });
    }

    void deleteDeck(QListWidgetItem *item)
    {
        const qint64 id = item->data(Qt::UserRole).toLongLong();
        const QString name = item->text();
        if (SettingsDialog::confirmDeckDeletion()) {
            const QMessageBox::StandardButton reply = QMessageBox::question(
                this, QStringLiteral("删除牌组"),
                QStringLiteral("删除「%1」及其所有卡片？此操作不可撤销。").arg(name),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (reply != QMessageBox::Yes) {
                return;
            }
        }
        QString error;
        if (!m_backend->removeDeck(id, &error)) {
            QMessageBox::warning(this, QStringLiteral("删除牌组"),
                                 error.isEmpty() ? QStringLiteral("失败") : error);
            return;
        }
        refresh();
    }

public:
    /// Imports a package through the normal worker-thread path and shows the
    /// progress dialog. Used by the import button and by the command line,
    /// which passes a path so double-clicking an .apkg lands in the app.
    void importPackage(const QString &path)
    {
        if (m_jobThread.joinable() || path.isEmpty()) {
            return;
        }
        QString error;
        QByteArray options = m_backend->importApkgPresets(&error);
        if (!error.isEmpty()) {
            // Fall back to the backend's proto defaults rather than aborting.
            options.clear();
        }

        setJobBusy(true, QStringLiteral("导入"));
        m_jobThread = std::thread([this, path, options]() {
            QString jobError;
            const ImportLogCounts counts = m_backend->importApkg(path, options, &jobError);
            QMetaObject::invokeMethod(this, [this, jobError, counts]() {
                finishJob(jobError);
                if (jobError.isEmpty()) {
                    refresh();
                    QMessageBox::information(this, QStringLiteral("导入完成"),
                                             QStringLiteral("新增 %1 · 更新 %2 · 重复 %3 · 其他 %4")
                                                 .arg(counts.newNotes)
                                                 .arg(counts.updated)
                                                 .arg(counts.duplicate)
                                                 .arg(counts.total() - counts.newNotes
                                                          - counts.updated - counts.duplicate));
                }
            }, Qt::QueuedConnection);
        });
    }

    ~MainWindow() override
    {
        // The window owns the worker thread; join before members die so the
        // queued completion is dropped instead of touching dead state.
        if (m_jobThread.joinable()) {
            m_jobThread.join();
        }
    }

    /// Opens the reviewer on deckId. Reached from the command line
    /// (`--review <deck id>`), which gives a deterministic way to land on a
    /// card without driving the UI.
    bool startReview(qint64 deckId)
    {
        if (!m_reviewer->start(deckId)) {
            return false;
        }
        m_stack->setCurrentWidget(m_reviewer);
        return true;
    }

private slots:
    void onCornerTick()
    {
        const addons::CornerPolicy policy = SettingsDialog::cornerPolicy();
        if (!policy.enabled) {
            return;
        }
        const QDateTime now = QDateTime::currentDateTime();
        const int today = now.date().dayOfYear();
        if (m_cornerDay != today) {
            m_cornerDay = today;
            m_cornerShownToday = 0;
            m_cornerLastMs = 0;
        }
        // Pause while the user is already in the full reviewer.
        if (!addons::cornerDue(policy, now.time().hour(), m_cornerShownToday,
                               m_stack->currentWidget() == m_reviewer)) {
            return;
        }
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (m_cornerLastMs > 0
            && nowMs - m_cornerLastMs < static_cast<qint64>(policy.intervalMin) * 60 * 1000) {
            return;
        }
        QListWidgetItem *item = m_decks->currentItem();
        const qint64 deckId = item ? item->data(Qt::UserRole).toLongLong() : 0;
        if (deckId <= 0 || (m_cornerWindow && m_cornerWindow->isVisible())) {
            return;
        }
        if (!m_cornerWindow) {
            m_cornerWindow = new CornerReviewWindow(m_backend, this);
        }
        if (m_cornerWindow->pop(deckId, collectionDir() + QStringLiteral("/media"))) {
            m_cornerLastMs = nowMs;
            ++m_cornerShownToday;
        }
    }

    void importApkg()
    {
        if (m_jobThread.joinable()) {
            return;
        }
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("导入 Anki 牌组包"), QString(),
            QStringLiteral("Anki 牌组包 (*.apkg *.colpkg);;所有文件 (*)"));
        if (path.isEmpty()) {
            return;
        }
        importPackage(path);
    }

    void exportApkg()
    {
        if (m_jobThread.joinable()) {
            return;
        }
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("导出牌组备份"),
            QStringLiteral("anki-qt-backup.apkg"), QStringLiteral("Anki 牌组包 (*.apkg)"));
        if (path.isEmpty()) {
            return;
        }

        setJobBusy(true, QStringLiteral("导出"));
        m_jobThread = std::thread([this, path]() {
            QString jobError;
            const qint64 notes = m_backend->exportApkg(path, &jobError);
            QMetaObject::invokeMethod(this, [this, jobError, notes, path]() {
                finishJob(jobError);
                if (jobError.isEmpty()) {
                    QMessageBox::information(this, QStringLiteral("导出完成"),
                                             QStringLiteral("已导出 %1 张笔记到\n%2")
                                                 .arg(notes)
                                                 .arg(QDir::toNativeSeparators(path)));
                }
            }, Qt::QueuedConnection);
        });
    }

    void setJobBusy(bool busy, const QString &label)
    {
        m_import->setEnabled(!busy);
        m_export->setEnabled(!busy);
        m_add->setEnabled(!busy);
        if (busy) {
            m_progressDialog = new QProgressDialog(QStringLiteral("%1中…").arg(label),
                                                   QStringLiteral("中止"), 0, 0, this);
            m_progressDialog->setWindowTitle(label);
            m_progressDialog->setWindowModality(Qt::WindowModal);
            m_progressDialog->setMinimumDuration(0);
            // The backend only checks this flag between notes, so the job
            // stops at the next opportunity, not instantly.
            connect(m_progressDialog, &QProgressDialog::canceled, this, [this]() {
                m_backend->setWantsAbort(nullptr);
            });
            m_progressTimer->start();
        }
    }

    void finishJob(const QString &error)
    {
        if (m_progressDialog) {
            m_progressDialog->reset();
            m_progressDialog->deleteLater();
            m_progressDialog = nullptr;
        }
        m_progressTimer->stop();
        if (m_jobThread.joinable()) {
            m_jobThread.join();
        }
        m_import->setEnabled(true);
        m_export->setEnabled(true);
        m_add->setEnabled(true);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("操作失败"), error);
        }
    }

private:
    AnkiBackend *m_backend;
    QStackedWidget *m_stack = nullptr;
    ReviewerView *m_reviewer = nullptr;
    BrowserView *m_browser = nullptr;
    QListWidget *m_decks = nullptr;
    QLabel *m_pageSubtitle = nullptr;
    QLabel *m_detailTitle = nullptr;
    QLabel *m_detailHint = nullptr;
    QLabel *m_deckBadge = nullptr;
    QLabel *m_infoDeckCount = nullptr;
    QLabel *m_countNew = nullptr;
    QLabel *m_countLearning = nullptr;
    QLabel *m_countReview = nullptr;
    QLineEdit *m_newName = nullptr;
    QPushButton *m_add = nullptr;
    QPushButton *m_import = nullptr;
    QPushButton *m_export = nullptr;
    QPushButton *m_browse = nullptr;
    QPushButton *m_addNote = nullptr;
    QPushButton *m_imageOcclusion = nullptr;
    QPushButton *m_tools = nullptr;
    QPushButton *m_settings = nullptr;
    QPushButton *m_startReview = nullptr;
    QPushButton *m_customStudy = nullptr;
    QPushButton *m_deckOptions = nullptr;
    QPushButton *m_notetypes = nullptr;
    QPushButton *m_stats = nullptr;
    QPushButton *m_lansyncBtn = nullptr;
    QPushButton *m_delete = nullptr;
    QTimer *m_progressTimer = nullptr;
    QTimer *m_cornerTimer = nullptr;
    CornerReviewWindow *m_cornerWindow = nullptr;
    qint64 m_cornerLastMs = 0;
    int m_cornerDay = -1;
    int m_cornerShownToday = 0;
    QProgressDialog *m_progressDialog = nullptr;
    AnkiConnectServer *m_ankiConnect = nullptr;
    lansync::LanSyncNode *m_lansync = nullptr;
    std::thread m_jobThread;
};

#ifdef Q_OS_WIN
namespace {
/// 单实例互斥（从 gpui 移植）：命名互斥体活到进程退出，句柄故意不关。
/// 创建失败就放行——锁本身坏掉不该拦着用户复习。
bool acquireSingleInstanceLock()
{
    HANDLE handle = CreateMutexW(nullptr, TRUE, L"Global\\anki-qt-single-instance");
    if (!handle) {
        return true;
    }
    return GetLastError() != ERROR_ALREADY_EXISTS;
}
} // namespace
#endif

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("anki-qt"));
    app.setWindowIcon(QIcon(QStringLiteral(":/app.ico")));

#ifdef Q_OS_WIN
    if (!acquireSingleInstanceLock()) {
        QMessageBox::information(nullptr, QStringLiteral("anki-qt"),
                                 QStringLiteral("anki-qt 已经在运行了。"));
        return 0;
    }
#endif

    auto backend = std::make_unique<AnkiBackend>();
    QString error;
    if (!backend->load(backendDllPath(), &error)) {
        QMessageBox::critical(nullptr, QStringLiteral("后端加载失败"), error);
        return 2;
    }

    const QString dir = collectionDir();
    if (!backend->start(dir + QStringLiteral("/collection.anki2"),
                        dir + QStringLiteral("/media"),
                        dir + QStringLiteral("/media.db"),
                        &error)) {
        QMessageBox::critical(nullptr, QStringLiteral("牌库打开失败"), error);
        return 3;
    }

    MainWindow window(backend.get());
    window.show();

    const QStringList arguments = app.arguments();
    if (arguments.size() > 2 && arguments.at(1) == QLatin1String("--review")) {
        bool ok = false;
        const qint64 deckId = arguments.at(2).toLongLong(&ok);
        if (ok) {
            QTimer::singleShot(0, &window, [&window, deckId]() { window.startReview(deckId); });
        }
    } else if (arguments.size() > 1 && QFileInfo::exists(arguments.at(1))) {
        const QString package = arguments.at(1);
        QTimer::singleShot(0, &window, [&window, package]() { window.importPackage(package); });
    }

    const int result = app.exec();
    backend->shutdown();
    return result;
}
