#include "sched_codec.h"
#include "proto_wire.h"

#include <algorithm>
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

float readLittleEndianFloat(const char *data)
{
    float value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

void appendPackedFloats(QByteArray &out, int field, const QVector<float> &values)
{
    if (values.isEmpty()) {
        return;
    }
    QByteArray body;
    body.reserve(values.size() * 4);
    for (const float value : values) {
        char bytes[4];
        std::memcpy(bytes, &value, sizeof(bytes));
        body.append(bytes, 4);
    }
    ankiwire::appendMessage(out, field, body);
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

QByteArray encodeCustomStudyRequest(const CustomStudyRequestData &request)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, request.deckId);
    const qint64 amount = std::max<qint64>(0, request.amount);
    switch (request.mode) {
    case CustomStudyRequestData::Mode::NewLimitDelta:
        ankiwire::appendInt64(out, 2, amount);
        break;
    case CustomStudyRequestData::Mode::ReviewLimitDelta:
        ankiwire::appendInt64(out, 3, amount);
        break;
    case CustomStudyRequestData::Mode::ForgotDays:
        ankiwire::appendInt64(out, 4, amount);
        break;
    case CustomStudyRequestData::Mode::ReviewAheadDays:
        ankiwire::appendInt64(out, 5, amount);
        break;
    case CustomStudyRequestData::Mode::PreviewDays:
        ankiwire::appendInt64(out, 6, amount);
        break;
    case CustomStudyRequestData::Mode::Cram: {
        QByteArray cram;
        ankiwire::appendInt64(cram, 1, request.cramKind);
        ankiwire::appendInt64(cram, 2, amount);
        for (const QString &tag : request.includeTags) {
            ankiwire::appendString(cram, 3, tag);
        }
        for (const QString &tag : request.excludeTags) {
            ankiwire::appendString(cram, 4, tag);
        }
        ankiwire::appendMessage(out, 7, cram);
        break;
    }
    }
    return out;
}

CustomStudyDefaults decodeCustomStudyDefaults(const QByteArray &reply, QString *error)
{
    CustomStudyDefaults defaults;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            if (error) {
                *error = reader.error();
            }
            return {};
        }
        switch (tag->first) {
        case 1: {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                break;
            }
            CustomStudyDefaults::Tag entry;
            ankiwire::Reader tagReader(*body);
            while (!tagReader.atEnd()) {
                const auto inner = tagReader.nextTag();
                if (!inner) {
                    break;
                }
                if (inner->first == 1 && inner->second == 2) {
                    const auto name = tagReader.readLengthDelimited();
                    if (name) {
                        entry.name = QString::fromUtf8(*name);
                    }
                } else if (inner->first == 2 && inner->second == 0) {
                    const auto value = tagReader.readVarint();
                    entry.include = value && *value != 0;
                } else if (inner->first == 3 && inner->second == 0) {
                    const auto value = tagReader.readVarint();
                    entry.exclude = value && *value != 0;
                } else if (!tagReader.skip(inner->second)) {
                    break;
                }
            }
            defaults.tags.push_back(entry);
            break;
        }
        case 2:
        case 3:
        case 4:
        case 5:
        case 6:
        case 7: {
            const auto value = reader.readVarint();
            if (!value) {
                break;
            }
            switch (tag->first) {
            case 2: defaults.extendNew = static_cast<uint32_t>(*value); break;
            case 3: defaults.extendReview = static_cast<uint32_t>(*value); break;
            case 4: defaults.availableNew = static_cast<uint32_t>(*value); break;
            case 5: defaults.availableReview = static_cast<uint32_t>(*value); break;
            case 6: defaults.availableNewInChildren = static_cast<uint32_t>(*value); break;
            case 7: defaults.availableReviewInChildren = static_cast<uint32_t>(*value); break;
            }
            break;
        }
        default:
            if (!reader.skip(tag->second)) {
                if (error) {
                    *error = reader.error();
                }
                return {};
            }
            break;
        }
    }
    return defaults;
}

QByteArray encodeSimulateFsrsRequest(const FsrsSimulationRequest &request)
{
    QByteArray out;
    appendPackedFloats(out, 1, request.params);
    if (request.desiredRetention != 0) {
        ankiwire::appendFloat(out, 2, request.desiredRetention);
    }
    ankiwire::appendInt64(out, 3, request.deckSize);
    ankiwire::appendInt64(out, 4, request.daysToSimulate);
    ankiwire::appendInt64(out, 5, request.newLimit);
    ankiwire::appendInt64(out, 6, request.reviewLimit);
    ankiwire::appendInt64(out, 7, request.maxInterval);
    ankiwire::appendString(out, 8, request.search);
    ankiwire::appendBool(out, 9, request.newCardsIgnoreReviewLimit);
    appendPackedFloats(out, 10, request.easyDaysPercentages);
    ankiwire::appendInt64(out, 11, request.reviewOrder);
    if (request.suspendAfterLapse) {
        // proto3 `optional`: presence matters, so a 0 threshold is still sent.
        ankiwire::appendTag(out, 12, 0);
        ankiwire::appendVarint(out, request.suspendAfterLapseCount);
    }
    if (request.historicalRetention != 0) {
        ankiwire::appendFloat(out, 13, request.historicalRetention);
    }
    ankiwire::appendInt64(out, 14, request.learningStepCount);
    ankiwire::appendInt64(out, 15, request.relearningStepCount);
    return out;
}

