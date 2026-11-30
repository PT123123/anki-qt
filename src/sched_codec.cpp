#include "sched_codec.h"
#include "proto_wire.h"

#include <cstring>

namespace ankodec {

namespace {

void fail(QString *error, const QString &message)
{
    if (error) {
        *error = message;
    }
}

QString formatSeconds(quint64 seconds)
{
    if (seconds < 60) {
        return QStringLiteral("<1分钟");
    }
    if (seconds < 3600) {
        return QStringLiteral("%1分钟").arg(seconds / 60);
    }
    if (seconds < 86400) {
        return QStringLiteral("%1小时").arg(seconds / 3600);
    }
    const quint64 days = seconds / 86400;
    if (days < 30) {
        return QStringLiteral("%1天").arg(days);
    }
    if (days < 365) {
        return QStringLiteral("%1个月").arg(days / 30);
    }
    return QStringLiteral("%1年").arg(days / 365);
}

// Body of the first `field` with wire type 2, or empty when absent/malformed.
QByteArray findMessage(const QByteArray &body, int field)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return {};
        }
        if (tag->first == field && tag->second == 2) {
            const auto data = reader.readLengthDelimited();
            return data ? *data : QByteArray();
        }
        if (!reader.skip(tag->second)) {
            return {};
        }
    }
    return {};
}

std::optional<quint64> findVarint(const QByteArray &body, int field)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return std::nullopt;
        }
        if (tag->first == field && tag->second == 0) {
            return reader.readVarint();
        }
        if (!reader.skip(tag->second)) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// RenderedTemplateNode { oneof value { string text = 1;
//   RenderedTemplateReplacement replacement = 2; } }
// RenderedTemplateReplacement { string field_name = 1; string current_text = 2; ... }
bool appendNode(QString *html, const QByteArray &node, QString *error)
{
    ankiwire::Reader reader(node);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto text = reader.readLengthDelimited();
            if (!text) {
                fail(error, reader.error());
                return false;
            }
            html->append(QString::fromUtf8(*text));
        } else if (tag->first == 2 && tag->second == 2) {
            const auto replacement = reader.readLengthDelimited();
            if (!replacement) {
                fail(error, reader.error());
                return false;
            }
            // On a full render the final field text is current_text.
            html->append(QString::fromUtf8(findMessage(*replacement, 2)));
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return false;
        }
    }
    return true;
}

// `normal` is the body of SchedulingState.normal, i.e. the Normal message
// itself: oneof kind { New new = 1; Learning learning = 2; Review review = 3;
// Relearning relearning = 4; }
QString labelFromNormalState(const QByteArray &normal)
{
    ankiwire::Reader reader(normal);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return {};
        }
        if (tag->second != 2) {
            if (!reader.skip(tag->second)) {
                return {};
            }
            continue;
        }
        const auto body = reader.readLengthDelimited();
        if (!body) {
            return {};
        }
        switch (tag->first) {
        case 1: // New — no useful interval to show
            return QStringLiteral("新卡");
        case 2: // Learning { uint32 scheduled_secs = 2; }
            if (const auto secs = findVarint(*body, 2)) {
                return formatSeconds(*secs);
            }
            return {};
        case 3: // Review { uint32 scheduled_days = 1; }
            if (const auto days = findVarint(*body, 1)) {
                return formatSeconds(*days * 86400);
            }
            return {};
        case 4: { // Relearning { Review review = 1; Learning learning = 2; }
            const QByteArray learning = findMessage(*body, 2);
            if (!learning.isEmpty()) {
                if (const auto secs = findVarint(learning, 2)) {
                    return formatSeconds(*secs);
                }
            }
            return {};
        }
        default:
            return {};
        }
    }
    return {};
}

} // namespace

QString schedulingIntervalLabel(const QByteArray &stateBody)
{
    ankiwire::Reader reader(stateBody);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return {};
        }
        if (tag->second != 2) {
            if (!reader.skip(tag->second)) {
                return {};
            }
            continue;
        }
        const auto body = reader.readLengthDelimited();
        if (!body) {
            return {};
        }
        if (tag->first == 1) { // Normal
            return labelFromNormalState(*body);
        }
        if (tag->first == 2) { // Filtered { Preview preview = 1 { uint32 scheduled_secs = 1; } }
            const QByteArray preview = findMessage(*body, 1);
            if (!preview.isEmpty()) {
                if (const auto secs = findVarint(preview, 1)) {
                    return formatSeconds(*secs);
                }
            }
            return {};
        }
    }
    return {};
}

