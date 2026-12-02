#include "notelink.h"

#include "anki_backend.h"
#include "cardlink.h"

#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QVariant>
#include <QVBoxLayout>

namespace {

constexpr int kMaxOutgoing = 12;
constexpr int kMaxBacklinkCandidates = 100;
constexpr int kMaxLinksPerTarget = 4;

/// Anki 搜索里带空格的标题要加引号；引号本身要转义，否则整条查询被截断。
QString quotedSearch(const QString &title)
{
    QString escaped = title;
    escaped.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
    escaped.replace(QStringLiteral("\""), QStringLiteral("\\\""));
    return QStringLiteral("\"%1\"").arg(escaped);
}

bool sameTitle(const QString &left, const QString &right)
{
    return left.trimmed().compare(right.trimmed(), Qt::CaseInsensitive) == 0;
}

bool isDigits(const QString &text)
{
    if (text.isEmpty()) {
        return false;
    }
    for (const QChar &character : text) {
        if (!character.isDigit()) {
            return false;
        }
    }
    return true;
}

} // namespace

QStringList noteLinkTargets(const QString &text)
{
    QStringList targets;
    int cursor = 0;
    while (true) {
        const int start = text.indexOf(QStringLiteral("[["), cursor);
        if (start < 0) {
            break;
        }
        const int end = text.indexOf(QStringLiteral("]]"), start + 2);
        if (end < 0) {
            break;
        }
        QString raw = text.mid(start + 2, end - start - 2);
        const int pipe = raw.indexOf(QLatin1Char('|'));
        if (pipe >= 0) {
            raw = raw.left(pipe);
        }
        raw = raw.trimmed();
        cursor = end + 2;
        if (raw.isEmpty()) {
            continue;
        }
        // 纯数字目标是卡片 ID 链接（B16），不当作笔记标题解析。
        if (isDigits(raw)) {
            continue;
        }
        bool seen = false;
        for (const QString &known : targets) {
            if (known.compare(raw, Qt::CaseInsensitive) == 0) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            targets << raw;
        }
    }
    return targets;
}

QStringList noteLinkTargets(const QStringList &fields)
{
    QStringList targets;
    for (const QString &field : fields) {
        for (const QString &target : noteLinkTargets(field)) {
            bool seen = false;
            for (const QString &known : targets) {
                if (known.compare(target, Qt::CaseInsensitive) == 0) {
                    seen = true;
                    break;
                }
            }
            if (!seen) {
                targets << target;
            }
        }
    }
    return targets;
}

qint64 noteIdByTitle(AnkiBackend *backend, const QString &title, QString *error)
{
    if (!backend || title.trimmed().isEmpty()) {
        if (error && error->isEmpty()) {
            *error = QStringLiteral("标题为空");
        }
        return 0;
    }
    const QVector<qint64> candidates = backend->searchNotes(quotedSearch(title), error);
    if (error && !error->isEmpty()) {
        return 0;
    }
    for (qint64 noteId : candidates) {
        const NoteData note = backend->note(noteId, error);
        if (error && !error->isEmpty()) {
            return 0;
        }
        if (!note.fields.isEmpty() && sameTitle(note.fields.first(), title)) {
            return noteId;
        }
    }
    return 0;
}

QVector<NoteLink> noteLinkGraph(AnkiBackend *backend, qint64 noteId, QString *error)
{
    QVector<NoteLink> links;
    if (!backend) {
        if (error) {
            *error = QStringLiteral("没有后端");
        }
        return links;
    }
    const NoteData self = backend->note(noteId, error);
    if (error && !error->isEmpty()) {
        return links;
    }
    const QString title = self.fields.isEmpty() ? QString() : self.fields.first();

    // ---- 出链：当前笔记字段里的目标标题 ----
    for (const QString &target : noteLinkTargets(self.fields)) {
        if (links.size() >= kMaxOutgoing) {
            break;
        }
        const QVector<qint64> candidates = backend->searchNotes(quotedSearch(target), error);
        if (error && !error->isEmpty()) {
            return links;
        }
        int taken = 0;
        for (qint64 candidateId : candidates) {
            if (candidateId == noteId || taken >= kMaxLinksPerTarget) {
                continue;
            }
            const NoteData linked = backend->note(candidateId, error);
            if (error && !error->isEmpty()) {
                return links;
            }
            // 只认首字段与目标标题完全一致的笔记——搜索命中只是候选。
            if (linked.fields.isEmpty() || !sameTitle(linked.fields.first(), target)) {
                continue;
            }
            bool duplicate = false;
            for (const NoteLink &existing : links) {
                if (existing.noteId == candidateId) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) {
                continue;
            }
            links.push_back({candidateId, linked.fields.first(),
                             plainFieldLabel(linked.fields.value(1)), true, false});
            ++taken;
        }
    }

    // ---- 回链：提到当前标题并且确实是双链的笔记 ----
    if (!title.trimmed().isEmpty()) {
        const QVector<qint64> candidates = backend->searchNotes(quotedSearch(title), error);
        if (error && !error->isEmpty()) {
            return links;
        }
        int seen = 0;
        for (qint64 candidateId : candidates) {
            if (candidateId == noteId || seen >= kMaxBacklinkCandidates) {
                continue;
            }
            ++seen;
            const NoteData source = backend->note(candidateId, error);
            if (error && !error->isEmpty()) {
                return links;
            }
            bool linksToUs = false;
            for (const QString &target : noteLinkTargets(source.fields)) {
                if (sameTitle(target, title)) {
                    linksToUs = true;
                    break;
                }
            }
            if (!linksToUs) {
                continue;
            }
            bool existing = false;
            for (NoteLink &link : links) {
                if (link.noteId == candidateId) {
                    link.backlink = true;
                    existing = true;
                    break;
                }
            }
            if (existing) {
                continue;
            }
            links.push_back({candidateId, source.fields.isEmpty() ? QString() : source.fields.first(),
                             plainFieldLabel(source.fields.value(1)), false, true});
        }
    }
    return links;
}