namespace {

// Reads both the packed (wire type 2) and unpacked (wire type 5) forms of a
// repeated float, appending to `out`.
bool readRepeatedFloat(ankiwire::Reader &reader, int wireType, QVector<float> *out, QString *error)
{
    if (wireType == 5) {
        const auto bytes = reader.readFixedBytes(4);
        if (!bytes) {
            fail(error, reader.error());
            return false;
        }
        out->push_back(readLittleEndianFloat(bytes->constData()));
        return true;
    }
    if (wireType != 2) {
        return reader.skip(wireType);
    }
    const auto blob = reader.readLengthDelimited();
    if (!blob) {
        fail(error, reader.error());
        return false;
    }
    if (blob->size() % 4 != 0) {
        fail(error, QStringLiteral("重复浮点字段长度异常"));
        return false;
    }
    for (int i = 0; i < blob->size(); i += 4) {
        out->push_back(readLittleEndianFloat(blob->constData() + i));
    }
    return true;
}

bool readRepeatedVarint(ankiwire::Reader &reader, int wireType, QVector<uint32_t> *out,
                        QString *error)
{
    if (wireType == 0) {
        const auto value = reader.readVarint();
        if (!value) {
            fail(error, reader.error());
            return false;
        }
        out->push_back(static_cast<uint32_t>(*value));
        return true;
    }
    if (wireType != 2) {
        return reader.skip(wireType);
    }
    const auto blob = reader.readLengthDelimited();
    if (!blob) {
        fail(error, reader.error());
        return false;
    }
    ankiwire::Reader packed(*blob);
    while (!packed.atEnd()) {
        const auto value = packed.readVarint();
        if (!value) {
            fail(error, packed.error());
            return false;
        }
        out->push_back(static_cast<uint32_t>(*value));
    }
    return true;
}

} // namespace

FsrsReviewSimulation decodeSimulateFsrsReview(const QByteArray &reply, QString *error)
{
    FsrsReviewSimulation simulation;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        bool ok = true;
        switch (tag->first) {
        case 1:
            ok = readRepeatedFloat(reader, tag->second, &simulation.accumulatedKnowledge, error);
            break;
        case 2:
            ok = readRepeatedVarint(reader, tag->second, &simulation.dailyReviewCount, error);
            break;
        case 3:
            ok = readRepeatedVarint(reader, tag->second, &simulation.dailyNewCount, error);
            break;
        case 4:
            ok = readRepeatedFloat(reader, tag->second, &simulation.dailyTimeCost, error);
            break;
        default:
            ok = reader.skip(tag->second);
            break;
        }
        if (!ok) {
            if (error && error->isEmpty()) {
                *error = reader.error();
            }
            return {};
        }
    }
    return simulation;
}

FsrsWorkloadSimulation decodeSimulateFsrsWorkload(const QByteArray &reply, QString *error)
{
    FsrsWorkloadSimulation simulation;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 2 && tag->second == 5) {
            const auto bytes = reader.readFixedBytes(4);
            if (!bytes) {
                fail(error, reader.error());
                return {};
            }
            simulation.reviewlessEndMemorized = readLittleEndianFloat(bytes->constData());
            continue;
        }
        if ((tag->first == 1 || tag->first == 3 || tag->first == 4) && tag->second == 2) {
            const auto entry = reader.readLengthDelimited();
            if (!entry) {
                fail(error, reader.error());
                return {};
            }
            ankiwire::Reader entryReader(*entry);
            uint32_t key = 0;
            float floatValue = 0;
            uint32_t intValue = 0;
            while (!entryReader.atEnd()) {
                const auto inner = entryReader.nextTag();
                if (!inner) {
                    fail(error, entryReader.error());
                    return {};
                }
                if (inner->first == 1 && inner->second == 0) {
                    const auto value = entryReader.readVarint();
                    if (!value) {
                        fail(error, entryReader.error());
                        return {};
                    }
                    key = static_cast<uint32_t>(*value);
                } else if (inner->first == 2 && inner->second == 5) {
                    const auto bytes = entryReader.readFixedBytes(4);
                    if (!bytes) {
                        fail(error, entryReader.error());
                        return {};
                    }
                    floatValue = readLittleEndianFloat(bytes->constData());
                } else if (inner->first == 2 && inner->second == 0) {
                    const auto value = entryReader.readVarint();
                    if (!value) {
                        fail(error, entryReader.error());
                        return {};
                    }
                    intValue = static_cast<uint32_t>(*value);
                } else if (!entryReader.skip(inner->second)) {
                    fail(error, entryReader.error());
                    return {};
                }
            }
            if (tag->first == 1) {
                simulation.cost.insert(key, floatValue);
            } else if (tag->first == 3) {
                simulation.memorized.insert(key, floatValue);
            } else {
                simulation.reviewCount.insert(key, intValue);
            }
            continue;
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    return simulation;
}

QByteArray encodeComputeFsrsParamsRequest(const FsrsParamsRequest &request)
{
    QByteArray out;
    ankiwire::appendString(out, 1, request.search);
    appendPackedFloats(out, 2, request.currentParams);
    if (request.ignoreRevlogsBeforeMs > 0) {
        ankiwire::appendTag(out, 3, 0);
        ankiwire::appendVarint(out, static_cast<quint64>(request.ignoreRevlogsBeforeMs));
    }
    ankiwire::appendInt64(out, 4, request.numOfRelearningSteps);
    ankiwire::appendBool(out, 5, request.healthCheck);
    return out;
}

FsrsParamsResult decodeComputeFsrsParams(const QByteArray &reply, QString *error)
{
    FsrsParamsResult result;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        bool ok = true;
        switch (tag->first) {
        case 1:
            ok = readRepeatedFloat(reader, tag->second, &result.params, error);
            break;
        case 2:
            if (tag->second == 0) {
                const auto value = reader.readVarint();
                if (value) {
                    result.fsrsItems = static_cast<uint32_t>(*value);
                } else {
                    ok = false;
                }
            } else {
                ok = reader.skip(tag->second);
            }
            break;
        case 3:
            if (tag->second == 0) {
                const auto value = reader.readVarint();
                if (value) {
                    result.healthCheckPassed = *value != 0;
                } else {
                    ok = false;
                }
            } else {
                ok = reader.skip(tag->second);
            }
            break;
        default:
            ok = reader.skip(tag->second);
            break;
        }
        if (!ok) {
            if (error && error->isEmpty()) {
                *error = reader.error();
            }
            return {};
        }
    }
    return result;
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
        // Empty fields are meaningful here: dropping one would shift the
        // following fields and fail the notetype's field-count check.
        ankiwire::appendBytes(body, 7, field.toUtf8());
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
            ankiwire::appendBytes(body, 7, field.toUtf8());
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