QByteArray encodeEmpty()
{
    return {};
}

QByteArray encodeGetQueuedCards(uint32_t fetchLimit, bool intradayLearningOnly)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, static_cast<qint64>(fetchLimit));
    ankiwire::appendBool(out, 2, intradayLearningOnly);
    return out;
}

QByteArray encodeSetCurrentDeck(qint64 deckId)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, deckId);
    return out;
}

QByteArray encodeAnswerCard(qint64 cardId, const QByteArray &statesBody, int rating,
                            qint64 answeredAtMillis, uint32_t millisecondsTaken)
{
    // SchedulingStates { current = 1; again = 2; hard = 3; good = 4; easy = 5; }
    // matches CardAnswer.Rating AGAIN=0 HARD=1 GOOD=2 EASY=3.
    const QByteArray currentState = schedulingStateSlot(statesBody, 1);
    const QByteArray newState = schedulingStateSlot(statesBody, 2 + rating);
    QByteArray out;
    ankiwire::appendInt64(out, 1, cardId);
    // The states pass through verbatim; an empty slot would make the backend
    // reject the answer, which the callers surface as a normal error.
    ankiwire::appendMessage(out, 2, currentState);
    ankiwire::appendMessage(out, 3, newState);
    ankiwire::appendInt64(out, 4, rating); // proto3: AGAIN(0) is the elided default
    ankiwire::appendInt64(out, 5, answeredAtMillis);
    ankiwire::appendInt64(out, 6, millisecondsTaken);
    return out;
}

QByteArray encodeRenderExistingCard(qint64 cardId, bool browser)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, cardId);
    ankiwire::appendBool(out, 2, browser);
    // partial_render stays false: the shell renders whatever rslib produced.
    return out;
}

QByteArray encodeNewNote(qint64 notetypeId)
{
    // anki.notetypes.NotetypeId { int64 ntid = 1; }
    QByteArray out;
    ankiwire::appendInt64(out, 1, notetypeId);
    return out;
}