QString noteLinkMarkersScript()
{
    return QStringLiteral(R"JS(
(function () {
  var style = document.createElement('style');
  style.textContent = ':where(.qt-notelink) { color: #2f8f6b; text-decoration: underline; cursor: pointer; }';
  document.head.appendChild(style);

  // 纯数字目标留给 cardLinkMarkersScript（[[卡片ID]]）；这里只排除“全是数字”
  // 的标题，像 [[2026 计划]] 这种以数字开头的标题仍然是笔记双链。
  var re = /\[\[([^\[\]|]+)(?:\|([^\]]*))?\]\]/g;
  var root = document.getElementById('qa') || document.body;
  var walker = document.createTreeWalker(root, NodeFilter.SHOW_TEXT, null);
  var targets = [];
  while (walker.nextNode()) {
    var node = walker.currentNode;
    var parent = node.parentElement;
    if (parent && /^(SCRIPT|STYLE|A|TEXTAREA)$/.test(parent.tagName)) continue;
    re.lastIndex = 0;
    if (re.test(node.nodeValue)) targets.push(node);
  }
  targets.forEach(function (node) {
    var text = node.nodeValue;
    var frag = document.createDocumentFragment();
    var last = 0, m;
    re.lastIndex = 0;
    while ((m = re.exec(text))) {
      var title = m[1].trim();
      if (!title || /^\d+$/.test(title)) continue;
      if (m.index > last) frag.appendChild(document.createTextNode(text.slice(last, m.index)));
      var link = document.createElement('a');
      link.className = 'qt-notelink';
      link.href = '#';
      link.dataset.title = title;
      link.textContent = (m[2] !== undefined && m[2].trim() !== '') ? m[2].trim() : title;
      link.addEventListener('click', function (ev) {
        ev.preventDefault();
        ev.stopPropagation();
        if (window.chrome && window.chrome.webview) {
          window.chrome.webview.postMessage({type: 'anki-notelink', title: this.dataset.title});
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

bool decodeNoteLinkMessage(const QString &json, QString *title)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject object = doc.object();
    if (object.value(QStringLiteral("type")).toString() != QStringLiteral("anki-notelink")) {
        return false;
    }
    const QString value = object.value(QStringLiteral("title")).toString().trimmed();
    if (value.isEmpty()) {
        return false;
    }
    if (title) {
        *title = value;
    }
    return true;
}

NoteLinkDialog::NoteLinkDialog(AnkiBackend *backend, qint64 noteId, QWidget *parent)
    : QDialog(parent), m_backend(backend), m_noteId(noteId)
{
    setWindowTitle(QStringLiteral("双链关系"));
    setObjectName(QStringLiteral("noteLinkDialog"));
    resize(520, 460);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 14);
    layout->setSpacing(10);

    m_title = new QLabel(this);
    m_title->setWordWrap(true);
    layout->addWidget(m_title);

    m_hint = new QLabel(QStringLiteral("点击一条可以继续沿着链路走。"), this);
    m_hint->setWordWrap(true);
    layout->addWidget(m_hint);

    m_list = new QListWidget(this);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setUniformItemSizes(true);
    layout->addWidget(m_list, 1);

    auto *buttons = new QHBoxLayout;
    m_back = new QPushButton(QStringLiteral("返回上一层"), this);
    m_back->setObjectName(QStringLiteral("secondary"));
    m_back->setCursor(Qt::PointingHandCursor);
    m_back->setEnabled(false);
    connect(m_back, &QPushButton::clicked, this, &NoteLinkDialog::goBack);
    buttons->addWidget(m_back);
    buttons->addStretch(1);
    auto *close = new QPushButton(QStringLiteral("关闭"), this);
    close->setObjectName(QStringLiteral("secondary"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(m_list, &QListWidget::itemClicked, this, &NoteLinkDialog::followSelected);
    connect(m_list, &QListWidget::itemActivated, this, &NoteLinkDialog::followSelected);

    loadNote(noteId);
}

void NoteLinkDialog::loadNote(qint64 noteId)
{
    m_noteId = noteId;
    m_list->clear();
    m_back->setEnabled(!m_history.isEmpty());

    QString error;
    const NoteData note = m_backend->note(noteId, &error);
    if (!error.isEmpty()) {
        m_title->setText(QStringLiteral("双链关系"));
        m_hint->setText(QStringLiteral("无法读取笔记：%1").arg(error));
        return;
    }
    const QString title = note.fields.isEmpty() ? QStringLiteral("（无标题）") : note.fields.first();
    m_title->setText(QStringLiteral("双链关系：%1").arg(title));

    const QVector<NoteLink> links = noteLinkGraph(m_backend, noteId, &error);
    if (!error.isEmpty()) {
        m_hint->setText(QStringLiteral("无法整理双链：%1").arg(error));
        return;
    }
    if (links.isEmpty()) {
        m_hint->setText(QStringLiteral("还没有 [[笔记名]] 关联。在字段里写 [[另一条笔记的首字段]] 就能连起来。"));
        return;
    }
    m_hint->setText(QStringLiteral("共 %1 条关联，点击一条继续沿着链路走。").arg(links.size()));
    for (const NoteLink &link : links) {
        QString relation;
        if (link.outgoing && link.backlink) {
            relation = QStringLiteral("当前笔记 ↔ %1").arg(link.title);
        } else if (link.outgoing) {
            relation = QStringLiteral("当前笔记 → %1").arg(link.title);
        } else {
            relation = QStringLiteral("%1 → 当前笔记").arg(link.title);
        }
        auto *item = new QListWidgetItem(relation, m_list);
        item->setData(Qt::UserRole, QVariant::fromValue<qlonglong>(link.noteId));
        item->setToolTip(link.preview);
        item->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
}

void NoteLinkDialog::followSelected()
{
    QListWidgetItem *item = m_list->currentItem();
    if (!item) {
        return;
    }
    const qint64 target = item->data(Qt::UserRole).toLongLong();
    if (target <= 0 || target == m_noteId) {
        return;
    }
    m_history.push_back(m_noteId);
    loadNote(target);
}

void NoteLinkDialog::goBack()
{
    if (m_history.isEmpty()) {
        return;
    }
    loadNote(m_history.takeLast());
}

NoteLinkPickerDialog::NoteLinkPickerDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent), m_backend(backend)
{
    setWindowTitle(QStringLiteral("插入笔记双链"));
    resize(480, 380);

    auto *layout = new QVBoxLayout(this);
    m_query = new QLineEdit(this);
    m_query->setPlaceholderText(QStringLiteral("按标题搜索笔记（与浏览器相同的搜索语法）"));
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

    connect(m_query, &QLineEdit::returnPressed, this, &NoteLinkPickerDialog::runSearch);
    connect(m_results, &QListWidget::itemDoubleClicked, this,
            &NoteLinkPickerDialog::acceptSelection);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(insert, &QPushButton::clicked, this, &NoteLinkPickerDialog::acceptSelection);
}

void NoteLinkPickerDialog::runSearch()
{
    const QString query = m_query->text().trimmed();
    if (query.isEmpty()) {
        return;
    }
    QString error;
    const QVector<qint64> ids = m_backend->searchNotes(query, &error);
    m_results->clear();
    m_titles.clear();
    if (!error.isEmpty()) {
        m_results->addItem(QStringLiteral("搜索失败：%1").arg(error));
        return;
    }
    for (qint64 id : ids) {
        const NoteData note = m_backend->note(id, &error);
        if (!error.isEmpty()) {
            m_results->addItem(QStringLiteral("搜索失败：%1").arg(error));
            return;
        }
        if (note.fields.isEmpty()) {
            continue;
        }
        m_results->addItem(plainFieldLabel(note.fields.first()));
        m_titles << note.fields.first();
        if (m_titles.size() >= 30) {
            break;
        }
    }
    if (m_titles.isEmpty()) {
        m_results->addItem(QStringLiteral("没有匹配的笔记"));
    } else {
        m_results->setCurrentRow(0);
    }
}

void NoteLinkPickerDialog::acceptSelection()
{
    const int row = m_results->currentRow();
    if (row < 0 || row >= m_titles.size()) {
        return;
    }
    m_title = m_titles.at(row);
    accept();
}
