#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

class AnkiBackend;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

/// 双链（笔记级 wikilink）。字段里写 `[[笔记首字段]]` 或 `[[笔记首字段|显示文字]]`，
/// 就能把两条笔记连起来；复习器的「双链关系」面板按标题解析出链与回链，
/// 点节点可以继续沿着链路走。
///
/// 与 B16 的 `[[卡片ID]]` 卡片链接并存：**纯数字目标算卡片链接**，由 cardlink.cpp
/// 负责（点开是那张卡片），这里只处理标题型目标，两套语义互不抢。
/// 字段文本本身不被改写，只在渲染出来的卡面上变成可点的链接。

struct NoteLink
{
    qint64 noteId = 0;
    QString title;   // 目标笔记的首字段
    QString preview; // 目标笔记的第二字段摘要
    bool outgoing = false; // 当前笔记 → 目标
    bool backlink = false; // 目标 → 当前笔记
};

/// 解析一段文本里的双链目标：去掉 `|别名`，按大小写不敏感去重。
/// 纯数字目标（`[[1793887430884]]`）被排除——那是卡片 ID 链接。
QStringList noteLinkTargets(const QString &text);
/// 对多个字段合并解析（一张笔记的所有字段）。
QStringList noteLinkTargets(const QStringList &fields);

/// 按标题找笔记：首字段精确匹配（忽略大小写）。找不到返回 0。
qint64 noteIdByTitle(AnkiBackend *backend, const QString &title, QString *error);

/// 当前笔记的链路图 = 出链（当前 → 目标）+ 回链（目标 → 当前）。
/// 出链最多 12 条、回链最多 100 条候选参与判定。
QVector<NoteLink> noteLinkGraph(AnkiBackend *backend, qint64 noteId, QString *error);

/// 卡面脚本：把 `[[标题]]` / `[[标题|别名]]` 变成可点的 `<a class="qt-notelink">`，
/// 点击 postMessage `{type:"anki-notelink", title:"…"}`（标题按字符串传）。
QString noteLinkMarkersScript();

/// 解码页面回传的消息。False 表示这不是双链消息。
bool decodeNoteLinkMessage(const QString &json, QString *title);

/// 双链关系面板：显示当前笔记的链路，点一条就跳到那条笔记的链路（可返回）。
class NoteLinkDialog : public QDialog
{
    Q_OBJECT

public:
    explicit NoteLinkDialog(AnkiBackend *backend, qint64 noteId, QWidget *parent = nullptr);

private slots:
    void followSelected();
    void goBack();

private:
    void loadNote(qint64 noteId);

    AnkiBackend *m_backend = nullptr;
    qint64 m_noteId = 0;
    QVector<qint64> m_history;
    QLabel *m_title = nullptr;
    QLabel *m_hint = nullptr;
    QListWidget *m_list = nullptr;
    QPushButton *m_back = nullptr;
};

/// 编辑器里的「插入笔记双链」：按标题搜一条笔记，插入 `[[标题]]`。
class NoteLinkPickerDialog : public QDialog
{
    Q_OBJECT

public:
    explicit NoteLinkPickerDialog(AnkiBackend *backend, QWidget *parent = nullptr);
    QString selectedTitle() const { return m_title; }

private slots:
    void runSearch();
    void acceptSelection();

private:
    AnkiBackend *m_backend = nullptr;
    QLineEdit *m_query = nullptr;
    QListWidget *m_results = nullptr;
    QStringList m_titles;
    QString m_title;
};