NoteTemplate decodeNoteTemplate(const QByteArray &reply, QString *error)
{
    NoteTemplate note;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            switch (tag->first) {
            case 1: note.id = static_cast<qint64>(*value); break;
            case 3: note.notetypeId = static_cast<qint64>(*value); break;
            case 4: note.mtimeSecs = static_cast<uint32_t>(*value); break;
            default: break;
            }
        } else if (tag->second == 2) {
            const auto text = reader.readLengthDelimited();
            if (!text) {
                fail(error, reader.error());
                return {};
            }
            if (tag->first == 2) {
                note.guid = QString::fromUtf8(*text);
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return note;
}

// anki.notes.Note { int64 id = 1; string guid = 2; int64 notetype_id = 3;
//   uint32 mtime_secs = 4; repeated string tags = 6; repeated string fields = 7; }
// The template comes from new_note, so guid/mtime are backend-canonical; only
// the fields are caller-supplied. usn (sint32, zigzag) is left unset on
// purpose: add_note assigns it.
QByteArray encodeAddNote(const NoteTemplate &note, qint64 deckId, const QStringList &fields)
{
    QByteArray body;
    ankiwire::appendInt64(body, 1, note.id);
    ankiwire::appendString(body, 2, note.guid);
    ankiwire::appendInt64(body, 3, note.notetypeId);
    ankiwire::appendInt64(body, 4, note.mtimeSecs);
    for (const QString &tag : note.tags) {
        ankiwire::appendString(body, 6, tag);
    }
    for (const QString &field : fields) {
        ankiwire::appendString(body, 7, field);
    }

    QByteArray out;
    ankiwire::appendMessage(out, 1, body);
    ankiwire::appendInt64(out, 2, deckId);
    return out;
}

QByteArray encodeUpdateNotes(const QVector<NoteData> &notes)
{
    QByteArray out;
    for (const NoteData &note : notes) {
        QByteArray body;
        ankiwire::appendInt64(body, 1, note.id);
        ankiwire::appendString(body, 2, note.guid);
        ankiwire::appendInt64(body, 3, note.notetypeId);
        ankiwire::appendInt64(body, 4, note.mtimeSecs);
        for (const QString &tag : note.tags) {
            ankiwire::appendString(body, 6, tag);
        }
        for (const QString &field : note.fields) {
            ankiwire::appendString(body, 7, field);
        }
        ankiwire::appendMessage(out, 1, body);
    }
    ankiwire::appendBool(out, 2, false);
    return out;
}

QueuedCards decodeQueuedCards(const QByteArray &reply, QString *error)
{
    QueuedCards out;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            // QueuedCard { cards.Card card = 1; Queue queue = 2; SchedulingStates states = 3; ... }
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return {};
            }
            QueuedCardEntry entry;
            ankiwire::Reader item(*body);
            while (!item.atEnd()) {
                const auto inner = item.nextTag();
                if (!inner) {
                    fail(error, item.error());
                    return {};
                }
                if (inner->first == 1 && inner->second == 2) {
                    const auto cardBody = item.readLengthDelimited();
                    if (!cardBody) {
                        fail(error, item.error());
                        return {};
                    }
                    // cards.Card { int64 id = 1; ... uint32 template_idx = 4; }
                    if (const auto id = findVarint(*cardBody, 1)) {
                        entry.cardId = static_cast<qint64>(*id);
                    }
                    if (const auto ord = findVarint(*cardBody, 4)) {
                        entry.templateOrd = static_cast<uint32_t>(*ord);
                    }
                } else if (inner->first == 2 && inner->second == 0) {
                    const auto queue = item.readVarint();
                    if (!queue) {
                        fail(error, item.error());
                        return {};
                    }
                    entry.queue = static_cast<int>(*queue);
                } else if (inner->first == 3 && inner->second == 2) {
                    const auto states = item.readLengthDelimited();
                    if (!states) {
                        fail(error, item.error());
                        return {};
                    }
                    entry.states = *states;
                } else if (!item.skip(inner->second)) {
                    fail(error, item.error());
                    return {};
                }
            }
            out.cards.push_back(entry);
        } else if (tag->second == 0 && tag->first >= 2 && tag->first <= 4) {
            const auto count = reader.readVarint();
            if (!count) {
                fail(error, reader.error());
                return {};
            }
            switch (tag->first) {
            case 2: out.newCount = static_cast<uint32_t>(*count); break;
            case 3: out.learningCount = static_cast<uint32_t>(*count); break;
            case 4: out.reviewCount = static_cast<uint32_t>(*count); break;
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return out;
}

RenderedCard decodeRenderCardResponse(const QByteArray &reply, QString *error)
{
    RenderedCard out;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if ((tag->first == 1 || tag->first == 2) && tag->second == 2) {
            const auto node = reader.readLengthDelimited();
            if (!node) {
                fail(error, reader.error());
                return {};
            }
            QString *target = tag->first == 1 ? &out.questionHtml : &out.answerHtml;
            if (!appendNode(target, *node, error)) {
                return {};
            }
        } else if (tag->first == 3 && tag->second == 2) {
            const auto css = reader.readLengthDelimited();
            if (!css) {
                fail(error, reader.error());
                return {};
            }
            out.css = QString::fromUtf8(*css);
        } else if (tag->first == 5 && tag->second == 0) {
            const auto empty = reader.readVarint();
            if (!empty) {
                fail(error, reader.error());
                return {};
            }
            out.isEmpty = *empty != 0;
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return out;
}

qint64 decodeDefaultNotetypeId(const QByteArray &reply, QString *error)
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
    fail(error, QStringLiteral("回包里找不到 notetype_id 字段"));
    return -1;
}

QByteArray schedulingStateSlot(const QByteArray &statesBody, int slot)
{
    ankiwire::Reader reader(statesBody);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return {};
        }
        if (tag->second == 2 && tag->first >= 1 && tag->first <= 5) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                return {};
            }
            if (tag->first == slot) {
                return *body;
            }
        } else if (!reader.skip(tag->second)) {
            return {};
        }
    }
    return {};
}

