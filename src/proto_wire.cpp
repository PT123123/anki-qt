#include "proto_wire.h"

namespace ankiwire {

Reader::Reader(QByteArray data)
    : m_data(std::move(data))
{
}

bool Reader::atEnd() const
{
    return m_pos >= m_data.size();
}

std::optional<quint64> Reader::readVarint()
{
    quint64 value = 0;
    int shift = 0;
    while (true) {
        if (m_pos >= m_data.size()) {
            m_error = QStringLiteral("varint truncated");
            return std::nullopt;
        }
        const auto byte = static_cast<quint8>(m_data.at(m_pos++));
        value |= static_cast<quint64>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) {
            break;
        }
        shift += 7;
        if (shift > 63) {
            m_error = QStringLiteral("varint overflow");
            return std::nullopt;
        }
    }
    return value;
}

std::optional<std::pair<int, int>> Reader::nextTag()
{
    const auto raw = readVarint();
    if (!raw) {
        return std::nullopt;
    }
    const int field = static_cast<int>(*raw >> 3);
    const int wireType = static_cast<int>(*raw & 0x07);
    if (field == 0) {
        m_error = QStringLiteral("field number 0");
        return std::nullopt;
    }
    if (wireType > 5) {
        m_error = QStringLiteral("bad wire type %1").arg(wireType);
        return std::nullopt;
    }
    return std::make_pair(field, wireType);
}

std::optional<QByteArray> Reader::readLengthDelimited()
{
    const auto length = readVarint();
    if (!length) {
        return std::nullopt;
    }
    const int remaining = m_data.size() - m_pos;
    if (*length > static_cast<quint64>(remaining)) {
        m_error = QStringLiteral("length-delimited field overruns buffer");
        return std::nullopt;
    }
    QByteArray out = m_data.mid(m_pos, static_cast<int>(*length));
    m_pos += static_cast<int>(*length);
    return out;
}

std::optional<QByteArray> Reader::readFixedBytes(int count)
{
    const int remaining = m_data.size() - m_pos;
    if (count < 0 || count > remaining) {
        m_error = QStringLiteral("fixed-width field overruns buffer");
        return std::nullopt;
    }
    QByteArray out = m_data.mid(m_pos, count);
    m_pos += count;
    return out;
}

bool Reader::skip(int wireType)
{
    switch (wireType) {
    case 0:
        return readVarint().has_value();
    case 1: {
        if (m_pos + 8 > m_data.size()) {
            m_error = QStringLiteral("fixed64 truncated");
            return false;
        }
        m_pos += 8;
        return true;
    }
    case 2:
        return readLengthDelimited().has_value();
    case 5: {
        if (m_pos + 4 > m_data.size()) {
            m_error = QStringLiteral("fixed32 truncated");
            return false;
        }
        m_pos += 4;
        return true;
    }
    default:
        // 3/4 are the deprecated group markers; nothing in anki's protos uses them.
        m_error = QStringLiteral("unsupported wire type %1").arg(wireType);
        return false;
    }
}

QString Reader::error() const
{
    return m_error;
}

bool copyFieldsExcept(const QByteArray &body, const QList<int> &skip, QByteArray *out)
{
    Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (skip.contains(tag->first)) {
            if (!reader.skip(tag->second)) {
                return false;
            }
            continue;
        }
        switch (tag->second) {
        case 0: {
            const auto value = reader.readVarint();
            if (!value) {
                return false;
            }
            appendTag(*out, tag->first, 0);
            appendVarint(*out, *value);
            break;
        }
        case 1: {
            const auto bytes = reader.readFixedBytes(8);
            if (!bytes) {
                return false;
            }
            appendTag(*out, tag->first, 1);
            out->append(*bytes);
            break;
        }
        case 2: {
            const auto payload = reader.readLengthDelimited();
            if (!payload) {
                return false;
            }
            appendTag(*out, tag->first, 2);
            appendVarint(*out, static_cast<quint64>(payload->size()));
            out->append(*payload);
            break;
        }
        case 5: {
            const auto bytes = reader.readFixedBytes(4);
            if (!bytes) {
                return false;
            }
            appendTag(*out, tag->first, 5);
            out->append(*bytes);
            break;
        }
        default:
            return false;
        }
    }
    return true;
}

} // namespace ankiwire
