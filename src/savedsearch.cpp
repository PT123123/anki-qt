#include "savedsearch.h"

#include "anki_backend.h"
#include "api.h"
#include "proto_wire.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSettings>

namespace {

/// 与 settings.cpp 同一组偏好（组织名 / 应用名）。
QString applicationScope()
{
    return QStringLiteral("Anki Qt");
}

/// generic.Json { bytes json = 1; } —— 取第一个 bytes 字段。
QByteArray jsonPayload(const QByteArray &reply, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == 1 && tag->second == 2) {
            return reader.readLengthDelimited().value_or(QByteArray());
        }
        if (!reader.skip(tag->second)) {
            break;
        }
    }
    if (error) {
        *error = QStringLiteral("config 响应里没有 json 字段");
    }
    return {};
}

} // namespace

SavedSearchStore::SavedSearchStore(AnkiBackend *backend)
    : m_backend(backend)
{
}

QString SavedSearchStore::configKey()
{
    // 官方客户端的键名，改了就和桌面版 / 安卓版对不上了。
    return QStringLiteral("savedFilters");
}

QMap<QString, QString> SavedSearchStore::load(QString *error) const
{
    QMap<QString, QString> out;
    if (error) {
        error->clear();
    }
    if (!m_backend) {
        if (error) {
            *error = QStringLiteral("后端未加载");
        }
        return out;
    }

    // generic.Empty —— get_all_config 不带参数。
    QByteArray reply;
    if (!m_backend->run(ankiapi::kServiceConfig, ankiapi::kConfigGetAllConfig,
                        QByteArray(), &reply, error)) {
        return out;
    }

    const QByteArray payload = jsonPayload(reply, error);
    if (error && !error->isEmpty()) {
        return out;
    }

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) {
            *error = QStringLiteral("config 内容不是合法的 JSON 对象");
        }
        return out;
    }

    const QJsonValue saved = document.object().value(configKey());
    if (!saved.isObject()) {
        // 还没保存过任何搜索：这是正常状态，不是错误。
        return out;
    }
    const QJsonObject savedObject = saved.toObject();
    for (auto it = savedObject.constBegin(); it != savedObject.constEnd(); ++it) {
        if (it.value().isString()) {
            out.insert(it.key(), it.value().toString());
        }
    }
    return out;
}

bool SavedSearchStore::writeAll(const QMap<QString, QString> &searches, QString *error) const
{
    QJsonObject object;
    for (auto it = searches.constBegin(); it != searches.constEnd(); ++it) {
        object.insert(it.key(), it.value());
    }
    const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);

    // SetConfigJsonRequest { string key = 1; bytes value_json = 2; bool undoable = 3; }
    QByteArray request;
    ankiwire::appendString(request, 1, configKey());
    ankiwire::appendBytes(request, 2, payload);
    ankiwire::appendBool(request, 3, false); // 保存搜索不进撤销栈

    QByteArray ignored;
    return m_backend->run(ankiapi::kServiceConfig, ankiapi::kConfigSetConfigJson,
                           request, &ignored, error);
}

bool SavedSearchStore::save(const QString &name, const QString &query, QString *error)
{
    const QString trimmedName = name.trimmed();
    const QString trimmedQuery = query.trimmed();
    if (trimmedName.isEmpty() || trimmedQuery.isEmpty()) {
        if (error) {
            *error = QStringLiteral("保存搜索需要名称和查询内容。");
        }
        return false;
    }

    QMap<QString, QString> all = load(error);
    if (error && !error->isEmpty()) {
        return false;
    }
    all.insert(trimmedName, trimmedQuery);
    return writeAll(all, error);
}

bool SavedSearchStore::remove(const QString &name, QString *error)
{
    QMap<QString, QString> all = load(error);
    if (error && !error->isEmpty()) {
        return false;
    }
    if (!all.contains(name)) {
        return true;
    }
    all.remove(name);
    return writeAll(all, error);
}

QString SearchHistory::settingsKey()
{
    return QStringLiteral("browser/searchHistory");
}

SearchHistory::SearchHistory()
    : m_settings(std::make_unique<QSettings>(QStringLiteral("PT123123"), applicationScope()))
{
}

SearchHistory::SearchHistory(const QString &iniPath)
    : m_settings(std::make_unique<QSettings>(iniPath, QSettings::IniFormat))
{
}

QStringList SearchHistory::load() const
{
    return m_settings->value(settingsKey()).toStringList();
}

void SearchHistory::push(const QString &query)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }

    QStringList entries = load();
    // 同一个查询只保留最新的一条，放在最前。搜索不区分大小写，所以去重也忽略大小写。
    for (int i = entries.size() - 1; i >= 0; --i) {
        if (entries.at(i).compare(trimmed, Qt::CaseInsensitive) == 0) {
            entries.removeAt(i);
        }
    }
    entries.prepend(trimmed);
    while (entries.size() > kMaxEntries) {
        entries.removeLast();
    }
    m_settings->setValue(settingsKey(), entries);
}

void SearchHistory::clear()
{
    m_settings->remove(settingsKey());
}