QByteArray encodeSetDueDate(const QVector<qint64> &cardIds, const QString &days)
{
    QByteArray out;
    for (qint64 cardId : cardIds) {
        ankiwire::appendInt64(out, 1, cardId);
    }
    ankiwire::appendString(out, 2, days);
    return out;
}

ScheduleAsNewDefaults decodeScheduleAsNewDefaults(const QByteArray &reply, QString *error)
{
    // anki.scheduler.ScheduleCardsAsNewDefaultsResponse {
    //   bool restore_position = 1; bool reset_counts = 2; }
    ScheduleAsNewDefaults defaults;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag.has_value()) {
            if (error) *error = QStringLiteral("牌组默认值回复被截断");
            break;
        }
        const auto value = reader.readVarint();
        if (!value.has_value()) {
            if (error) *error = QStringLiteral("牌组默认值回复字段无效");
            break;
        }
        if (tag->first == 1) {
            defaults.restorePosition = *value != 0;
        } else if (tag->first == 2) {
            defaults.resetCounts = *value != 0;
        }
    }
    return defaults;
}

QByteArray encodeScheduleCardsAsNew(const QVector<qint64> &cardIds,
                                    const ScheduleAsNewDefaults &defaults)
{
    // anki.scheduler.ScheduleCardsAsNewRequest {
    //   repeated int64 card_ids = 1; bool log = 2;
    //   bool restore_position = 3; bool reset_counts = 4;
    //   optional Context context = 5; }  // BROWSER(0) stays elided
    QByteArray out;
    for (qint64 cardId : cardIds) {
        ankiwire::appendInt64(out, 1, cardId);
    }
    ankiwire::appendBool(out, 2, true); // log: keep the undo entry
    if (defaults.restorePosition) {
        ankiwire::appendBool(out, 3, true);
    }
    if (defaults.resetCounts) {
        ankiwire::appendBool(out, 4, true);
    }
    return out;
}

QByteArray encodeBool(bool value)
{
    QByteArray out;
    ankiwire::appendBool(out, 1, value); // proto3: false is the elided default
    return out;
}

QByteArray encodeCardIds(qint64 cardId)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, cardId);
    return out;
}

QByteArray encodeSetFlag(qint64 cardId, uint32_t flag)
{
    // anki.cards.SetFlagRequest { repeated int64 card_ids = 1; uint32 flag = 2; }
    QByteArray out;
    ankiwire::appendInt64(out, 1, cardId);
    ankiwire::appendInt64(out, 2, flag); // 0 = no flag is the elided default
    return out;
}

QByteArray encodeBuryCard(qint64 cardId)
{
    // BuryOrSuspendCardsRequest: card_ids(1) + mode BURY(3) = 1; SUSPEND(0)
    // stays elided, which is what encodeCardIds alone produces.
    QByteArray out;
    ankiwire::appendInt64(out, 1, cardId);
    ankiwire::appendTag(out, 3, 0);
    ankiwire::appendVarint(out, 1);
    return out;
}

QByteArray encodeCardIdList(const QVector<qint64> &cardIds)
{
    // BuryOrSuspendCardsRequest with mode SUSPEND elided; also CardIds (same
    // wire shape) for restore_buried_and_suspended_cards.
    QByteArray out;
    for (const qint64 id : cardIds) {
        ankiwire::appendInt64(out, 1, id);
    }
    return out;
}

QByteArray encodeBuryCardList(const QVector<qint64> &cardIds)
{
    QByteArray out;
    for (const qint64 id : cardIds) {
        ankiwire::appendInt64(out, 1, id);
    }
    ankiwire::appendTag(out, 3, 0);
    ankiwire::appendVarint(out, 1); // Mode BURY
    return out;
}

QByteArray encodeBuryOrSuspendNote(qint64 noteId, int mode)
{
    // BuryOrSuspendCardsRequest: note_ids(2) + mode(3). mode SUSPEND(0) stays
    // elided; BURY_SCHED(1) / BURY_USER(2) are written explicitly.
    QByteArray out;
    ankiwire::appendInt64(out, 2, noteId);
    if (mode != 0) {
        ankiwire::appendTag(out, 3, 0);
        ankiwire::appendVarint(out, static_cast<quint64>(mode));
    }
    return out;
}

