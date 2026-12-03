#include "deck_codec.h"
#include "proto_wire.h"

namespace ankodec {

namespace {

void fail(QString *error, const QString &message)
{
    if (error) {
        *error = message;
    }
}

} // namespace

QByteArray encodeBackendInit(const QStringList &langs)
{
    QByteArray out;
    for (const QString &lang : langs) {
        ankiwire::appendString(out, 1, lang);
    }
    return out;
}

QByteArray encodeOpenCollection(const QString &collectionPath, const QString &mediaDir, const QString &mediaDb)
{
    QByteArray out;
    ankiwire::appendString(out, 1, collectionPath);
    ankiwire::appendString(out, 2, mediaDir);
    ankiwire::appendString(out, 3, mediaDb);
    return out;
}

QByteArray encodeCloseCollection(bool downgradeToSchema11)
{
    QByteArray out;
    ankiwire::appendBool(out, 1, downgradeToSchema11);
    return out;
}

QByteArray encodeGetDeckNames(bool includeFiltered)
{
    QByteArray out;
    ankiwire::appendBool(out, 2, includeFiltered);
    return out;
}

QByteArray encodeAddDeck(const QString &name)
{
    // anki.decks.Deck { string name = 2; oneof kind { Normal normal = 6; } }
    // anki.decks.Deck.Normal { int64 config_id = 1; }
    // Empty body still marks the oneof variant present; rslib rejects a Deck
    // without kind with "missing kind".
    // config_id = 1 (default config) must be explicit: an elided 0 makes the
    // imported/exported deck reference a nonexistent deck config.
    QByteArray normal;
    ankiwire::appendInt64(normal, 1, 1);
    QByteArray out;
    ankiwire::appendString(out, 2, name);
    ankiwire::appendMessage(out, 6, normal);
    return out;
}

QByteArray encodeRemoveDecks(qint64 deckId)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, deckId);
    return out;
}

QByteArray encodeDeckId(qint64 deckId)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, deckId);
    return out;
}

QByteArray encodeRenameDeck(qint64 deckId, const QString &newName)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, deckId);
    ankiwire::appendString(out, 2, newName);
    return out;
}

QByteArray encodeReparentDecks(const QVector<qint64> &deckIds, qint64 newParent)
{
    QByteArray out;
    for (qint64 deckId : deckIds) {
        ankiwire::appendInt64(out, 1, deckId);
    }
    // 0 means "move to the top level"; it is the proto3 default and is elided,
    // which is exactly what rslib's new_parent=0 arm expects.
    ankiwire::appendInt64(out, 2, newParent);
    return out;
}

QByteArray encodeFilteredDeckUpdate(const FilteredDeckUpdate &update,
                                    const QByteArray &templateConfigRaw)
{
    // Deck.Filtered { bool reschedule = 1; repeated SearchTerm search_terms = 2;
    //   … } — keep every other field (preview delays) from the template.
    QByteArray config;
    if (!ankiwire::copyFieldsExcept(templateConfigRaw, {1, 2}, &config)) {
        return {};
    }
    ankiwire::appendBool(config, 1, update.reschedule);
    for (const FilteredSearchTerm &term : update.terms) {
        QByteArray body;
        ankiwire::appendString(body, 1, term.search);
        ankiwire::appendInt64(body, 2, term.limit);
        ankiwire::appendInt64(body, 3, term.order);
        ankiwire::appendMessage(config, 2, body);
    }

    QByteArray out;
    ankiwire::appendString(out, 2, update.name);
    ankiwire::appendMessage(out, 3, config);
    return out;
}

bool decodeFilteredDeckTemplate(const QByteArray &reply, QByteArray *configRaw, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        if (tag->first == 3 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return false;
            }
            *configRaw = *body;
            return true;
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return false;
        }
    }
    fail(error, QStringLiteral("Anki 未返回筛选牌组设置"));
    return false;
}

QVector<DeckEntry> decodeDeckNames(const QByteArray &reply, QString *error)
{
    QVector<DeckEntry> decks;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first != 1 || tag->second != 2) {
            if (!reader.skip(tag->second)) {
                fail(error, reader.error());
                return {};
            }
            continue;
        }
        const auto body = reader.readLengthDelimited();
        if (!body) {
            fail(error, reader.error());
            return {};
        }

        DeckEntry entry;
        ankiwire::Reader item(*body);
        while (!item.atEnd()) {
            const auto inner = item.nextTag();
            if (!inner) {
                fail(error, item.error());
                return {};
            }
            if (inner->first == 1 && inner->second == 0) {
                const auto id = item.readVarint();
                if (!id) {
                    fail(error, item.error());
                    return {};
                }
                entry.id = static_cast<qint64>(*id);
            } else if (inner->first == 2 && inner->second == 2) {
                const auto name = item.readLengthDelimited();
                if (!name) {
                    fail(error, item.error());
                    return {};
                }
                entry.name = QString::fromUtf8(*name);
            } else if (!item.skip(inner->second)) {
                fail(error, item.error());
                return {};
            }
        }
        decks.push_back(entry);
    }
    fail(error, QString());
    return decks;
}

bool decodeDeckIsFiltered(const QByteArray &reply, QString *error)
{
    bool filtered = false;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        if (tag->first == 7 && tag->second == 2) {
            filtered = true;
            if (!reader.skip(tag->second)) {
                fail(error, reader.error());
                return false;
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return false;
        }
    }
    fail(error, QString());
    return filtered;
}

qint64 decodeOpChangesWithId(const QByteArray &reply, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return -1;
        }
        if (tag->first == 2 && tag->second == 0) {
            const auto id = reader.readVarint();
            if (!id) {
                fail(error, reader.error());
                return -1;
            }
            fail(error, QString());
            return static_cast<qint64>(*id);
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return -1;
        }
    }
    fail(error, QStringLiteral("回包里找不到 id 字段"));
    return -1;
}

} // namespace ankodec