QByteArray encodeSetDeckRequest(const QVector<qint64> &cardIds, qint64 deckId)
{
    // anki.cards.SetDeckRequest { repeated int64 card_ids = 1; int64 deck_id = 2; }
    QByteArray out;
    for (qint64 cardId : cardIds) {
        ankiwire::appendInt64(out, 1, cardId);
    }
    ankiwire::appendInt64(out, 2, deckId);
    return out;
}

QByteArray encodeSetFlagList(const QVector<qint64> &cardIds, uint32_t flag)
{
    // anki.cards.SetFlagRequest { repeated int64 card_ids = 1; uint32 flag = 2; }
    QByteArray out;
    for (qint64 cardId : cardIds) {
        ankiwire::appendInt64(out, 1, cardId);
    }
    if (flag != 0) {
        ankiwire::appendInt64(out, 2, flag);
    }
    return out;
}

QByteArray encodeGradeNowRequest(const QVector<qint64> &cardIds, int rating)
{
    // anki.scheduler.GradeNowRequest { repeated int64 card_ids = 1;
    //   CardAnswer.Rating rating = 2; }
    QByteArray out;
    for (qint64 cardId : cardIds) {
        ankiwire::appendInt64(out, 1, cardId);
    }
    ankiwire::appendInt64(out, 2, rating);
    return out;
}

QByteArray encodeSortCardsRequest(const QVector<qint64> &cardIds, uint32_t startingFrom,
                                  uint32_t stepSize, bool randomize, bool shiftExisting)
{
    // anki.scheduler.SortCardsRequest { repeated int64 card_ids = 1;
    //   uint32 starting_from = 2; uint32 step_size = 3; bool randomize = 4;
    //   bool shift_existing = 5; }
    QByteArray out;
    for (qint64 cardId : cardIds) {
        ankiwire::appendInt64(out, 1, cardId);
    }
    if (startingFrom != 0) {
        ankiwire::appendInt64(out, 2, static_cast<qint64>(startingFrom));
    }
    if (stepSize != 0) {
        ankiwire::appendInt64(out, 3, static_cast<qint64>(stepSize));
    }
    if (randomize) {
        ankiwire::appendBool(out, 4, true);
    }
    if (shiftExisting) {
        ankiwire::appendBool(out, 5, true);
    }
    return out;
}

RepositionDefaults decodeRepositionDefaults(const QByteArray &reply, QString *error)
{
    // anki.scheduler.RepositionDefaultsResponse { bool random = 1; bool shift = 2; }
    RepositionDefaults defaults;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag.has_value()) {
            if (error) *error = QStringLiteral("重新定位默认值回复被截断");
            break;
        }
        if (tag->second != 0) {
            if (!reader.skip(tag->second) && error) {
                *error = QStringLiteral("重新定位默认值字段无效");
            }
            continue;
        }
        const auto value = reader.readVarint();
        if (!value.has_value()) {
            if (error) *error = QStringLiteral("重新定位默认值字段无效");
            break;
        }
        if (tag->first == 1) {
            defaults.random = *value != 0;
        } else if (tag->first == 2) {
            defaults.shift = *value != 0;
        }
    }
    return defaults;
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

QByteArray encodeUnburyDeckRequest(qint64 deckId, int mode)
{
    // UnburyDeckRequest { int64 deck_id = 1; Mode mode = 2; }
    QByteArray out;
    ankiwire::appendInt64(out, 1, deckId);
    ankiwire::appendInt64(out, 2, mode);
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

QByteArray encodeAddMediaFromPath(const QString &path)
{
    QByteArray out;
    ankiwire::appendString(out, 1, path);
    return out;
}

QString decodeString(const QByteArray &reply, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, QStringLiteral("String 截断"));
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            return QString::fromUtf8(*value);
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    return {};
}

QByteArray encodeCompareAnswer(const QString &expected, const QString &provided, bool combining)
{
    // CompareAnswerRequest { string expected = 1; string provided = 2;
    //                        bool combining = 3; }
    QByteArray out;
    ankiwire::appendBytes(out, 1, expected.toUtf8());
    ankiwire::appendBytes(out, 2, provided.toUtf8());
    ankiwire::appendBool(out, 3, combining);
    return out;
}

QByteArray encodeExtractClozeForTyping(const QString &text, uint32_t ordinal)
{
    // ExtractClozeForTypingRequest { string text = 1; uint32 ordinal = 2; }
    QByteArray out;
    ankiwire::appendBytes(out, 1, text.toUtf8());
    ankiwire::appendInt64(out, 2, ordinal);
    return out;
}

QByteArray encodeNoteFieldsCheck(qint64 notetypeId, const QStringList &fields)
{
    // Note { int64 notetype_id = 3; repeated string fields = 7; }
    QByteArray out;
    ankiwire::appendInt64(out, 3, notetypeId);
    for (const QString &field : fields) {
        ankiwire::appendBytes(out, 7, field.toUtf8());
    }
    return out;
}

int decodeNoteFieldsCheckState(const QByteArray &reply, QString *error)
{
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, QStringLiteral("NoteFieldsCheckResponse 截断"));
            return -1;
        }
        if (tag->first == 1 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return -1;
            }
            return static_cast<int>(*value);
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return -1;
        }
    }
    return 0; // NORMAL: proto3 elides the default state.
}

