#include "stats_codec.h"

#include "proto_wire.h"

#include <cstring>

namespace {

bool readVarintField(ankiwire::Reader &reader, int wireType, quint64 *out)
{
    if (wireType != 0) {
        return false;
    }
    const auto value = reader.readVarint();
    if (!value) {
        return false;
    }
    *out = *value;
    return true;
}

// TrueRetention { uint32 young_passed = 1; young_failed = 2; mature_passed = 3; mature_failed = 4; }
bool decodeRetentionCell(const QByteArray &body, TrueRetentionCell *out)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (tag->second == 0) {
            quint64 value = 0;
            if (!readVarintField(reader, tag->second, &value)) {
                return false;
            }
            switch (tag->first) {
            case 1: out->youngPassed = static_cast<uint32_t>(value); break;
            case 2: out->youngFailed = static_cast<uint32_t>(value); break;
            case 3: out->maturePassed = static_cast<uint32_t>(value); break;
            case 4: out->matureFailed = static_cast<uint32_t>(value); break;
            default: break;
            }
        } else if (!reader.skip(tag->second)) {
            return false;
        }
    }
    return true;
}

// Today { uint32 answer_count = 1; … early_review_count = 9; }
bool decodeToday(const QByteArray &body, StatsToday *out)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (tag->second == 0) {
            quint64 value = 0;
            if (!readVarintField(reader, tag->second, &value)) {
                return false;
            }
            switch (tag->first) {
            case 1: out->answerCount = static_cast<uint32_t>(value); break;
            case 2: out->answerMillis = static_cast<uint32_t>(value); break;
            case 3: out->correctCount = static_cast<uint32_t>(value); break;
            case 4: out->matureCorrect = static_cast<uint32_t>(value); break;
            case 5: out->matureCount = static_cast<uint32_t>(value); break;
            case 6: out->learnCount = static_cast<uint32_t>(value); break;
            case 7: out->reviewCount = static_cast<uint32_t>(value); break;
            case 8: out->relearnCount = static_cast<uint32_t>(value); break;
            case 9: out->earlyReviewCount = static_cast<uint32_t>(value); break;
            default: break;
            }
        } else if (!reader.skip(tag->second)) {
            return false;
        }
    }
    return true;
}

// Reviews { uint32 learn = 1; relearn = 2; young = 3; mature = 4; filtered = 5; }
bool decodeDayReviews(const QByteArray &body, StatDayReviews *out)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (tag->second == 0) {
            quint64 value = 0;
            if (!readVarintField(reader, tag->second, &value)) {
                return false;
            }
            switch (tag->first) {
            case 1: out->learn = static_cast<uint32_t>(value); break;
            case 2: out->relearn = static_cast<uint32_t>(value); break;
            case 3: out->young = static_cast<uint32_t>(value); break;
            case 4: out->mature = static_cast<uint32_t>(value); break;
            case 5: out->filtered = static_cast<uint32_t>(value); break;
            default: break;
            }
        } else if (!reader.skip(tag->second)) {
            return false;
        }
    }
    return true;
}

// ReviewCountsAndTimes { map<int32, Reviews> count = 1; map<int32, Reviews> time = 2; }
// Map entries are length-delimited { int32 key = 1; Reviews value = 2; }; the
// time map stays unconsumed — the shell only surfaces count.
bool decodeReviewsMap(const QByteArray &body, QMap<int, StatDayReviews> *out)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto entry = reader.readLengthDelimited();
            if (!entry) {
                return false;
            }
            ankiwire::Reader entryReader(*entry);
            // proto3 map entries omit the key when it is 0, and day 0 (the
            // scheduling-today bucket) is exactly the case that hits this —
            // an absent key decodes as 0, it is not an error.
            qint64 key = 0;
            StatDayReviews value;
            bool ok = true;
            while (!entryReader.atEnd()) {
                const auto field = entryReader.nextTag();
                if (!field) {
                    ok = false;
                    break;
                }
                if (field->first == 1 && field->second == 0) {
                    const auto k = entryReader.readVarint();
                    if (!k) {
                        ok = false;
                        break;
                    }
                    key = static_cast<qint32>(static_cast<quint32>(*k));
                } else if (field->first == 2 && field->second == 2) {
                    const auto v = entryReader.readLengthDelimited();
                    if (!v || !decodeDayReviews(*v, &value)) {
                        ok = false;
                        break;
                    }
                } else if (!entryReader.skip(field->second)) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                return false;
            }
            out->insert(static_cast<int>(key), value);
        } else if (!reader.skip(tag->second)) {
            return false;
        }
    }
    return true;
}

