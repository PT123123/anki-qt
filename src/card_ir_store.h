#pragma once

#include <QByteArray>
#include <QString>

namespace anki::ir {

/// Sidecar store for compiled Card IR.
///
/// The IR never goes into `collection.anki21b`: the database schema, the apkg
/// format and the sync protocol are off limits. Instead the IR lives next to
/// the collection, in `card_ir/`, and the reviewer reads it from there.
///
/// Layout:
///   <collection dir>/card_ir/cards/<card_id>.json   one IR per card
///   <collection dir>/card_ir/assets/<sha256>        content addressed assets
///
/// Guarantees:
///  - **Atomic replace**: an IR is written to a temporary file and renamed, so
///    a crash mid-write can never leave a half written IR behind.
///  - **Corruption detection**: reading validates the JSON and the IR version;
///    a damaged file is reported as an error, never as "no IR".
///  - **Staleness**: the IR records the hashes of the template and the CSS it
///    was compiled from. When the current template no longer matches, the IR
///    is stale and has to be recompiled.
///  - **Fallback**: every read returns false with a reason instead of
///    throwing. The caller is expected to fall back to the WebView reviewer.
class CardIrStore
{
public:
    /// @param collectionPath path of the `collection.anki21b` file, or of the
    ///        directory that holds it. The store is created next to it.
    explicit CardIrStore(const QString &collectionPath);

    QString rootPath() const;
    QString irPath(qint64 cardId) const;
    QString assetPath(const QString &sha256) const;

    bool hasIr(qint64 cardId) const;

    /// Writes the IR of a card. Replaces an existing file atomically.
    bool writeIr(qint64 cardId, const QByteArray &irJson, QString *error);

    /// Reads the IR of a card. Returns false when it is missing, damaged or
    /// written by an incompatible compiler version.
    bool readIr(qint64 cardId, QByteArray *out, QString *error) const;

    /// Removes the IR of a card. Missing files are not an error.
    bool removeIr(qint64 cardId, QString *error);

    /// True when the stored IR was compiled from a different template or CSS.
    /// A missing IR counts as stale: it has to be compiled anyway.
    bool isStale(qint64 cardId, const QString &templateSha256, const QString &cssSha256,
                 QString *error) const;

    /// Stores an asset and returns its sha256. The same content always maps to
    /// the same path, so assets deduplicate across cards.
    bool writeAsset(const QByteArray &data, QString *sha256Out, QString *error);

    /// Total size of the sidecar in bytes, assets included.
    qint64 totalBytes() const;

    /// Removes temporary files left behind by an interrupted write.
    int cleanUpTemporaries();

    /// Version of the IR format this build understands.
    static QString supportedIrVersion();

private:
    QString m_collectionPath;
};

} // namespace anki::ir