QByteArray encodeCompleteTag(const QString &input, uint32_t matchLimit)
{
    QByteArray out;
    ankiwire::appendString(out, 1, input);
    if (matchLimit > 0) {
        ankiwire::appendTag(out, 2, 0);
        ankiwire::appendVarint(out, matchLimit);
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

QByteArray encodeRenameTagsRequest(const QString &currentPrefix, const QString &newPrefix)
{
    QByteArray out;
    ankiwire::appendString(out, 1, currentPrefix);
    ankiwire::appendString(out, 2, newPrefix);
    return out;
}

QByteArray encodeReparentTagsRequest(const QStringList &tags, const QString &newParent)
{
    QByteArray out;
    for (const QString &tag : tags) {
        ankiwire::appendString(out, 1, tag);
    }
    ankiwire::appendString(out, 2, newParent);
    return out;
}

QByteArray encodeFindAndReplaceTagRequest(const QVector<qint64> &noteIds, const QString &search,
                                          const QString &replacement, bool regex, bool matchCase)
{
    // FindAndReplaceTagRequest { repeated int64 note_ids = 1; string search = 2;
    //   string replacement = 3; bool regex = 4; bool match_case = 5; }
    // An empty note_ids list is the backend's "all notes" arm.
    QByteArray out;
    for (qint64 noteId : noteIds) {
        ankiwire::appendInt64(out, 1, noteId);
    }
    ankiwire::appendString(out, 2, search);
    // The replacement is written even when empty: empty means "delete the
    // matching tags", and appendString() would elide it like an unset field.
    ankiwire::appendBytes(out, 3, replacement.toUtf8());
    ankiwire::appendBool(out, 4, regex);
    ankiwire::appendBool(out, 5, matchCase);
    return out;
}

namespace {

bool decodeTagTreeNodeBody(const QByteArray &body, TagTreeNode *node, QString *error)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return false;
            }
            node->name = QString::fromUtf8(*value);
        } else if (tag->first == 2 && tag->second == 2) {
            const auto childBody = reader.readLengthDelimited();
            if (!childBody) {
                fail(error, reader.error());
                return false;
            }
            TagTreeNode child;
            if (!decodeTagTreeNodeBody(*childBody, &child, error)) {
                return false;
            }
            node->children << child;
        } else if (tag->first == 3 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return false;
            }
            node->level = static_cast<uint32_t>(*value);
        } else if (tag->first == 4 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return false;
            }
            node->collapsed = *value != 0;
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return false;
        }
    }
    return true;
}

} // namespace

TagTreeNode decodeTagTree(const QByteArray &reply, QString *error)
{
    TagTreeNode root;
    if (!decodeTagTreeNodeBody(reply, &root, error)) {
        return {};
    }
    return root;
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

QByteArray encodeCsvMetadataRequest(const QString &path, qint64 notetypeId, qint64 deckId)
{
    // CsvMetadataRequest { string path = 1; optional delimiter = 2;
    //   optional int64 notetype_id = 3; optional int64 deck_id = 4;
    //   optional bool is_html = 5; }. Zero ids mean "let the backend sniff
    //   the file and fall back to defaults".
    QByteArray out;
    ankiwire::appendString(out, 1, path);
    ankiwire::appendInt64(out, 3, notetypeId);
    ankiwire::appendInt64(out, 4, deckId);
    return out;
}

QByteArray encodeImportCsvRequest(const QString &path, const QByteArray &metadataRaw)
{
    // ImportCsvRequest { string path = 1; CsvMetadata metadata = 2; }. The
    // metadata is passed through verbatim from get_csv_metadata, so the shell
    // never has to mirror the whole CsvMetadata oneof/field mapping.
    QByteArray out;
    ankiwire::appendString(out, 1, path);
    ankiwire::appendMessage(out, 2, metadataRaw);
    return out;
}

QByteArray encodeImportJsonFile(const QString &path)
{
    // import_json_file takes generic.String { string val = 1; }
    QByteArray out;
    ankiwire::appendString(out, 1, path);
    return out;
}

QByteArray encodeExportNoteCsvRequest(const QString &outPath, bool withHtml, bool withTags,
                                      bool withDeck, bool withNotetype, bool withGuid)
{
    // ExportNoteCsvRequest { string out_path = 1; bool with_html = 2;
    //   bool with_tags = 3; bool with_deck = 4; bool with_notetype = 5;
    //   bool with_guid = 6; ExportLimit limit = 7; }
    QByteArray out;
    ankiwire::appendString(out, 1, outPath);
    ankiwire::appendBool(out, 2, withHtml);
    ankiwire::appendBool(out, 3, withTags);
    ankiwire::appendBool(out, 4, withDeck);
    ankiwire::appendBool(out, 5, withNotetype);
    ankiwire::appendBool(out, 6, withGuid);
    // whole_collection is an empty-message oneof arm.
    ankiwire::appendMessage(out, 7);
    return out;
}

QByteArray encodeExportCardCsvRequest(const QString &outPath, bool withHtml)
{
    // ExportCardCsvRequest { string out_path = 1; bool with_html = 2;
    //   ExportLimit limit = 3; }
    QByteArray out;
    ankiwire::appendString(out, 1, outPath);
    ankiwire::appendBool(out, 2, withHtml);
    ankiwire::appendMessage(out, 3);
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

QByteArray encodeExportDeckRequest(const QString &outPath, qint64 deckId, bool withScheduling,
                                   bool withDeckConfigs, bool withMedia, bool legacy)
{
    QByteArray options;
    ankiwire::appendBool(options, 1, withScheduling);
    ankiwire::appendBool(options, 2, withDeckConfigs);
    ankiwire::appendBool(options, 3, withMedia);
    ankiwire::appendBool(options, 4, legacy);

    // ExportLimit { oneof limit { generic.Empty whole_collection = 1;
    //   int64 deck_id = 2; … } }
    QByteArray limit;
    ankiwire::appendInt64(limit, 2, deckId);
    QByteArray out;
    ankiwire::appendString(out, 1, outPath);
    ankiwire::appendMessage(out, 2, options);
    ankiwire::appendMessage(out, 3, limit);
    return out;
}

QByteArray encodeCreateBackupRequest(const QString &backupFolder, bool force, bool waitForCompletion)
{
    QByteArray out;
    ankiwire::appendString(out, 1, backupFolder);
    ankiwire::appendBool(out, 2, force);
    ankiwire::appendBool(out, 3, waitForCompletion);
    return out;
}

bool decodeBool(const QByteArray &reply, QString *error)
{
    bool value = false;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        if (tag->first == 1 && tag->second == 0) {
            const auto raw = reader.readVarint();
            if (!raw) {
                fail(error, reader.error());
                return false;
            }
            value = *raw != 0;
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return false;
        }
    }
    fail(error, QString());
    return value;
}

QStringList decodeCheckDatabase(const QByteArray &reply, QString *error)
{
    QStringList problems;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            problems << QString::fromUtf8(*value);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    return problems;
}

QByteArray encodeTrashMediaFilesRequest(const QStringList &fileNames)
{
    QByteArray out;
    for (const QString &name : fileNames) {
        ankiwire::appendString(out, 1, name);
    }
    return out;
}

MediaCheckData decodeCheckMedia(const QByteArray &reply, QString *error)
{
    MediaCheckData data;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.unused << QString::fromUtf8(*value);
        } else if (tag->first == 2 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.missing << QString::fromUtf8(*value);
        } else if (tag->first == 3 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.missingMediaNotes << static_cast<qint64>(*value);
        } else if (tag->first == 3 && tag->second == 2) {
            // proto3 packs repeated int64: one length-delimited blob of varints
            const auto blob = reader.readLengthDelimited();
            if (!blob) {
                fail(error, reader.error());
                return {};
            }
            ankiwire::Reader packed(*blob);
            while (!packed.atEnd()) {
                const auto value = packed.readVarint();
                if (!value) {
                    fail(error, packed.error());
                    return {};
                }
                data.missingMediaNotes << static_cast<qint64>(*value);
            }
        } else if (tag->first == 4 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.report = QString::fromUtf8(*value);
        } else if (tag->first == 5 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.haveTrash = *value != 0;
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    return data;
}

EmptyCardsData decodeEmptyCards(const QByteArray &reply, QString *error)
{
    EmptyCardsData data;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            data.report = QString::fromUtf8(*value);
        } else if (tag->first == 2 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return {};
            }
            EmptyNoteCards note;
            ankiwire::Reader noteReader(*body);
            while (!noteReader.atEnd()) {
                const auto noteTag = noteReader.nextTag();
                if (!noteTag) {
                    fail(error, noteReader.error());
                    return {};
                }
                if (noteTag->first == 1 && noteTag->second == 0) {
                    const auto value = noteReader.readVarint();
                    if (!value) {
                        fail(error, noteReader.error());
                        return {};
                    }
                    note.noteId = static_cast<qint64>(*value);
                } else if (noteTag->first == 2 && noteTag->second == 0) {
                    const auto value = noteReader.readVarint();
                    if (!value) {
                        fail(error, noteReader.error());
                        return {};
                    }
                    note.cardIds << static_cast<qint64>(*value);
                } else if (noteTag->first == 3 && noteTag->second == 0) {
                    const auto value = noteReader.readVarint();
                    if (!value) {
                        fail(error, noteReader.error());
                        return {};
                    }
                    note.willDeleteNote = *value != 0;
                } else if (!noteReader.skip(noteTag->second)) {
                    fail(error, noteReader.error());
                    return {};
                }
            }
            data.notes << note;
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    return data;
}

