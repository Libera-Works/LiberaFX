// The check of a package's binary blocks (liberafx/engine/Package/LbPackageBlock.h, docs/design/effect-ir.md 4.3).
//
// A block has one valid form. The tables stand in the order of their numbers, each behind the one before at the next multiple of 16; the
// rows that a field names begin where the rows of the field before ended, and so does its data. Because of that no two fields can name the
// same rows, and what the readers make of a block cannot be larger than the block allows.
#include "liberafx/engine/Package/LbPackageBlock.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::blocks {
namespace package_block_detail {

constexpr std::size_t kLbReadAlignment = 8; // of the numbers in a record

auto next(std::uint64_t offset) noexcept -> std::uint64_t { return (offset + kLbBlockAlignment - 1) / kLbBlockAlignment * kLbBlockAlignment; }

template <typename Number>
auto read(const std::uint8_t* at) noexcept -> Number
{
    auto value = Number{};
    std::memcpy(&value, at, sizeof value);
    return value;
}

auto zero(const std::uint8_t* bytes, std::uint64_t from, std::uint64_t to) noexcept -> bool
{
    return std::all_of(bytes + from, bytes + to, [](std::uint8_t value) { return value == 0; });
}

// What a package had here before the blocks: { or [.
auto looksLikeJson(const std::uint8_t* bytes, std::size_t size) noexcept -> bool
{
    auto index = std::size_t{};
    while (index < size && (bytes[index] == ' ' || bytes[index] == '\t' || bytes[index] == '\r' || bytes[index] == '\n')) ++index;
    return index < size && (bytes[index] == '{' || bytes[index] == '[');
}

auto laneBytes(FieldType type) noexcept -> std::uint32_t
{
    switch (type)
    {
    case FieldType::Id: return 16;
    case FieldType::F64:
    case FieldType::Bytes:
    case FieldType::DataF32:
    case FieldType::DataF64:
    case FieldType::Rows:
    case FieldType::Row: return 8;
    default: return 4;
    }
}

// The empty name stands at 0 only: two zeros side by side are one that nothing needs.
auto emptyName(const std::uint8_t* names, std::size_t bytes) noexcept -> bool
{
    return std::adjacent_find(names, names + bytes, [](std::uint8_t a, std::uint8_t b) { return a == 0 && b == 0; }) != names + bytes;
}

auto isData(FieldType type) noexcept -> bool { return type == FieldType::Bytes || type == FieldType::DataF32 || type == FieldType::DataF64; }

struct Check final {
    const BlockInfo& info;
    const std::uint8_t* bytes;
    const BlockHeader& header;
    std::array<std::uint32_t, kLbMaxBlockTables> counts{}, cursors{};
    std::uint64_t dataEnd = 0; // behind the data so far

    template <typename Number>
    auto finiteData(const Data& data) const noexcept -> bool
    {
        if (data.bytes % sizeof(Number) != 0) return false;
        for (auto at = std::uint32_t{}; at < data.bytes; at += sizeof(Number))
            if (!std::isfinite(read<Number>(bytes + data.offset + at))) return false;
        return true;
    }