// FsrsMemoryState { float stability = 1; float difficulty = 2; }
bool decodeMemoryState(const QByteArray &body, std::optional<float> *stability,
                       std::optional<float> *difficulty)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (tag->second == 5) {
            const auto bytes = reader.readFixedBytes(4);
            if (!bytes) {
                return false;
            }
            float value = 0.0f;
            memcpy(&value, bytes->constData(), 4);
            if (tag->first == 1) {
                *stability = value;
            } else if (tag->first == 2) {
                *difficulty = value;
            }
        } else if (!reader.skip(tag->second)) {
            return false;
        }
    }
    return true;
}

// StatsRevlogEntry { int64 time = 1; ReviewKind review_kind = 2; uint32 button_chosen = 3;
//   uint32 interval = 4; uint32 ease = 5; float taken_secs = 6; … uint32 last_interval = 8; }
bool decodeRevlogEntry(const QByteArray &body, CardRevlogEntry *out)
{
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (tag->second == 0) {
            quint64 value = 0;
            if (!readVarintField(reader, tag->second, &value)) {
                return false;
            }
            switch (tag->first) {
            case 1: out->time = static_cast<qint64>(value); break;
            case 2: out->reviewKind = static_cast<int>(value); break;
            case 3: out->buttonChosen = static_cast<uint32_t>(value); break;
            case 4: out->intervalSecs = static_cast<uint32_t>(value); break;
            case 5: out->easePermill = static_cast<uint32_t>(value); break;
            case 8: out->lastIntervalSecs = static_cast<uint32_t>(value); break;
            default: break;
            }
        } else if (tag->first == 6 && tag->second == 5) {
            const auto bytes = reader.readFixedBytes(4);
            if (!bytes) {
                return false;
            }
            memcpy(&out->takenSecs, bytes->constData(), 4);
        } else if (!reader.skip(tag->second)) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace ankodec {

QByteArray encodeGraphsRequest(const QString &search, uint32_t days)
{
    QByteArray out;
    ankiwire::appendString(out, 1, search);
    // appendInt64 elides zero, and days=0 must actually travel? No: rslib
    // treats 0 exactly like an absent field (revlog_start = epoch 0), so
    // eliding it is the same request.
    if (days != 0) {
        ankiwire::appendTag(out, 2, 0);
        ankiwire::appendVarint(out, days);
    }
    return out;
}

GraphsData decodeGraphsData(const QByteArray &reply, QString *error)
{
    error->clear();
    GraphsData out;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            *error = QStringLiteral("GraphsResponse 截断");
            return {};
        }
        const int field = tag->first;
        const int wire = tag->second;
        if (wire == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                *error = QStringLiteral("GraphsResponse 子消息截断");
                return {};
            }
            bool ok = true;
            switch (field) {
            case 4: ok = decodeToday(*body, &out.today); break;
            case 9: ok = decodeReviewsMap(*body, &out.reviews); break;
            case 15: {
                // TrueRetentionStats { TrueRetention today=1 … all_time=6; }
                ankiwire::Reader rr(*body);
                while (ok && !rr.atEnd()) {
                    const auto cellTag = rr.nextTag();
                    if (!cellTag) {
                        ok = false;
                        break;
                    }
                    if (cellTag->second == 2) {
                        const auto cell = rr.readLengthDelimited();
                        if (!cell) {
                            ok = false;
                            break;
                        }
                        TrueRetentionCell value;
                        ok = decodeRetentionCell(*cell, &value);
                        if (ok) {
                            switch (cellTag->first) {
                            case 1: out.trueRetention.today = value; break;
                            case 2: out.trueRetention.yesterday = value; break;
                            case 3: out.trueRetention.week = value; break;
                            case 4: out.trueRetention.month = value; break;
                            case 5: out.trueRetention.year = value; break;
                            case 6: out.trueRetention.allTime = value; break;
                            default: break;
                            }
                        }
                    } else {
                        ok = rr.skip(cellTag->second);
                    }
                }
                break;
            }
            default: break; // buttons/hours/future_due/… stay unconsumed
            }
            if (!ok) {
                *error = QStringLiteral("GraphsResponse 子消息解码失败");
                return {};
            }
        } else if (wire == 0) {
            quint64 value = 0;
            if (!readVarintField(reader, wire, &value)) {
                *error = QStringLiteral("GraphsResponse varint 截断");
                return {};
            }
            if (field == 10) {
                out.rolloverHour = static_cast<uint32_t>(value);
            } else if (field == 13) {
                out.fsrs = value != 0;
            }
        } else if (!reader.skip(wire)) {
            *error = QStringLiteral("GraphsResponse 未知字段截断");
            return {};
        }
    }
    return out;
}

