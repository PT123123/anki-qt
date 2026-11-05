#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QMainWindow>
#include <QProgressDialog>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "anki_backend.h"
#include "browser.h"
#include "card_host.h"
#include "deckoptions.h"
#include "editor.h"
#include "reviewer.h"

#include <memory>
#include <thread>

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

} // namespace

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(AnkiBackend *backend, QWidget *parent = nullptr)
        : QMainWindow(parent), m_backend(backend)
    {
        setWindowTitle(QStringLiteral("Anki Qt"));
        resize(900, 600);

        // page 0: deck browser (deck list + sample card pane)
        auto *browserPage = new QWidget(this);
        auto *layout = new QVBoxLayout(browserPage);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *split = new QSplitter(Qt::Horizontal, browserPage);
        m_decks = new QListWidget(split);
        m_card = new CardHost(split);
        m_card->setMediaDirectory(collectionDir() + QStringLiteral("/media"));
        split->addWidget(m_decks);
        split->addWidget(m_card);
        split->setStretchFactor(0, 0);
        split->setStretchFactor(1, 1);
        layout->addWidget(split, 1);

        auto *row = new QWidget(browserPage);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(6, 6, 6, 6);
        m_newName = new QLineEdit(row);
        m_newName->setPlaceholderText(QStringLiteral("新牌组名"));
        m_add = new QPushButton(QStringLiteral("新建牌组"), row);
        m_import = new QPushButton(QStringLiteral("导入 apkg"), row);
        m_import->setToolTip(QStringLiteral("把 .apkg/.colpkg 牌组包导入当前牌库"));
        m_export = new QPushButton(QStringLiteral("导出备份"), row);
        m_export->setToolTip(QStringLiteral("全库导出为 .apkg（含调度与媒体）"));
        m_browse = new QPushButton(QStringLiteral("浏览卡片"), row);
        m_browse->setToolTip(QStringLiteral("搜索并预览所有卡片"));
        m_addNote = new QPushButton(QStringLiteral("添加卡片"), row);
        m_addNote->setToolTip(QStringLiteral("新建一张卡片"));
        rowLayout->addWidget(m_newName, 1);
        rowLayout->addWidget(m_add);
        rowLayout->addWidget(m_addNote);
        rowLayout->addWidget(m_import);
        rowLayout->addWidget(m_export);
        rowLayout->addWidget(m_browse);
        layout->addWidget(row);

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
            if (dialog.exec() == QDialog::Accepted) {
                refresh();
            }
        });
        connect(m_browse, &QPushButton::clicked, this, [this]() {
            m_stack->setCurrentWidget(m_browser);
            m_browser->browse(QStringLiteral("deck:*"));
        });
        connect(m_browser, &BrowserView::finished, this, [this]() {
            m_stack->setCurrentIndex(0);
        });
        m_decks->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_decks, &QListWidget::customContextMenuRequested,
                this, &MainWindow::onDeckContextMenu);
        connect(m_decks, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
            if (m_reviewer->start(item->data(Qt::UserRole).toLongLong())) {
                m_stack->setCurrentWidget(m_reviewer);
            }
        });
        connect(m_reviewer, &ReviewerView::finished, this, [this]() {
            m_stack->setCurrentIndex(0);
            refresh();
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

        refresh();

        m_card->setHtml(QStringLiteral(
            "<!doctype html><meta charset=\"utf-8\">"
            "<style>body{font-family:'Microsoft YaHei',sans-serif;margin:16px;color:#222}"
            ".card{border:1px solid #ddd;border-radius:8px;padding:16px;max-width:520px}"
            ".hint{color:#888;font-size:12px;margin-top:12px}</style>"
            "<div class=\"card\"><div style=\"font-size:20px\">示例卡面</div>"
            "<p>这块是 WebView2 渲染的内容区，真卡内容接上后端后替换这里。</p>"
            "<div class=\"hint\">左边的牌组列表仍是 Qt Widgets。</div></div>"));
    }

private:
    void refresh()
    {
        QString error;
        const auto decks = m_backend->deckNames(&error);
        m_decks->clear();
        for (const auto &deck : decks) {
            QListWidgetItem *item = new QListWidgetItem(deck.name, m_decks);
            item->setData(Qt::UserRole, deck.id);
        }
        if (!error.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("读取牌组失败：%1").arg(error));
            return;
        }
        statusBar()->showMessage(QStringLiteral("牌组 %1 个 · backend %2")
                                     .arg(static_cast<int>(decks.size()))
                                     .arg(m_backend->buildhash()));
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

    void onDeckContextMenu(const QPoint &pos)
    {
        QListWidgetItem *item = m_decks->itemAt(pos);
        if (!item) {
            return;
        }
        QMenu menu(this);
        QAction *removeAction = menu.addAction(QStringLiteral("删除牌组"));
        menu.addSeparator();
        QAction *optionsAction = menu.addAction(QStringLiteral("牌组选项…"));
        QAction *chosen = menu.exec(m_decks->viewport()->mapToGlobal(pos));
        if (chosen == removeAction) {
            deleteDeck(item);
        } else if (chosen == optionsAction) {
            DeckOptionsDialog dialog(m_backend, item->data(Qt::UserRole).toLongLong(), this);
            dialog.exec();
        }
    }

    void deleteDeck(QListWidgetItem *item)
    {
        const qint64 id = item->data(Qt::UserRole).toLongLong();
        const QString name = item->text();
        const QMessageBox::StandardButton reply = QMessageBox::question(
            this, QStringLiteral("删除牌组"),
            QStringLiteral("删除「%1」及其所有卡片？此操作不可撤销。").arg(name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes) {
            return;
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
    ~MainWindow() override
    {
        // The window owns the worker thread; join before members die so the
        // queued completion is dropped instead of touching dead state.
        if (m_jobThread.joinable()) {
            m_jobThread.join();
        }
    }

private slots:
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
    CardHost *m_card = nullptr;
    QLineEdit *m_newName = nullptr;
    QPushButton *m_add = nullptr;
    QPushButton *m_import = nullptr;
    QPushButton *m_export = nullptr;
    QPushButton *m_browse = nullptr;
    QPushButton *m_addNote = nullptr;
    QTimer *m_progressTimer = nullptr;
    QProgressDialog *m_progressDialog = nullptr;
    std::thread m_jobThread;
};

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("anki-qt"));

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
    const int result = app.exec();
    backend->shutdown();
    return result;
}