    // What is wrong with one value, or nothing.
    auto wrong(const FieldInfo& field, const std::uint8_t* at) noexcept -> const char*
    {
        switch (field.type)
        {
        case FieldType::U32:
        case FieldType::I32: return nullptr;
        case FieldType::F32: return std::isfinite(read<float>(at)) ? nullptr : "is not a finite number";
        case FieldType::F64: return std::isfinite(read<double>(at)) ? nullptr : "is not a finite number";
        case FieldType::Bool: return read<std::uint32_t>(at) <= 1 ? nullptr : "is neither yes nor no";
        case FieldType::Enum: return read<std::uint32_t>(at) < field.limit ? nullptr : "is no known choice";
        case FieldType::Id: return field.optional || !zero(at, 0, 16) ? nullptr : "has no id";
        case FieldType::Name:
        {
            const auto offset = read<std::uint32_t>(at);
            if (offset >= header.nameBytes || (offset != 0 && bytes[header.nameOffset + offset - 1] != 0)) return "names a place that is no start of a name";
            const auto most = std::min(header.nameBytes - offset, field.limit + 1);
            return std::memchr(bytes + header.nameOffset + offset, 0, most) ? nullptr : "has a name that is too long";
        }
        case FieldType::Bytes:
        case FieldType::DataF32:
        case FieldType::DataF64:
        {
            const auto data = read<Data>(at);
            if (data.bytes == 0) return data.offset == 0 ? nullptr : "has no data, but a place for it";
            const auto from = next(dataEnd);
            if (data.offset != from || from > header.bytes || data.bytes > header.bytes - from) return "has its data at a wrong place";
            if (!zero(bytes, dataEnd, from)) return "has something in front of its data";
            dataEnd = from + data.bytes;
            if ((field.type == FieldType::DataF32 && !finiteData<float>(data)) || (field.type == FieldType::DataF64 && !finiteData<double>(data)))
                return "has data that are not finite numbers";
            return nullptr;
        }
        case FieldType::Rows:
        case FieldType::Row:
        {
            const auto first = read<std::uint32_t>(at), count = read<std::uint32_t>(at + 4);
            auto& cursor = cursors[field.limit];
            if (first != cursor || count > counts[field.limit] - cursor) return "names rows at a wrong place";
            if (count > field.maximum) return "has too many rows";
            if (field.type == FieldType::Row && !field.optional && count == 0) return "is missing";
            cursor += count;
            return nullptr;
        }
        }
        return "has an unknown type";
    }
};

auto damaged(std::string& message, const char* subject, const std::string& what) -> BlockFault
{
    message = std::string(subject) + " is damaged: " + what + ".";
    return BlockFault::Damaged;
}

template <std::size_t Bytes>
void reverse(std::uint8_t* at) noexcept
{
    std::reverse(at, at + Bytes);
}

} // namespace package_block_detail
using namespace package_block_detail;

auto validUtf8(const std::uint8_t* bytes, std::size_t length) noexcept -> bool
{
    auto index = std::size_t{};
    while (index < length) {
        const auto first = bytes[index++];
        if (first <= 0x7f) continue;
        if (first >= 0xc2 && first <= 0xdf) {
            if (index >= length || (bytes[index++] & 0xc0) != 0x80) return false;
            continue;
        }
        if (first >= 0xe0 && first <= 0xef) {
            if (length - index < 2) return false;
            const auto second = bytes[index++];
            const auto third = bytes[index++];
            if ((third & 0xc0) != 0x80 ||
                (first == 0xe0 ? second < 0xa0 || second > 0xbf :
                 first == 0xed ? second < 0x80 || second > 0x9f :
                     (second & 0xc0) != 0x80))
                return false;
            continue;
        }
        if (first >= 0xf0 && first <= 0xf4) {
            if (length - index < 3) return false;
            const auto second = bytes[index++];
            const auto third = bytes[index++];
            const auto fourth = bytes[index++];
            if ((third & 0xc0) != 0x80 || (fourth & 0xc0) != 0x80 ||
                (first == 0xf0 ? second < 0x90 || second > 0xbf :
                 first == 0xf4 ? second < 0x80 || second > 0x8f :
                     (second & 0xc0) != 0x80))
                return false;
            continue;
        }
        return false;
    }
    return true;
}