QByteArray encodeRemoveCardsRequest(const QVector<qint64> &cardIds)
{
    QByteArray out;
    for (qint64 id : cardIds) {
        ankiwire::appendInt64(out, 1, id);
    }
    return out;
}

qint64 decodeOpChangesWithCount(const QByteArray &reply, QString *error)
{
    qint64 count = 0;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return -1;
        }
        if (tag->first == 2 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                fail(error, reader.error());
                return -1;
            }
            count = static_cast<qint64>(*value);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return -1;
        }
    }
    fail(error, QString());
    return count;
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

namespace {

// Unlike the proto3-default-eliding appendInt64, an `optional` field with an
// explicit 0 must still be written so "set to zero" stays distinguishable from
// "not present".
void appendInt64Always(QByteArray &out, int field, qint64 value)
{
    ankiwire::appendTag(out, field, 0);
    ankiwire::appendVarint(out, static_cast<quint64>(value));
}

void appendUInt32Always(QByteArray &out, int field, uint32_t value)
{
    ankiwire::appendTag(out, field, 0);
    ankiwire::appendVarint(out, static_cast<quint64>(value));
}

// generic.UInt32 { uint32 val = 1; } — the notetype ordinal wrapper.
void appendUInt32Message(QByteArray &out, int field, uint32_t value)
{
    QByteArray body;
    if (value != 0) {
        ankiwire::appendTag(body, 1, 0);
        ankiwire::appendVarint(body, static_cast<quint64>(value));
    }
    ankiwire::appendMessage(out, field, body);
}

uint32_t decodeUInt32Message(const QByteArray &body)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return 0;
        }
        if (tag->first == 1 && tag->second == 0) {
            const auto value = reader.readVarint();
            return value ? static_cast<uint32_t>(*value) : 0;
        }
        if (!reader.skip(tag->second)) {
            return 0;
        }
    }
    return 0;
}

bool readBool(ankiwire::Reader &reader, bool *target)
{
    const auto value = reader.readVarint();
    if (!value) {
        return false;
    }
    *target = *value != 0;
    return true;
}

bool readUInt32(ankiwire::Reader &reader, uint32_t *target)
{
    const auto value = reader.readVarint();
    if (!value) {
        return false;
    }
    *target = static_cast<uint32_t>(*value);
    return true;
}

bool readInt64(ankiwire::Reader &reader, qint64 *target)
{
    const auto value = reader.readVarint();
    if (!value) {
        return false;
    }
    *target = static_cast<qint64>(*value);
    return true;
}