QByteArray encodeNoteIdsAndTags(const QVector<qint64> &noteIds, const QString &tags)
{
    QByteArray out;
    for (const qint64 id : noteIds) {
        ankiwire::appendInt64(out, 1, id);
    }
    ankiwire::appendString(out, 2, tags);
    return out;
}

QByteArray encodeAddMediaFile(const QString &name, const QByteArray &data)
{
    QByteArray out;
    ankiwire::appendString(out, 1, name);
    if (!data.isEmpty()) {
        ankiwire::appendTag(out, 2, 2);
        ankiwire::appendVarint(out, static_cast<quint64>(data.size()));
        out.append(data);
    }
    return out;
}

QByteArray encodeNoteId(qint64 noteId)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, noteId);
    return out;
}

QByteArray encodeRemoveNotes(const QVector<qint64> &noteIds)
{
    // anki.notes.RemoveNotesRequest { repeated int64 note_ids = 1; }
    QByteArray out;
    for (const qint64 id : noteIds) {
        ankiwire::appendInt64(out, 1, id);
    }
    return out;
}

QStringList decodeStringList(const QByteArray &reply, QString *error)
{
    QStringList out;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, QStringLiteral("StringList 截断"));
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, QStringLiteral("StringList 字符串截断"));
                return {};
            }
            out << QString::fromUtf8(*value);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    return out;
}

CardState decodeCardState(const QByteArray &reply, QString *error)
{
    CardState state;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->second == 0 && (tag->first == 8 || tag->first == 17)) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            if (tag->first == 8) {
                // sint32: zigzag decode
                const quint32 zigzag = static_cast<quint32>(*value);
                state.queue = static_cast<qint32>((zigzag >> 1) ^ (~(zigzag & 1) + 1));
            } else {
                state.flags = static_cast<uint32_t>(*value);
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return state;
}

