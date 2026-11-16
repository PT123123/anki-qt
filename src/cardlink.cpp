#include "cardlink.h"

#include "anki_backend.h"

#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

QString cardLinkMarkersScript()
{
    return QStringLiteral(R"JS(
(function () {
  var style = document.createElement('style');
  style.textContent = ':where(.qt-cardlink) { color: #3978d4; text-decoration: underline; cursor: pointer; }';
  document.head.appendChild(style);

  var re = /\[\[(\d+)(?:\|([^\]]+))?\]\]/g;
  var root = document.getElementById('qa') || document.body;
  var walker = document.createTreeWalker(root, NodeFilter.SHOW_TEXT, null);
  var targets = [];
  while (walker.nextNode()) {
    var node = walker.currentNode;
    var parent = node.parentElement;
    if (parent && /^(SCRIPT|STYLE|A|TEXTAREA)$/.test(parent.tagName)) continue;
    if (re.test(node.nodeValue)) targets.push(node);
    re.lastIndex = 0;
  }
  targets.forEach(function (node) {
    var text = node.nodeValue;
    var frag = document.createDocumentFragment();
    var last = 0, m;
    re.lastIndex = 0;
    while ((m = re.exec(text))) {
      if (m.index > last) frag.appendChild(document.createTextNode(text.slice(last, m.index)));
      var link = document.createElement('a');
      link.className = 'qt-cardlink';
      link.href = '#';
      link.dataset.cardId = m[1];
      link.textContent = m[2] ? m[2].trim() : ('卡片 ' + m[1]);
      link.addEventListener('click', function (ev) {
        ev.preventDefault();
        ev.stopPropagation();
        if (window.chrome && window.chrome.webview) {
          window.chrome.webview.postMessage({type: 'anki-cardlink', cardId: this.dataset.cardId});
        }
      });
      frag.appendChild(link);
      last = m.index + m[0].length;
    }
    if (last < text.length) frag.appendChild(document.createTextNode(text.slice(last)));
    node.parentNode.replaceChild(frag, node);
  });
})();
)JS");
}

bool decodeCardLinkMessage(const QString &json, qint64 *cardId)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject object = doc.object();
    if (object.value(QStringLiteral("type")).toString() != QStringLiteral("anki-cardlink")) {
        return false;
    }
    // The page posts the id as a string; tolerate a number too, but only an
    // exact positive integer — never a truncated or fractional double.
    const QJsonValue value = object.value(QStringLiteral("cardId"));
    qint64 id = 0;
    bool ok = false;
    if (value.isString()) {
        id = value.toString().toLongLong(&ok);
    } else if (value.isDouble()) {
        const double raw = value.toDouble();
        id = static_cast<qint64>(raw);
        ok = raw == static_cast<double>(id);
    }
    if (!ok || id <= 0) {
        return false;
    }
    if (cardId) {
        *cardId = id;
    }
    return true;
}

QString cardLinkText(qint64 cardId)
{
    return QStringLiteral("[[%1]]").arg(cardId);
}

QString cardLinkSearchQuery(qint64 cardId)
{
    // The value must stay quoted: unquoted ( ) | are search-parser operators,
    // and only the quoted form reaches the regex engine with backslashes intact.
    return QStringLiteral("re:\"\\[\\[%1(\\|[^\\]]*)?\\]\\]\"").arg(cardId);
}

QString plainFieldLabel(const QString &html)
{
    QString text = html;
    text.replace(QRegularExpression(QStringLiteral("<br\\s*/?>"), QRegularExpression::CaseInsensitiveOption),
                 QStringLiteral(" "));
    text.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    text.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
    text.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    text.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    text.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    text.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    text = text.simplified();
    if (text.size() > 40) {
        text = text.left(40) + QStringLiteral("…");
    }
    return text;
}

namespace {

QString cardLabel(AnkiBackend *backend, qint64 cardId)
{
    QString error;
    const CardFullData full = backend->cardFull(cardId, &error);
    if (!error.isEmpty()) {
        return QString();
    }
    const NoteData note = backend->note(full.noteId, &error);
    if (!error.isEmpty()) {
        return QString();
    }
    return plainFieldLabel(note.fields.value(0));
}

} // namespace

QVector<CardBacklink> cardBacklinks(AnkiBackend *backend, qint64 cardId, QString *error)
{
    QVector<CardBacklink> out;
    const CardFullData self = backend->cardFull(cardId, error);
    if (!error->isEmpty()) {
        return out;
    }
    const QVector<qint64> noteIds = backend->searchNotes(cardLinkSearchQuery(cardId), error);
    if (!error->isEmpty()) {
        return out;
    }
    QStringList nidParts;
    for (qint64 noteId : noteIds) {
        if (noteId != self.noteId) {
            nidParts << QString::number(noteId);
        }
        if (nidParts.size() >= 100) {
            break;
        }
    }
    if (nidParts.isEmpty()) {
        return out;
    }
    const QVector<qint64> cardIds =
        backend->searchCards(QStringLiteral("nid:%1").arg(nidParts.join(QLatin1Char(','))), error);
    if (!error->isEmpty()) {
        return out;
    }
    for (qint64 id : cardIds) {
        if (id == cardId) {
            continue;
        }
        const QString label = cardLabel(backend, id);
        if (label.isEmpty()) {
            continue;
        }
        out.push_back({id, label});
        if (out.size() >= 12) {
            break;
        }
    }
    return out;
}

CardLinkPickerDialog::CardLinkPickerDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent), m_backend(backend)
{
    setWindowTitle(QStringLiteral("插入卡片链接"));
    resize(480, 360);

    auto *layout = new QVBoxLayout(this);
    m_query = new QLineEdit(this);
    m_query->setPlaceholderText(QStringLiteral("搜索卡片（与浏览器相同的搜索语法）"));
    layout->addWidget(m_query);

    m_results = new QListWidget(this);
    layout->addWidget(m_results, 1);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *cancel = new QPushButton(QStringLiteral("取消"), this);
    auto *insert = new QPushButton(QStringLiteral("插入"), this);
    insert->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(insert);
    layout->addLayout(buttons);

    connect(m_query, &QLineEdit::returnPressed, this, &CardLinkPickerDialog::runSearch);
    connect(m_results, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) { acceptSelection(); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(insert, &QPushButton::clicked, this, &CardLinkPickerDialog::acceptSelection);
}

void CardLinkPickerDialog::runSearch()
{
    const QString query = m_query->text().trimmed();
    if (query.isEmpty()) {
        return;
    }
    QString error;
    const QVector<qint64> ids = m_backend->searchCards(query, &error);
    m_results->clear();
    m_ids.clear();
    if (!error.isEmpty()) {
        m_results->addItem(QStringLiteral("搜索失败：%1").arg(error));
        return;
    }
    for (qint64 id : ids) {
        const QString label = cardLabel(m_backend, id);
        m_results->addItem(label.isEmpty() ? QStringLiteral("卡片 %1").arg(id) : label);
        m_ids.push_back(id);
        if (m_ids.size() >= 30) {
            break;
        }
    }
    if (m_ids.isEmpty()) {
        m_results->addItem(QStringLiteral("没有匹配的卡片"));
    }
}

void CardLinkPickerDialog::acceptSelection()
{
    const int row = m_results->currentRow();
    if (row < 0 || row >= m_ids.size()) {
        return;
    }
    m_selected = m_ids.at(row);
    accept();
}