bool readString(ankiwire::Reader &reader, QString *target)
{
    const auto value = reader.readLengthDelimited();
    if (!value) {
        return false;
    }
    *target = QString::fromUtf8(*value);
    return true;
}

bool readBytes(ankiwire::Reader &reader, QByteArray *target)
{
    const auto value = reader.readLengthDelimited();
    if (!value) {
        return false;
    }
    *target = *value;
    return true;
}

bool decodeFieldConfig(const QByteArray &body, NotetypeFieldData *field, QString *error)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        bool ok = true;
        switch (tag->first) {
        case 1:
            ok = readBool(reader, &field->sticky);
            break;
        case 2:
            ok = readBool(reader, &field->rtl);
            break;
        case 3:
            ok = readString(reader, &field->fontName);
            break;
        case 4:
            ok = readUInt32(reader, &field->fontSize);
            break;
        case 5:
            ok = readString(reader, &field->description);
            break;
        case 6:
            ok = readBool(reader, &field->plainText);
            break;
        case 7:
            ok = readBool(reader, &field->collapsed);
            break;
        case 8:
            ok = readBool(reader, &field->excludeFromSearch);
            break;
        case 9:
            field->hasId = true;
            ok = readInt64(reader, &field->id);
            break;
        case 10:
            field->hasTag = true;
            ok = readUInt32(reader, &field->tag);
            break;
        case 11:
            ok = readBool(reader, &field->preventDeletion);
            break;
        case 255:
            ok = readBytes(reader, &field->other);
            break;
        default:
            ok = reader.skip(tag->second);
            break;
        }
        if (!ok) {
            fail(error, reader.error());
            return false;
        }
    }
    return true;
}

bool decodeField(const QByteArray &body, NotetypeFieldData *field, QString *error)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto ord = reader.readLengthDelimited();
            if (!ord) {
                fail(error, reader.error());
                return false;
            }
            field->ord = decodeUInt32Message(*ord);
        } else if (tag->first == 2 && tag->second == 2) {
            if (!readString(reader, &field->name)) {
                fail(error, reader.error());
                return false;
            }
        } else if (tag->first == 5 && tag->second == 2) {
            const auto config = reader.readLengthDelimited();
            if (!config || !decodeFieldConfig(*config, field, error)) {
                fail(error, reader.error());
                return false;
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return false;
        }
    }
    return true;
}

bool decodeTemplateConfig(const QByteArray &body, NotetypeTemplateData *templ, QString *error)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        bool ok = true;
        switch (tag->first) {
        case 1:
            ok = readString(reader, &templ->qFormat);
            break;
        case 2:
            ok = readString(reader, &templ->aFormat);
            break;
        case 3:
            ok = readString(reader, &templ->qFormatBrowser);
            break;
        case 4:
            ok = readString(reader, &templ->aFormatBrowser);
            break;
        case 5:
            ok = readInt64(reader, &templ->targetDeckId);
            break;
        case 6:
            ok = readString(reader, &templ->browserFontName);
            break;
        case 7:
            ok = readUInt32(reader, &templ->browserFontSize);
            break;
        case 8:
            templ->hasId = true;
            ok = readInt64(reader, &templ->id);
            break;
        case 255:
            ok = readBytes(reader, &templ->other);
            break;
        default:
            ok = reader.skip(tag->second);
            break;
        }
        if (!ok) {
            fail(error, reader.error());
            return false;
        }
    }
    return true;
}

bool decodeTemplate(const QByteArray &body, NotetypeTemplateData *templ, QString *error)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto ord = reader.readLengthDelimited();
            if (!ord) {
                fail(error, reader.error());
                return false;
            }
            templ->ord = decodeUInt32Message(*ord);
        } else if (tag->first == 2 && tag->second == 2) {
            if (!readString(reader, &templ->name)) {
                fail(error, reader.error());
                return false;
            }
        } else if (tag->first == 5 && tag->second == 2) {
            const auto config = reader.readLengthDelimited();
            if (!config || !decodeTemplateConfig(*config, templ, error)) {
                fail(error, reader.error());
                return false;
            }
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return false;
        }
    }
    return true;
}

bool decodeNotetypeConfig(const QByteArray &body, NotetypeData *notetype, QString *error)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return false;
        }
        bool ok = true;
        switch (tag->first) {
        case 1: {
            uint32_t kind = 0;
            ok = readUInt32(reader, &kind);
            notetype->kind = static_cast<int>(kind);
            break;
        }
        case 2:
            ok = readUInt32(reader, &notetype->sortFieldIdx);
            break;
        case 3:
            ok = readString(reader, &notetype->css);
            break;
        case 5:
            ok = readString(reader, &notetype->latexPre);
            break;
        case 6:
            ok = readString(reader, &notetype->latexPost);
            break;
        case 7:
            ok = readBool(reader, &notetype->latexSvg);
            break;
        case 9: {
            uint32_t stock = 0;
            ok = readUInt32(reader, &stock);
            notetype->originalStockKind = static_cast<int>(stock);
            break;
        }
        case 10:
            notetype->hasOriginalId = true;
            ok = readInt64(reader, &notetype->originalId);
            break;
        case 255:
            ok = readBytes(reader, &notetype->other);
            break;
        default:
            ok = reader.skip(tag->second);
            break;
        }
        if (!ok) {
            fail(error, reader.error());
            return false;
        }
    }
    return true;
}

} // namespace

QByteArray encodeNotetypeId(qint64 notetypeId)
{
    // anki.notetypes.NotetypeId { int64 ntid = 1; }
    QByteArray out;
    ankiwire::appendInt64(out, 1, notetypeId);
    return out;
}

QByteArray encodeJson(const QByteArray &json)
{
    // anki.generic.Json { bytes json = 1; }
    QByteArray out;
    ankiwire::appendBytes(out, 1, json);
    return out;
}

