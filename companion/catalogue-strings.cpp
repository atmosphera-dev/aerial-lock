#include "catalogue-strings.h"

#include <QList>
#include <algorithm>

namespace Aerial::CatalogueStrings {
namespace {
constexpr quint64 maximumObjects = 100000;
constexpr quint64 headerSize = 8, trailerSize = 32;

// All integer reads use an exclusive end. A successful read advances the
// cursor; a failed read does not move it outside the containing record.
std::optional<quint64> readUnsigned(QByteArrayView bytes, quint64 &cursor, quint64 end, quint64 width)
{
    if (width == 0 || width > 8 || cursor > end || width > end - cursor) return std::nullopt;
    quint64 value = 0;
    while (width--) value = (value << 8) | uchar(bytes[qsizetype(cursor++)]);
    return value;
}

std::optional<quint64> readCount(QByteArrayView bytes, quint64 &cursor, quint64 end, uchar marker)
{
    if ((marker & 0x0f) != 0x0f) return marker & 0x0f;
    const auto integer = readUnsigned(bytes, cursor, end, 1);
    if (!integer || *integer < 0x10 || *integer > 0x13) return std::nullopt;
    return readUnsigned(bytes, cursor, end, quint64(1) << (*integer & 0x0f));
}

std::optional<QString> readString(QByteArrayView bytes, quint64 cursor, quint64 end)
{
    const auto marker = readUnsigned(bytes, cursor, end, 1);
    if (!marker) return std::nullopt;
    const auto type = *marker >> 4;
    if (type != 5 && type != 6) return std::nullopt;
    const auto count = readCount(bytes, cursor, end, uchar(*marker));
    if (!count || *count > (end - cursor) / (type == 5 ? 1 : 2)) return std::nullopt;
    if (type == 5) {
        const auto text = bytes.sliced(qsizetype(cursor), qsizetype(*count));
        if (std::any_of(text.begin(), text.end(), [](char c) { return uchar(c) > 127; })) return std::nullopt;
        return QString::fromLatin1(text);
    }
    QString text;
    text.reserve(qsizetype(*count));
    bool needsLowSurrogate = false;
    for (quint64 i = 0; i < *count; ++i) {
        const QChar unit(ushort(*readUnsigned(bytes, cursor, end, 2)));
        if (needsLowSurrogate != unit.isLowSurrogate()) return std::nullopt;
        needsLowSurrogate = unit.isHighSurrogate();
        text += unit;
    }
    return needsLowSurrogate ? std::nullopt : std::optional{std::move(text)};
}

struct Object {
    quint64 offset, index;
};
}

std::optional<Strings> parse(QByteArrayView bytes)
{
    if (bytes.size() < qsizetype(headerSize + trailerSize) || bytes.size() > maximumBytes
        || !bytes.startsWith("bplist00")) return std::nullopt;
    const auto size = quint64(bytes.size()), trailer = size - trailerSize;
    auto cursor = trailer + 6;
    const auto offsetWidth = *readUnsigned(bytes, cursor, size, 1);
    const auto refWidth = *readUnsigned(bytes, cursor, size, 1);
    const auto count = *readUnsigned(bytes, cursor, size, 8);
    const auto root = *readUnsigned(bytes, cursor, size, 8);
    const auto table = *readUnsigned(bytes, cursor, size, 8);
    if (count == 0 || count > maximumObjects || root >= count || table <= headerSize || table >= trailer
        || offsetWidth == 0 || offsetWidth > 8 || refWidth == 0 || refWidth > 8
        || count * offsetWidth != trailer - table) return std::nullopt;

    QList<Object> objects;
    objects.reserve(qsizetype(count));
    cursor = table;
    for (quint64 i = 0; i < count; ++i) {
        const auto offset = *readUnsigned(bytes, cursor, trailer, offsetWidth);
        if (offset < headerSize || offset >= table) return std::nullopt;
        objects.append(Object{offset, i});
    }
    std::sort(objects.begin(), objects.end(), [](const Object &a, const Object &b) { return a.offset < b.offset; });

    // Nonrecursive: there is exactly one dictionary, and every other
    // object must be a string. Records may not reach into their neighbours.
    QList<QString> strings(qsizetype(count), QString{});
    quint64 records = 0, references = 0, rootEnd = 0;
    for (qsizetype i = 0; i < objects.size(); ++i) {
        const auto [offset, index] = objects[i];
        const auto end = i + 1 < objects.size() ? objects[i + 1].offset : table;
        if (offset >= end) return std::nullopt;
        if (index == root) {
            cursor = offset;
            const auto marker = readUnsigned(bytes, cursor, end, 1);
            if (!marker || (*marker >> 4) != 0xd) return std::nullopt;
            const auto pairs = readCount(bytes, cursor, end, uchar(*marker));
            if (!pairs || *pairs > count - 1 || *pairs > (end - cursor) / (2 * refWidth)) return std::nullopt;
            records = *pairs;
            references = cursor;
            rootEnd = end;
        } else {
            auto decoded = readString(bytes, offset, end);
            if (!decoded) return std::nullopt;
            strings[qsizetype(index)] = std::move(*decoded);
        }
    }
    Strings result;
    result.reserve(qsizetype(records));
    auto values = references + records * refWidth;
    for (quint64 i = 0; i < records; ++i) {
        const auto key = *readUnsigned(bytes, references, rootEnd, refWidth);
        const auto value = *readUnsigned(bytes, values, rootEnd, refWidth);
        if (key >= count || value >= count || key == root || value == root || result.contains(strings[qsizetype(key)]))
            return std::nullopt;
        result.insert(strings[qsizetype(key)], strings[qsizetype(value)]);
    }
    return result;
}
}