CardFullData decodeCardFull(const QByteArray &reply, QString *error)
{
    CardFullData card;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            switch (tag->first) {
            case 1: card.cardId = static_cast<qint64>(*value); break;
            case 2: card.noteId = static_cast<qint64>(*value); break;
            case 3: card.deckId = static_cast<qint64>(*value); break;
            case 4: card.templateOrd = static_cast<uint32_t>(*value); break;
            case 7: card.ctype = static_cast<uint32_t>(*value); break;
            case 8: {
                // sint32 zigzag
                const quint32 zigzag = static_cast<quint32>(*value);
                card.queue = static_cast<qint32>((zigzag >> 1) ^ (~(zigzag & 1) + 1));
                break;
            }
            case 9: {
                const quint32 zigzag = static_cast<quint32>(*value);
                card.due = static_cast<qint32>((zigzag >> 1) ^ (~(zigzag & 1) + 1));
                break;
            }
            case 10: card.intervalDays = static_cast<uint32_t>(*value); break;
            case 11: card.easePermill = static_cast<uint32_t>(*value); break;
            case 12: card.reps = static_cast<uint32_t>(*value); break;
            case 13: card.lapses = static_cast<uint32_t>(*value); break;
            case 17: card.flags = static_cast<uint32_t>(*value); break;
            default: break;
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return card;
}

NoteData decodeNoteData(const QByteArray &reply, QString *error)
{
    NoteData note;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            if (tag->first == 2) {
                note.guid = QString::fromUtf8(*value);
            } else if (tag->first == 6) {
                note.tags << QString::fromUtf8(*value);
            } else if (tag->first == 7) {
                note.fields << QString::fromUtf8(*value);
            }
        } else if (tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            switch (tag->first) {
            case 1: note.id = static_cast<qint64>(*value); break;
            case 3: note.notetypeId = static_cast<qint64>(*value); break;
            case 4: note.mtimeSecs = static_cast<uint32_t>(*value); break;
            default: break;
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return note;
}

QString decodeUndoName(const QByteArray &reply, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto name = reader.readLengthDelimited();
            if (!name) {
                fail(error, reader.error());
                return {};
            }
            fail(error, QString());
            return QString::fromUtf8(*name);
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return {};
}

QByteArray encodeImportApkgRequest(const QString &packagePath, const QByteArray &optionsRaw)
{
    QByteArray out;
    ankiwire::appendString(out, 1, packagePath);
    ankiwire::appendMessage(out, 2, optionsRaw);
    return out;
}

ImportLogCounts decodeImportLog(const QByteArray &reply, QString *error)
{
    ImportLogCounts counts;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 2 && tag->second == 2) {
            const auto log = reader.readLengthDelimited();
            if (!log) {
                fail(error, reader.error());
                return {};
            }
            ankiwire::Reader logReader(*log);
            while (!logReader.atEnd()) {
                const auto logTag = logReader.nextTag();
                if (!logTag) {
                    fail(error, logReader.error());
                    return {};
                }
                if (logTag->second == 2 && logTag->first >= 1 && logTag->first <= 8) {
                    if (!logReader.readLengthDelimited()) {
                        fail(error, logReader.error());
                        return {};
                    }
                    switch (logTag->first) {
                    case 1: ++counts.newNotes; break;
                    case 2: ++counts.updated; break;
                    case 3: ++counts.duplicate; break;
                    case 4: ++counts.conflicting; break;
                    case 5: ++counts.firstFieldMatch; break;
                    case 6: ++counts.missingNotetype; break;
                    case 7: ++counts.missingDeck; break;
                    case 8: ++counts.emptyFirstField; break;
                    }
                } else if (!logReader.skip(logTag->second)) {
                    fail(error, logReader.error());
                    return {};
                }
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return counts;
}

QByteArray encodeExportApkgRequest(const QString &outPath, bool withScheduling,
                                   bool withDeckConfigs, bool withMedia, bool legacy)
{
    // ExportAnkiPackageOptions { bool with_scheduling = 1; bool with_deck_configs = 2;
    //   bool with_media = 3; bool legacy = 4; }
    QByteArray options;
    ankiwire::appendBool(options, 1, withScheduling);
    ankiwire::appendBool(options, 2, withDeckConfigs);
    ankiwire::appendBool(options, 3, withMedia);
    ankiwire::appendBool(options, 4, legacy);

    QByteArray out;
    ankiwire::appendString(out, 1, outPath);
    ankiwire::appendMessage(out, 2, options);
    // ExportLimit { oneof limit { generic.Empty whole_collection = 1; … } }
    ankiwire::appendMessage(out, 3);
    return out;
}

qint64 decodeUInt32(const QByteArray &reply, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return -1;
        }
        if (tag->first == 1 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return -1;
            }
            fail(error, QString());
            return static_cast<qint64>(*value);
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return -1;
        }
    }
    fail(error, QStringLiteral("回包里找不到 val 字段"));
    return -1;
}

