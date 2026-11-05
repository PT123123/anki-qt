#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QMainWindow>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QWidget>

#include "anki_backend.h"
#include "card_host.h"
#include "reviewer.h"

#include <memory>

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
        rowLayout->addWidget(m_newName, 1);
        rowLayout->addWidget(m_add);
        layout->addWidget(row);

        // page 1: reviewer
        m_reviewer = new ReviewerView(backend, this);
        m_reviewer->setMediaDirectory(collectionDir() + QStringLiteral("/media"));
        m_stack = new QStackedWidget(this);
        m_stack->addWidget(browserPage);
        m_stack->addWidget(m_reviewer);
        setCentralWidget(m_stack);

        connect(m_add, &QPushButton::clicked, this, &MainWindow::addDeck);
        connect(m_newName, &QLineEdit::returnPressed, this, &MainWindow::addDeck);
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
        if (menu.exec(m_decks->viewport()->mapToGlobal(pos)) == removeAction) {
            deleteDeck(item);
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

private:
    AnkiBackend *m_backend;
    QStackedWidget *m_stack = nullptr;
    ReviewerView *m_reviewer = nullptr;
    QListWidget *m_decks = nullptr;
    CardHost *m_card = nullptr;
    QLineEdit *m_newName = nullptr;
    QPushButton *m_add = nullptr;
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
