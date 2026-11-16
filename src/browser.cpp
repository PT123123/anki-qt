#include "browser.h"

#include "anki_backend.h"
#include "audio_player.h"
#include "card_host.h"
#include "cardinfo.h"
#include "cardlink.h"

#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

// Default card columns (BrowserDefaults.CARD_COLUMNS in the official pylib);
// the table headers mirror them in the UI language.
const char *const kDefaultColumns[] = {"noteFld", "template", "cardDue", "deck"};
const char *const kColumnNames[] = {"排序字段", "模板", "到期", "牌组"};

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
    m_status = new QLabel(top);
    topLayout->addWidget(m_back);
    topLayout->addWidget(m_search, 1);
    topLayout->addWidget(m_searchButton);
    topLayout->addWidget(m_status);
    layout->addWidget(top);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels({QStringLiteral("排序字段"), QStringLiteral("模板"),
                                        QStringLiteral("到期"), QStringLiteral("牌组")});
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
    if (!m_backend->setActiveBrowserColumns(
            {QStringLiteral("noteFld"), QStringLiteral("template"),
             QStringLiteral("cardDue"), QStringLiteral("deck")},
            &error)) {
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
        + QStringLiteral("</script></body></html>");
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