QByteArray encodeStockNotetype(int kind)
{
    // anki.notetypes.StockNotetype { Kind kind = 1; }
    QByteArray out;
    ankiwire::appendInt64(out, 1, kind);
    return out;
}

QByteArray encodeRestoreNotetypeToStock(qint64 notetypeId, int forceKind)
{
    // anki.notetypes.RestoreNotetypeToStockRequest { NotetypeId notetype_id = 1;
    //   optional StockNotetype.Kind force_kind = 2; }
    QByteArray out;
    ankiwire::appendMessage(out, 1, encodeNotetypeId(notetypeId));
    if (forceKind >= 0) {
        ankiwire::appendInt64(out, 2, forceKind);
    }
    return out;
}

QByteArray encodeNotetype(const NotetypeData &nt)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, nt.id);
    ankiwire::appendString(out, 2, nt.name);

    QByteArray cfg;
    ankiwire::appendInt64(cfg, 1, nt.kind);
    if (nt.sortFieldIdx != 0) {
        appendUInt32Always(cfg, 2, nt.sortFieldIdx);
    }
    ankiwire::appendString(cfg, 3, nt.css);
    ankiwire::appendString(cfg, 5, nt.latexPre);
    ankiwire::appendString(cfg, 6, nt.latexPost);
    ankiwire::appendBool(cfg, 7, nt.latexSvg);
    ankiwire::appendInt64(cfg, 9, nt.originalStockKind);
    if (nt.hasOriginalId) {
        appendInt64Always(cfg, 10, nt.originalId);
    }
    if (!nt.other.isEmpty()) {
        ankiwire::appendBytes(cfg, 255, nt.other);
    }
    ankiwire::appendMessage(out, 7, cfg);

    for (const auto &field : nt.fields) {
        QByteArray fieldBody;
        appendUInt32Message(fieldBody, 1, field.ord);
        ankiwire::appendString(fieldBody, 2, field.name);
        QByteArray fieldCfg;
        ankiwire::appendBool(fieldCfg, 1, field.sticky);
        ankiwire::appendBool(fieldCfg, 2, field.rtl);
        ankiwire::appendString(fieldCfg, 3, field.fontName);
        if (field.fontSize != 0) {
            appendUInt32Always(fieldCfg, 4, field.fontSize);
        }
        ankiwire::appendString(fieldCfg, 5, field.description);
        ankiwire::appendBool(fieldCfg, 6, field.plainText);
        ankiwire::appendBool(fieldCfg, 7, field.collapsed);
        ankiwire::appendBool(fieldCfg, 8, field.excludeFromSearch);
        if (field.hasId) {
            appendInt64Always(fieldCfg, 9, field.id);
        }
        if (field.hasTag) {
            appendUInt32Always(fieldCfg, 10, field.tag);
        }
        ankiwire::appendBool(fieldCfg, 11, field.preventDeletion);
        if (!field.other.isEmpty()) {
            ankiwire::appendBytes(fieldCfg, 255, field.other);
        }
        ankiwire::appendMessage(fieldBody, 5, fieldCfg);
        ankiwire::appendMessage(out, 8, fieldBody);
    }

    for (const auto &templ : nt.templates) {
        QByteArray templBody;
        appendUInt32Message(templBody, 1, templ.ord);
        ankiwire::appendString(templBody, 2, templ.name);
        QByteArray templCfg;
        ankiwire::appendString(templCfg, 1, templ.qFormat);
        ankiwire::appendString(templCfg, 2, templ.aFormat);
        ankiwire::appendString(templCfg, 3, templ.qFormatBrowser);
        ankiwire::appendString(templCfg, 4, templ.aFormatBrowser);
        ankiwire::appendInt64(templCfg, 5, templ.targetDeckId);
        ankiwire::appendString(templCfg, 6, templ.browserFontName);
        if (templ.browserFontSize != 0) {
            appendUInt32Always(templCfg, 7, templ.browserFontSize);
        }
        if (templ.hasId) {
            appendInt64Always(templCfg, 8, templ.id);
        }
        if (!templ.other.isEmpty()) {
            ankiwire::appendBytes(templCfg, 255, templ.other);
        }
        ankiwire::appendMessage(templBody, 5, templCfg);
        ankiwire::appendMessage(out, 9, templBody);
    }

    return out;
}

NotetypeData decodeNotetype(const QByteArray &reply, QString *error)
{
    NotetypeData notetype;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 0) {
            if (!readInt64(reader, &notetype.id)) {
                fail(error, reader.error());
                return {};
            }
        } else if (tag->first == 2 && tag->second == 2) {
            if (!readString(reader, &notetype.name)) {
                fail(error, reader.error());
                return {};
            }
        } else if (tag->first == 7 && tag->second == 2) {
            const auto config = reader.readLengthDelimited();
            if (!config || !decodeNotetypeConfig(*config, &notetype, error)) {
                fail(error, reader.error());
                return {};
            }
        } else if (tag->first == 8 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return {};
            }
            NotetypeFieldData field;
            if (!decodeField(*body, &field, error)) {
                return {};
            }
            notetype.fields.push_back(field);
        } else if (tag->first == 9 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return {};
            }
            NotetypeTemplateData templ;
            if (!decodeTemplate(*body, &templ, error)) {
                return {};
            }
            notetype.templates.push_back(templ);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return notetype;
}

QVector<NotetypeUseCount> decodeNotetypeUseCounts(const QByteArray &reply, QString *error)
{
    QVector<NotetypeUseCount> counts;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto entry = reader.readLengthDelimited();
            if (!entry) {
                fail(error, reader.error());
                return {};
            }
            NotetypeUseCount count;
            ankiwire::Reader entryReader(*entry);
            while (!entryReader.atEnd()) {
                const auto field = entryReader.nextTag();
                if (!field) {
                    fail(error, entryReader.error());
                    return {};
                }
                bool ok = true;
                switch (field->first) {
                case 1:
                    ok = readInt64(entryReader, &count.id);
                    break;
                case 2:
                    ok = readString(entryReader, &count.name);
                    break;
                case 3:
                    ok = readUInt32(entryReader, &count.useCount);
                    break;
                default:
                    ok = entryReader.skip(field->second);
                    break;
                }
                if (!ok) {
                    fail(error, entryReader.error());
                    return {};
                }
            }
            counts.push_back(count);
        } else if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return counts;
}