QString decodeProgressText(const QByteArray &reply, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if ((tag->first == 7 || tag->first == 8) && tag->second == 2) {
            const auto text = reader.readLengthDelimited();
            if (!text) {
                fail(error, reader.error());
                return {};
            }
            fail(error, QString());
            return QString::fromUtf8(*text);
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return {};
}

QByteArray encodeSearchRequest(const QString &query)
{
    QByteArray out;
    ankiwire::appendString(out, 1, query);
    return out;
}

QVector<qint64> decodeSearchIds(const QByteArray &reply, QString *error)
{
    QVector<qint64> ids;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 0) {
            // unpacked form
            const auto id = reader.readVarint();
            if (!id) {
                fail(error, reader.error());
                return {};
            }
            ids.push_back(static_cast<qint64>(*id));
        } else if (tag->first == 1 && tag->second == 2) {
            // proto3 packs repeated int64: one length-delimited blob of varints
            const auto blob = reader.readLengthDelimited();
            if (!blob) {
                fail(error, reader.error());
                return {};
            }
            ankiwire::Reader packed(*blob);
            while (!packed.atEnd()) {
                const auto id = packed.readVarint();
                if (!id) {
                    fail(error, packed.error());
                    return {};
                }
                ids.push_back(static_cast<qint64>(*id));
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return ids;
}

QByteArray encodeStringList(const QStringList &vals)
{
    QByteArray out;
    for (const QString &value : vals) {
        ankiwire::appendString(out, 1, value);
    }
    return out;
}

BrowserRowData decodeBrowserRow(const QByteArray &reply, QString *error)
{    BrowserRowData row;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto cell = reader.readLengthDelimited();
            if (!cell) {
                fail(error, reader.error());
                return {};
            }
            // Cell { string text = 1; … }
            ankiwire::Reader cellReader(*cell);
            QString text;
            while (!cellReader.atEnd()) {
                const auto cellTag = cellReader.nextTag();
                if (!cellTag) {
                    fail(error, cellReader.error());
                    return {};
                }
                if (cellTag->first == 1 && cellTag->second == 2) {
                    const auto value = cellReader.readLengthDelimited();
                    if (!value) {
                        fail(error, cellReader.error());
                        return {};
                    }
                    text = QString::fromUtf8(*value);
                } else if (!cellReader.skip(cellTag->second)) {
                    fail(error, cellReader.error());
                    return {};
                }
            }
            row.cells.push_back(text);
        } else if (tag->first == 2 && tag->second == 0) {
            const auto color = reader.readVarint();
            if (!color) {
                fail(error, reader.error());
                return {};
            }
            row.color = static_cast<int>(*color);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return row;
}

QVector<NotetypeName> decodeNotetypeNames(const QByteArray &reply, QString *error)
{
    QVector<NotetypeName> names;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            // NotetypeNameId { int64 id = 1; string name = 2; }
            const auto entry = reader.readLengthDelimited();
            if (!entry) {
                fail(error, reader.error());
                return {};
            }
            NotetypeName name;
            ankiwire::Reader entryReader(*entry);
            while (!entryReader.atEnd()) {
                const auto field = entryReader.nextTag();
                if (!field) {
                    fail(error, entryReader.error());
                    return {};
                }
                if (field->first == 1 && field->second == 0) {
                    const auto id = entryReader.readVarint();
                    if (!id) {
                        fail(error, entryReader.error());
                        return {};
                    }
                    name.id = static_cast<qint64>(*id);
                } else if (field->first == 2 && field->second == 2) {
                    const auto text = entryReader.readLengthDelimited();
                    if (!text) {
                        fail(error, entryReader.error());
                        return {};
                    }
                    name.name = QString::fromUtf8(*text);
                } else if (!entryReader.skip(field->second)) {
                    fail(error, entryReader.error());
                    return {};
                }
            }
            names.push_back(name);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return names;
}

QStringList decodeNotetypeFieldNames(const QByteArray &reply, QString *error)
{
    // Notetype { … repeated Field fields = 8; } with Field { ord = 1; name = 2; }
    // — repeated submessages arrive in ordinal order.
    QStringList names;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 8 && tag->second == 2) {
            const auto field = reader.readLengthDelimited();
            if (!field) {
                fail(error, reader.error());
                return {};
            }
            ankiwire::Reader fieldReader(*field);
            while (!fieldReader.atEnd()) {
                const auto inner = fieldReader.nextTag();
                if (!inner) {
                    fail(error, fieldReader.error());
                    return {};
                }
                if (inner->first == 2 && inner->second == 2) {
                    const auto name = fieldReader.readLengthDelimited();
                    if (!name) {
                        fail(error, fieldReader.error());
                        return {};
                    }
                    names.push_back(QString::fromUtf8(*name));
                } else if (!fieldReader.skip(inner->second)) {
                    fail(error, fieldReader.error());
                    return {};
                }
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return names;
}

QByteArray encodeExtractAvTags(const QString &text, bool questionSide)
{
    QByteArray out;
    ankiwire::appendString(out, 1, text);
    ankiwire::appendBool(out, 2, questionSide);
    return out;
}

ExtractedAvTags decodeExtractAvTags(const QByteArray &reply, QString *error)
{
    ExtractedAvTags out;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto text = reader.readLengthDelimited();
            if (!text) {
                fail(error, reader.error());
                return {};
            }
            out.text = QString::fromUtf8(*text);
        } else if (tag->first == 2 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return {};
            }
            AvTag entry;
            ankiwire::Reader tagReader(*body);
            while (!tagReader.atEnd()) {
                const auto inner = tagReader.nextTag();
                if (!inner) {
                    fail(error, tagReader.error());
                    return {};
                }
                if (inner->first == 1 && inner->second == 2) {
                    const auto name = tagReader.readLengthDelimited();
                    if (!name) {
                        fail(error, tagReader.error());
                        return {};
                    }
                    entry.kind = AvTag::Sound;
                    entry.filename = QString::fromUtf8(*name);
                } else if (inner->first == 2 && inner->second == 2) {
                    const auto tts = tagReader.readLengthDelimited();
                    if (!tts) {
                        fail(error, tagReader.error());
                        return {};
                    }
                    entry.kind = AvTag::Tts;
                    ankiwire::Reader ttsReader(*tts);
                    while (!ttsReader.atEnd()) {
                        const auto field = ttsReader.nextTag();
                        if (!field) {
                            fail(error, ttsReader.error());
                            return {};
                        }
                        if (field->first == 1 && field->second == 2) {
                            const auto text = ttsReader.readLengthDelimited();
                            if (!text) {
                                fail(error, ttsReader.error());
                                return {};
                            }
                            entry.text = QString::fromUtf8(*text);
                        } else if (field->first == 2 && field->second == 2) {
                            const auto lang = ttsReader.readLengthDelimited();
                            if (!lang) {
                                fail(error, ttsReader.error());
                                return {};
                            }
                            entry.lang = QString::fromUtf8(*lang);
                        } else if (field->first == 3 && field->second == 2) {
                            const auto voice = ttsReader.readLengthDelimited();
                            if (!voice) {
                                fail(error, ttsReader.error());
                                return {};
                            }
                            entry.voices.push_back(QString::fromUtf8(*voice));
                        } else if (field->first == 4 && field->second == 5) {
                            const auto bytes = ttsReader.readFixedBytes(4);
                            if (!bytes) {
                                fail(error, ttsReader.error());
                                return {};
                            }
                            float speed = 0;
                            memcpy(&speed, bytes->constData(), 4);
                            entry.speed = speed;
                        } else if (!ttsReader.skip(field->second)) {
                            fail(error, ttsReader.error());
                            return {};
                        }
                    }
                } else if (!tagReader.skip(inner->second)) {
                    fail(error, tagReader.error());
                    return {};
                }
            }
            out.tags.push_back(entry);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return out;
}

QByteArray encodeAllTtsVoices(bool validate)
{
    QByteArray out;
    ankiwire::appendBool(out, 1, validate);
    return out;
}

QVector<TtsVoice> decodeAllTtsVoices(const QByteArray &reply, QString *error)
{
    QVector<TtsVoice> out;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return {};
            }
            TtsVoice voice;
            ankiwire::Reader voiceReader(*body);
            while (!voiceReader.atEnd()) {
                const auto field = voiceReader.nextTag();
                if (!field) {
                    fail(error, voiceReader.error());
                    return {};
                }
                if (field->first == 1 && field->second == 2) {
                    const auto id = voiceReader.readLengthDelimited();
                    if (!id) {
                        fail(error, voiceReader.error());
                        return {};
                    }
                    voice.id = QString::fromUtf8(*id);
                } else if (field->first == 2 && field->second == 2) {
                    const auto name = voiceReader.readLengthDelimited();
                    if (!name) {
                        fail(error, voiceReader.error());
                        return {};
                    }
                    voice.name = QString::fromUtf8(*name);
                } else if (field->first == 3 && field->second == 2) {
                    const auto lang = voiceReader.readLengthDelimited();
                    if (!lang) {
                        fail(error, voiceReader.error());
                        return {};
                    }
                    voice.language = QString::fromUtf8(*lang);
                } else if (field->first == 4 && field->second == 0) {
                    const auto available = voiceReader.readVarint();
                    if (!available) {
                        fail(error, voiceReader.error());
                        return {};
                    }
                    voice.available = *available != 0;
                } else if (!voiceReader.skip(field->second)) {
                    fail(error, voiceReader.error());
                    return {};
                }
            }
            out.push_back(voice);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return out;
}

QByteArray encodeWriteTtsStream(const QString &path, const QString &voiceId, float speed,
                                const QString &text)
{
    QByteArray out;
    ankiwire::appendString(out, 1, path);
    ankiwire::appendString(out, 2, voiceId);
    ankiwire::appendFloat(out, 3, speed);
    ankiwire::appendString(out, 4, text);
    return out;
}

} // namespace ankodec