CardStatsData decodeCardStats(const QByteArray &reply, QString *error)
{
    error->clear();
    CardStatsData out;
    ankiwire::Reader reader(reply);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            *error = QStringLiteral("CardStatsResponse 截断");
            return {};
        }
        const int field = tag->first;
        const int wire = tag->second;
        if (wire == 0) {
            quint64 value = 0;
            if (!readVarintField(reader, wire, &value)) {
                *error = QStringLiteral("CardStatsResponse varint 截断");
                return {};
            }
            switch (field) {
            case 2: out.cardId = static_cast<qint64>(value); break;
            case 3: out.noteId = static_cast<qint64>(value); break;
            case 5: out.added = static_cast<qint64>(value); break;
            case 6: out.firstReview = static_cast<qint64>(value); break;
            case 7: out.latestReview = static_cast<qint64>(value); break;
            case 8: out.dueDate = static_cast<qint64>(value); break;
            case 9: out.duePosition = static_cast<qint32>(static_cast<quint32>(value)); break;
            case 10: out.intervalDays = static_cast<uint32_t>(value); break;
            case 11: out.easePermill = static_cast<uint32_t>(value); break;
            case 12: out.reviews = static_cast<uint32_t>(value); break;
            case 13: out.lapses = static_cast<uint32_t>(value); break;
            default: break;
            }
        } else if (wire == 5) {
            const auto bytes = reader.readFixedBytes(4);
            if (!bytes) {
                *error = QStringLiteral("CardStatsResponse fixed32 截断");
                return {};
            }
            float value = 0.0f;
            memcpy(&value, bytes->constData(), 4);
            switch (field) {
            case 14: out.averageSecs = value; break;
            case 15: out.totalSecs = value; break;
            case 19: out.retrievability = value; break;
            default: break;
            }
        } else if (wire == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                *error = QStringLiteral("CardStatsResponse 子消息截断");
                return {};
            }
            switch (field) {
            case 1: {
                CardRevlogEntry entry;
                if (!decodeRevlogEntry(*body, &entry)) {
                    *error = QStringLiteral("CardStatsResponse revlog 解码失败");
                    return {};
                }
                out.revlog.append(entry);
                break;
            }
            case 4: out.deck = QString::fromUtf8(*body); break;
            case 16: out.cardType = QString::fromUtf8(*body); break;
            case 17: out.notetype = QString::fromUtf8(*body); break;
            case 18:
                if (!decodeMemoryState(*body, &out.stability, &out.difficulty)) {
                    *error = QStringLiteral("CardStatsResponse memory_state 解码失败");
                    return {};
                }
                break;
            default: break; // custom_data/preset/original_deck/fsrs_params stay unconsumed
            }
        } else if (!reader.skip(wire)) {
            *error = QStringLiteral("CardStatsResponse 未知字段截断");
            return {};
        }
    }
    return out;
}

QString intervalLabel(quint32 secs)
{
    if (secs == 0) {
        return QStringLiteral("—");
    }
    if (secs < 60) {
        return QStringLiteral("%1 秒").arg(secs);
    }
    if (secs < 3600) {
        return QStringLiteral("%1 分钟").arg((secs + 30) / 60);
    }
    if (secs < 86400) {
        return QStringLiteral("%1 小时").arg(QString::number(secs / 3600.0, 'f', 1));
    }
    const double days = secs / 86400.0;
    return QStringLiteral("%1 天").arg(QString::number(days, 'f', days < 10 ? 1 : 0));
}

} // namespace ankodec
