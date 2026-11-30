#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

class AnkiBackend;

/// B32 · 复习器的笔记级动作（对齐 anki-gpui 的 `*` 标记笔记、`=` 埋藏笔记、
/// `!` 暂停笔记、Ctrl+Shift+D 设置到期日）。gpui 走的是同一套 protobuf 服务，
/// 只是把作用域从「当前卡」换成「整条笔记」：
///  - 标记 = 给笔记加官方 `marked` 标签（浏览器行色、搜索 marked 都认它）；
///  - 埋藏 / 挂起 = bury_or_suspend_cards 带上 note_ids，由 rslib 展开成该笔记的全部卡片；
///  - 恢复 = restore_buried_and_suspended_cards 只动埋藏/挂起的卡。
/// 这里不碰 DB schema、不碰 rslib，也不新增 service 编号（用的是已有的 13/14、13/12、45/7、45/8）。
namespace reviewactions {

/// 官方「标记」标签名。Anki 的标签不区分大小写。
QString markedTag();

/// tags 里是否已有 marked（大小写不敏感；`unmarked` 不算）。
bool noteIsMarked(const QStringList &tags);

/// 切换整条笔记的标记。成功时 *nowMarked 是切换后的状态（已标记 → false）。
bool toggleNoteMarked(AnkiBackend *backend, qint64 noteId, bool *nowMarked, QString *error);

/// 埋藏整条笔记：当前卡与所有同胞一起离开今天的队列，明天回来（SchedBuried）。
bool buryNote(AnkiBackend *backend, qint64 noteId, QString *error);

/// 挂起整条笔记的全部卡片。
bool suspendNote(AnkiBackend *backend, qint64 noteId, QString *error);

/// 这条笔记的卡片是否全部处于挂起状态（决定菜单显示「挂起」还是「恢复」）。
/// 没有卡片时返回 false 并写错误。
bool noteIsSuspended(AnkiBackend *backend, qint64 noteId, bool *suspended, QString *error);

/// 恢复整条笔记：只恢复挂起/埋藏过的卡，其他卡不动。
bool unsuspendNote(AnkiBackend *backend, qint64 noteId, QString *error);

/// 这条笔记的全部卡片 id（`nid:<noteId>` 搜索）。
QVector<qint64> noteCardIds(AnkiBackend *backend, qint64 noteId, QString *error);

} // namespace reviewactions
