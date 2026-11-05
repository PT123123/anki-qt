#include "card_ir_store.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace anki::ir {
namespace {

QString sha256Of(const QByteArray &data)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

} // namespace

CardIrStore::CardIrStore(const QString &collectionPath)
    : m_collectionPath(collectionPath)
{
}

QString CardIrStore::rootPath() const
{
    QFileInfo info(m_collectionPath);
    const QString dir = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    return QDir(dir).filePath(QStringLiteral("card_ir"));
}

QString CardIrStore::irPath(qint64 cardId) const
{
    return QDir(rootPath()).filePath(QStringLiteral("cards/%1.json").arg(cardId));
}

QString CardIrStore::assetPath(const QString &sha256) const
{
    return QDir(rootPath()).filePath(QStringLiteral("assets/%1").arg(sha256));
}

bool CardIrStore::hasIr(qint64 cardId) const
{
    return QFileInfo::exists(irPath(cardId));
}

bool CardIrStore::writeIr(qint64 cardId, const QByteArray &irJson, QString *error)
{
    const QString path = irPath(cardId);
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error) {
            *error = QStringLiteral("cannot create %1").arg(QFileInfo(path).absolutePath());
        }
        return false;
    }

    // Validate before writing: a broken IR must never reach the disk, because
    // the reviewer would then have to decide between rendering garbage and
    // falling back, and the fallback is the better answer.
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(irJson, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        if (error) {
            *error = QStringLiteral("refusing to store invalid IR: %1").arg(parseError.errorString());
        }
        return false;
    }
    if (!doc.isObject()) {
        if (error) {
            *error = QStringLiteral("refusing to store invalid IR: root is not an object");
        }
        return false;
    }
    const QString version = doc.object().value(QStringLiteral("ir_version")).toString();
    if (version != supportedIrVersion()) {
        if (error) {
            *error = QStringLiteral("refusing to store IR of version %1 (this build reads %2)")
                         .arg(version, supportedIrVersion());
        }
        return false;
    }

    // QSaveFile writes to a temporary file and renames it into place, so the
    // old file stays readable until the new one is complete.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = QStringLiteral("cannot write %1: %2").arg(path, file.errorString());
        }
        return false;
    }
    if (file.write(irJson) != irJson.size()) {
        file.cancelWriting();
        if (error) {
            *error = QStringLiteral("short write on %1").arg(path);
        }
        return false;
    }
    if (!file.commit()) {
        if (error) {
            *error = QStringLiteral("cannot commit %1: %2").arg(path, file.errorString());
        }
        return false;
    }
    return true;
}

bool CardIrStore::readIr(qint64 cardId, QByteArray *out, QString *error) const
{
    const QString path = irPath(cardId);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("no IR for card %1 (%2)").arg(cardId).arg(file.errorString());
        }
        return false;
    }
    const QByteArray data = file.readAll();

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        if (error) {
            *error = QStringLiteral("IR of card %1 is damaged at byte %2: %3")
                         .arg(cardId)
                         .arg(parseError.offset)
                         .arg(parseError.errorString());
        }
        return false;
    }
    if (!doc.isObject()) {
        if (error) {
            *error = QStringLiteral("IR of card %1 is damaged: root is not an object").arg(cardId);
        }
        return false;
    }
    const QString version = doc.object().value(QStringLiteral("ir_version")).toString();
    if (version != supportedIrVersion()) {
        if (error) {
            *error = QStringLiteral("IR of card %1 has version %2, this build reads %3")
                         .arg(cardId)
                         .arg(version, supportedIrVersion());
        }
        return false;
    }

    if (out) {
        *out = data;
    }
    return true;
}

bool CardIrStore::removeIr(qint64 cardId, QString *error)
{
    const QString path = irPath(cardId);
    if (!QFileInfo::exists(path)) {
        return true;
    }
    if (!QFile::remove(path)) {
        if (error) {
            *error = QStringLiteral("cannot remove %1").arg(path);
        }
        return false;
    }
    return true;
}

bool CardIrStore::isStale(qint64 cardId, const QString &templateSha256, const QString &cssSha256,
                           QString *error) const
{
    QByteArray data;
    if (!readIr(cardId, &data, error)) {
        // Missing or damaged counts as stale: the card has to be compiled.
        return true;
    }
    const QJsonObject root = QJsonDocument::fromJson(data).object();
    const QJsonObject source = root.value(QStringLiteral("source")).toObject();
    const QString storedTemplate = source.value(QStringLiteral("template_sha256")).toString();
    const QString storedCss = source.value(QStringLiteral("css_sha256")).toString();

    if (!templateSha256.isEmpty() && storedTemplate != templateSha256) {
        if (error) {
            *error = QStringLiteral("IR of card %1 was compiled from a different template").arg(cardId);
        }
        return true;
    }
    if (!cssSha256.isEmpty() && storedCss != cssSha256) {
        if (error) {
            *error = QStringLiteral("IR of card %1 was compiled from a different stylesheet").arg(cardId);
        }
        return true;
    }
    return false;
}

bool CardIrStore::writeAsset(const QByteArray &data, QString *sha256Out, QString *error)
{
    const QString digest = sha256Of(data);
    const QString path = assetPath(digest);
    if (QFileInfo::exists(path)) {
        if (sha256Out) {
            *sha256Out = digest;
        }
        return true;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error) {
            *error = QStringLiteral("cannot create %1").arg(QFileInfo(path).absolutePath());
        }
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = QStringLiteral("cannot write asset %1: %2").arg(path, file.errorString());
        }
        return false;
    }
    if (file.write(data) != data.size()) {
        file.cancelWriting();
        if (error) {
            *error = QStringLiteral("short write on asset %1").arg(path);
        }
        return false;
    }
    if (!file.commit()) {
        if (error) {
            *error = QStringLiteral("cannot commit asset %1: %2").arg(path, file.errorString());
        }
        return false;
    }
    if (sha256Out) {
        *sha256Out = digest;
    }
    return true;
}

qint64 CardIrStore::totalBytes() const
{
    qint64 total = 0;
    const QString root = rootPath();
    if (!QFileInfo::exists(root)) {
        return 0;
    }
    const auto files = QDir(root).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
                                                QDir::Name);
    for (const QFileInfo &info : files) {
        if (info.isDir()) {
            const auto inner = QDir(info.absoluteFilePath()).entryInfoList(
                QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
            for (const QFileInfo &child : inner) {
                total += child.size();
            }
            continue;
        }
        total += info.size();
    }
    return total;
}

int CardIrStore::cleanUpTemporaries()
{
    int removed = 0;
    const QString root = rootPath();
    if (!QFileInfo::exists(root)) {
        return 0;
    }
    const auto files = QDir(root).entryInfoList(QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &info : files) {
        if (info.fileName().startsWith(QStringLiteral(".tmp"))) {
            if (QFile::remove(info.absoluteFilePath())) {
                ++removed;
            }
        }
    }
    return removed;
}

QString CardIrStore::supportedIrVersion()
{
    return QStringLiteral("0.1.0");
}

} // namespace anki::ir
