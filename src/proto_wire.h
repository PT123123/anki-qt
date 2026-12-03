#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <cstring>
#include <optional>
#include <utility>

// Minimal protobuf wire-format helpers, deliberately scoped to the handful of
// messages the shell needs. Provisional: re-evaluate (serde-backed façade on
// the Rust side, or generated C++ protobuf) before a third message lands.

namespace ankiwire {

inline void appendVarint(QByteArray &out, quint64 value)
{
    while (value >= 0x80) {
        out.append(static_cast<char>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out.append(static_cast<char>(value));
}

inline void appendTag(QByteArray &out, int field, int wireType)
{
    appendVarint(out, (static_cast<quint64>(field) << 3) | static_cast<quint64>(wireType));
}

// proto3 elides fields holding their default value, so these no-op on zero.
inline void appendInt64(QByteArray &out, int field, qint64 value)
{
    if (value == 0) {
        return;
    }
    appendTag(out, field, 0);
    appendVarint(out, static_cast<quint64>(value));
}

inline void appendBool(QByteArray &out, int field, bool value)
{
    if (!value) {
        return;
    }
    appendTag(out, field, 0);
    appendVarint(out, 1);
}

inline void appendString(QByteArray &out, int field, const QString &value)
{
    const QByteArray utf8 = value.toUtf8();
    if (utf8.isEmpty()) {
        return;
    }
    appendTag(out, field, 2);
    appendVarint(out, static_cast<quint64>(utf8.size()));
    out.append(utf8);
}

/// proto `bytes` has the same wire shape as `string`, but the payload is not
/// text and must not go through a UTF-8 conversion. Unlike appendString this
/// always writes the field, so an empty payload stays distinguishable from
/// "not set" — the backend rejects an empty JSON body but accepts an empty
/// bytes field.
inline void appendBytes(QByteArray &out, int field, const QByteArray &value)
{
    appendTag(out, field, 2);
    appendVarint(out, static_cast<quint64>(value.size()));
    out.append(value);
}

/// Proto `float` is little-endian fixed32 (wire type 5, no length prefix).
/// Unlike the integer helpers this always writes: 0.0 is a meaningful speed.
inline void appendFloat(QByteArray &out, int field, float value)
{
    static_assert(sizeof(float) == 4, "unexpected float size");
    char bytes[4];
    memcpy(bytes, &value, 4); // Windows targets are little-endian
    appendTag(out, field, 5);
    out.append(bytes, 4);
}

/// Emit a length-delimited sub-message. An empty body is still written, which
/// is how a proto3 oneof variant with all-default fields is encoded.
inline void appendMessage(QByteArray &out, int field, const QByteArray &body = QByteArray())
{
    appendTag(out, field, 2);
    appendVarint(out, static_cast<quint64>(body.size()));
    out.append(body);
}

class Reader
{
public:
    explicit Reader(QByteArray data);

    bool atEnd() const;
    /// Returns (field, wireType), or nullopt on truncation.
    std::optional<std::pair<int, int>> nextTag();
    std::optional<quint64> readVarint();
    std::optional<QByteArray> readLengthDelimited();
    /// Raw read of `count` bytes, for fixed-width fields (wire type 5/1)
    /// which carry no length prefix. Nullopt on truncation.
    std::optional<QByteArray> readFixedBytes(int count);
    /// Advance past a field body of the given wire type. False on truncation.
    bool skip(int wireType);
    QString error() const;

private:
    QByteArray m_data;
    int m_pos = 0;
    QString m_error;
};

/// Re-emits every field of `body` byte-for-byte except the ids in `skip`.
/// Used when a message is edited in place (deck config, filtered deck) and the
/// fields the shell does not model must survive the round trip.
bool copyFieldsExcept(const QByteArray &body, const QList<int> &skip, QByteArray *out);

} // namespace ankiwire