auto Block::open(const BlockInfo& info, const std::uint8_t* bytes, std::size_t size, std::string& message) -> BlockFault
{
    info_ = nullptr;
    bytes_ = nullptr;
    tables_ = {};
    copy_.clear();
    message.clear();
    const auto magicText = std::string(info.magic.begin(), info.magic.end());
    if (!bytes || size < info.magic.size() || !std::equal(info.magic.begin(), info.magic.end(), bytes))
    {
        const auto unsupported = [&](const std::string& text) { message = info.subject + text; return BlockFault::Unsupported; };
        if (bytes && size >= info.magic.size() && std::equal(info.magic.rbegin(), info.magic.rend(), bytes))
            return unsupported(" was made for the other byte order.");
        if (bytes && looksLikeJson(bytes, size)) return unsupported(std::string(" was made by an older tool: ") + info.again + ".");
        return damaged(message, info.subject, "there is no " + magicText + " block");
    }
    const auto block = magicText + " block, ";
    if (size < sizeof(BlockHeader)) return damaged(message, info.subject, block + "it is cut off in its header");
    if (reinterpret_cast<std::uintptr_t>(bytes) % kLbReadAlignment != 0)
    {
        copy_.resize((size + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t));
        std::memcpy(copy_.data(), bytes, size);
        bytes = reinterpret_cast<const std::uint8_t*>(copy_.data());
    }
    const auto& header = *reinterpret_cast<const BlockHeader*>(bytes);
    if (header.version != info.version)
    {
        message = std::string(info.subject) + " has version " + std::to_string(header.version) + " of the " + magicText + " block, and this runtime reads version " +
            std::to_string(info.version) + ": " + info.again + ".";
        return BlockFault::Unsupported;
    }
    if (header.bytes != size) return damaged(message, info.subject, block + "it has " + std::to_string(size) + " bytes, not " + std::to_string(header.bytes));
    const auto directoryEnd = sizeof(BlockHeader) + std::uint64_t{header.tableCount} * sizeof(TableEntry);
    if (header.tableCount == 0 || header.tableCount > info.tableCount || info.tableCount > kLbMaxBlockTables || directoryEnd > size ||
        header.zero != std::array<std::uint32_t, 2>{})
        return damaged(message, info.subject, block + "its header is wrong");

    auto check = Check{info, bytes, header};
    auto tables = decltype(tables_){};
    auto end = directoryEnd;
    const auto* entries = reinterpret_cast<const TableEntry*>(bytes + sizeof(BlockHeader));
    for (auto index = std::uint32_t{}; index < header.tableCount; ++index)
    {
        const auto& entry = entries[index];
        const auto from = next(end);
        const auto length = std::uint64_t{entry.count} * entry.recordBytes;
        if (entry.table >= info.tableCount || (index != 0 && entry.table <= entries[index - 1].table) ||
            entry.count == 0 || entry.offset != from || from > size || length > size - from ||
            !zero(bytes, end, from))
            return damaged(message, info.subject, block + "table " + std::to_string(index) + " is at a wrong place or has a wrong size");
        // Until the first release every format is version 1, so records of another size are the sign of another tool.
        if (entry.recordBytes != info.records[entry.table].bytes)
        {
            message = "The records of the " + block + "table " + std::to_string(index) + ", have another size than this runtime reads: " + info.again + ".";
            return BlockFault::Unsupported;
        }
        tables[entry.table] = {bytes + from, entry.count};
        check.counts[entry.table] = entry.count;
        end = from + length;
    }
    if (check.counts[0] != 1) return damaged(message, info.subject, block + "its first table does not have one record");
    if (header.nameOffset != end || header.nameBytes == 0 || header.nameBytes > size - end || bytes[end] != 0 || bytes[end + header.nameBytes - 1] != 0 ||
        !validUtf8(bytes + end, header.nameBytes) || emptyName(bytes + end, header.nameBytes))
        return damaged(message, info.subject, block + "its names are wrong");
    check.dataEnd = end + header.nameBytes;
    check.cursors[0] = 1;

    for (auto table = std::uint32_t{}; table < info.tableCount; ++table)
    {
        const auto& record = info.records[table];
        // Every record that names this table stood before it, so its rows are known to belong to someone.
        if (check.cursors[table] != check.counts[table])
            return damaged(message, info.subject, block + "table " + std::to_string(table) + " (" + record.name + ") has rows that nothing names");
        for (auto row = std::uint32_t{}; row < check.counts[table]; ++row)
        {
            const auto* at = tables[table].records + std::size_t{row} * record.bytes;
            const auto place = [&] { return block + "table " + std::to_string(table) + " (" + record.name + "), record " + std::to_string(row); };
            for (auto index = std::uint32_t{}; index < record.fieldCount; ++index)
            {
                const auto& field = record.fields[index];
                for (auto lane = std::uint32_t{}; lane < field.lanes; ++lane)
                    if (const auto* wrong = check.wrong(field, at + field.offset + std::size_t{lane} * laneBytes(field.type)))
                        return damaged(message, info.subject, place() + ", field " + field.name + " " + wrong);
            }
            if (!zero(at, record.bytes - record.padding, record.bytes)) return damaged(message, info.subject, place() + ": its end is not zero");
        }
    }
    if (check.dataEnd != size) return damaged(message, info.subject, block + "it has bytes behind its data");
    info_ = &info;
    bytes_ = bytes;
    tables_ = tables;
    return BlockFault::None;
}

