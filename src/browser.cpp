#include "browser.h"

#include "addons.h"
#include "anki_backend.h"
#include "settings.h"
#include "audio_player.h"
#include "card_host.h"
#include "cardinfo.h"
#include "cardlink.h"
#include "notelink.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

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
    m_status = new QLabel(top);
    topLayout->addWidget(m_back);
    topLayout->addWidget(m_search, 1);
    topLayout->addWidget(m_searchButton);
    topLayout->addWidget(m_replace);
    topLayout->addWidget(m_status);
    layout->addWidget(top);

    m_table = new QTableWidget(this);
    const QStringList headers = activeColumnNames();
    m_table->setColumnCount(headers.size());
    m_table->setHorizontalHeaderLabels(headers);
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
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
    connect(m_searchButton, &QPushButton::clicked, this, [this]() { browse(m_search->text()); });
    connect(m_search, &QLineEdit::returnPressed, this, [this]() { browse(m_search->text()); });
    connect(m_replace, &QPushButton::clicked, this, &BrowserView::openFindReplace);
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

void BrowserView::setMediaDirectory(const QString &dir)
{
    m_card->setMediaDirectory(dir);
    m_audio->setMediaDirectory(dir);
}

void BrowserView::browse(const QString &query)
{
    m_search->setText(query);
    runSearch();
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