QByteArray encodeGetChangeNotetypeInfo(qint64 oldNotetypeId, qint64 newNotetypeId)
{
    // anki.notetypes.GetChangeNotetypeInfoRequest { old_notetype_id = 1;
    //   new_notetype_id = 2; }
    QByteArray out;
    ankiwire::appendInt64(out, 1, oldNotetypeId);
    ankiwire::appendInt64(out, 2, newNotetypeId);
    return out;
}

namespace {

void appendInt32Always(QByteArray &out, int field, int value)
{
    // 0 is a valid mapping ("source field/template 0"), so unlike appendInt64
    // this must not elide it. Negative values are sign-extended to 64 bits,
    // which is how protobuf encodes a negative int32.
    ankiwire::appendTag(out, field, 0);
    ankiwire::appendVarint(out, static_cast<quint64>(static_cast<qint64>(value)));
}

void readInt32Array(ankiwire::Reader &reader, int wireType, QVector<int> *target)
{
    if (wireType == 0) {
        const auto value = reader.readVarint();
        if (value.has_value()) {
            target->push_back(static_cast<int32_t>(static_cast<uint32_t>(*value)));
        }
        return;
    }
    const auto packed = reader.readLengthDelimited();
    if (!packed.has_value()) {
        return;
    }
    ankiwire::Reader nested(*packed);
    while (!nested.atEnd()) {
        const auto value = nested.readVarint();
        if (!value.has_value()) {
            break;
        }
        target->push_back(static_cast<int32_t>(static_cast<uint32_t>(*value)));
    }
}

} // namespace

ChangeNotetypeInfo decodeChangeNotetypeInfo(const QByteArray &reply, QString *error)
{
    // anki.notetypes.ChangeNotetypeInfo { repeated string old_field_names = 1;
    //   repeated string old_template_names = 2; repeated string new_field_names = 3;
    //   repeated string new_template_names = 4; ChangeNotetypeRequest input = 5;
    //   string old_notetype_name = 6; }
    ChangeNotetypeInfo info;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            fail(error, reader.error());
            return {};
        }
        if (tag->second == 2 && tag->first >= 1 && tag->first <= 4) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                fail(error, reader.error());
                return {};
            }
            const QString text = QString::fromUtf8(*value);
            switch (tag->first) {
            case 1: info.oldFieldNames << text; break;
            case 2: info.oldTemplateNames << text; break;
            case 3: info.newFieldNames << text; break;
            case 4: info.newTemplateNames << text; break;
            default: break;
            }
            continue;
        }
        if (tag->first == 5 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                fail(error, reader.error());
                return {};
            }
            ankiwire::Reader input(*body);
            while (!input.atEnd()) {
                const auto inner = input.nextTag();
                if (!inner) {
                    fail(error, input.error());
                    return {};
                }
                if (inner->first == 2 || inner->first == 3) {
                    QVector<int> *target =
                        inner->first == 2 ? &info.newFields : &info.newTemplates;
                    readInt32Array(input, inner->second, target);
                    continue;
                }
                if (inner->second == 0) {
                    const auto value = input.readVarint();
                    if (!value) {
                        fail(error, input.error());
                        return {};
                    }
                    switch (inner->first) {
                    case 4: info.oldNotetypeId = static_cast<qint64>(*value); break;
                    case 5: info.newNotetypeId = static_cast<qint64>(*value); break;
                    case 6: info.currentSchema = static_cast<qint64>(*value); break;
                    case 8: info.isCloze = *value != 0; break;
                    default: break;
                    }
                    continue;
                }
                if (inner->second == 2 && inner->first == 7) {
                    const auto name = input.readLengthDelimited();
                    if (!name) {
                        fail(error, input.error());
                        return {};
                    }
                    info.oldNotetypeName = QString::fromUtf8(*name);
                    continue;
                }
                if (!input.skip(inner->second)) {
                    fail(error, input.error());
                    return {};
                }
            }
            continue;
        }
        if (tag->first == 6 && tag->second == 2) {
            const auto name = reader.readLengthDelimited();
            if (!name) {
                fail(error, reader.error());
                return {};
            }
            info.oldNotetypeName = QString::fromUtf8(*name);
            continue;
        }
        if (!reader.skip(tag->second)) {
            fail(error, reader.error());
            return {};
        }
    }
    fail(error, QString());
    return info;
}

QByteArray encodeChangeNotetype(const QVector<qint64> &noteIds, const ChangeNotetypeInfo &info)
{
    // anki.notetypes.ChangeNotetypeRequest { repeated int64 note_ids = 1;
    //   repeated int32 new_fields = 2; repeated int32 new_templates = 3;
    //   int64 old_notetype_id = 4; int64 new_notetype_id = 5;
    //   int64 current_schema = 6; string old_notetype_name = 7; bool is_cloze = 8; }
    QByteArray out;
    for (qint64 noteId : noteIds) {
        ankiwire::appendInt64(out, 1, noteId);
    }
    for (int mapping : info.newFields) {
        appendInt32Always(out, 2, mapping);
    }
    for (int mapping : info.newTemplates) {
        appendInt32Always(out, 3, mapping);
    }
    ankiwire::appendInt64(out, 4, info.oldNotetypeId);
    ankiwire::appendInt64(out, 5, info.newNotetypeId);
    ankiwire::appendInt64(out, 6, info.currentSchema);
    ankiwire::appendString(out, 7, info.oldNotetypeName);
    ankiwire::appendBool(out, 8, info.isCloze);
    return out;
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