auto withData(const Block& block, const ReplaceData& replace) -> std::vector<std::uint8_t>
{
    if (!block.info()) return {};
    const auto& header = block.header();
    auto out = std::vector<std::uint8_t>(block.bytes(), block.bytes() + header.nameOffset + header.nameBytes);
    const auto* entries = reinterpret_cast<const TableEntry*>(block.bytes() + sizeof(BlockHeader));
    for (auto index = std::uint32_t{}; index < header.tableCount; ++index)
    {
        const auto entry = entries[index];
        const auto& record = block.info()->records[entry.table];
        for (auto row = std::uint32_t{}; row < entry.count; ++row)
            for (auto field = std::uint32_t{}; field < record.fieldCount; ++field)
            {
                const auto& info = record.fields[field];
                if (!isData(info.type)) continue;
                const auto place = entry.offset + std::size_t{row} * record.bytes + info.offset;
                const auto chosen = replace(entry.table, row, info, block.data(read<Data>(block.bytes() + place)));
                auto data = Data{0, static_cast<std::uint32_t>(chosen.size())};
                if (!chosen.empty())
                {
                    out.resize(static_cast<std::size_t>(next(out.size())));
                    data.offset = static_cast<std::uint32_t>(out.size());
                    out.insert(out.end(), chosen.begin(), chosen.end());
                }
                std::memcpy(out.data() + place, &data, sizeof data);
            }
    }
    const auto bytes = static_cast<std::uint32_t>(out.size());
    std::memcpy(out.data() + offsetof(BlockHeader, bytes), &bytes, sizeof bytes);
    return out;
}

auto swapped(const Block& block) -> std::vector<std::uint8_t>
{
    if (!block.info()) return {};
    const auto& header = block.header();
    auto out = std::vector<std::uint8_t>(block.bytes(), block.bytes() + block.size());
    // The magic is swapped like a number, so a reader sees at once which order it has.
    for (auto at = std::size_t{}; at < sizeof(BlockHeader) + header.tableCount * sizeof(TableEntry); at += 4) reverse<4>(out.data() + at);
    const auto* entries = reinterpret_cast<const TableEntry*>(block.bytes() + sizeof(BlockHeader));
    for (auto index = std::uint32_t{}; index < header.tableCount; ++index)
    {
        const auto& entry = entries[index];
        const auto& record = block.info()->records[entry.table];
        for (auto row = std::uint32_t{}; row < entry.count; ++row)
            for (auto number = std::uint32_t{}; number < record.fieldCount; ++number)
            {
                const auto& field = record.fields[number];
                if (field.type == FieldType::Id) continue; // bytes
                const auto place = entry.offset + std::size_t{row} * record.bytes + field.offset;
                const auto bytes = laneBytes(field.type) * field.lanes;
                if (field.type == FieldType::F64)
                    for (auto at = std::size_t{}; at < bytes; at += 8) reverse<8>(out.data() + place + at);
                else
                    for (auto at = std::size_t{}; at < bytes; at += 4) reverse<4>(out.data() + place + at);
                if (field.type != FieldType::DataF32 && field.type != FieldType::DataF64) continue;
                const auto data = read<Data>(block.bytes() + place);
                for (auto at = std::size_t{data.offset}; at < std::size_t{data.offset} + data.bytes; at += field.type == FieldType::DataF64 ? 8 : 4)
                    field.type == FieldType::DataF64 ? reverse<8>(out.data() + at) : reverse<4>(out.data() + at);
            }
    }
    return out;
}

} // namespace liberafx::blocks
