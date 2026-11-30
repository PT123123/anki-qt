#pragma once

#include <QMap>
#include <QSettings>
#include <QString>
#include <QStringList>

#include <memory>

class AnkiBackend;

/// 保存搜索（官方 Anki 的 `savedFilters`）。
///
/// 存在集合的 config 表里，用的就是官方那个键名，所以桌面客户端、安卓版和
/// anki-qt 看到的是同一批保存搜索，同步时也一起走。
///
/// 读取走 `get_all_config` 而不是 `get_config_json`：后者在键不存在时会报错，
/// 而「还没保存过任何搜索」是正常状态，不该被当成失败。全量 config 表很小，
/// 浏览器又是低频操作，这点开销可以忽略。
class SavedSearchStore
{
public:
    explicit SavedSearchStore(AnkiBackend *backend);

    /// 名称 → 搜索串。集合里没有这个键时返回空表（不是错误）。
    QMap<QString, QString> load(QString *error) const;

    /// 新增或覆盖一条。名称或查询为空时失败。
    bool save(const QString &name, const QString &query, QString *error);

    /// 删掉一条；本来就不存在也算成功。
    bool remove(const QString &name, QString *error);

    /// collection config 表里的键名，与官方客户端一致。
    static QString configKey();

private:
    /// 把整张表写回 config。save/remove 都走它，保证键里的内容始终完整。
    bool writeAll(const QMap<QString, QString> &searches, QString *error) const;

    AnkiBackend *m_backend = nullptr;
};

/// 搜索历史：只留在本机偏好里，不进集合、不参与同步。
///
/// 最近使用优先，最多 30 条。同一个查询再次搜索会移到最前而不是新增一条；
/// 去重忽略大小写，因为 Anki 搜索本身不区分大小写。
class SearchHistory
{
public:
    static constexpr int kMaxEntries = 30;

    /// 默认存储：应用级偏好（用户配置目录里的 "Anki Qt"）。
    SearchHistory();

    /// 自定义存储：写进指定的 ini 文件。测试用临时文件，这样不会碰用户的偏好。
    explicit SearchHistory(const QString &iniPath);

    /// 按「最近使用在前」的顺序返回历史。
    QStringList load() const;

    /// 记一次搜索。空查询不记。
    void push(const QString &query);

    /// 清空历史。
    void clear();

    static QString settingsKey();

private:
    std::unique_ptr<QSettings> m_settings;
};
