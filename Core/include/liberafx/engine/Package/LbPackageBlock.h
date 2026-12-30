#pragma once

// The binary blocks inside a package (#589, docs/design/effect-ir.md 4.3): a header, a directory of tables, records of a fixed size, names
// and data. Editor/Assets/Package/Blocks.json says which records there are; LbPackageBlocks.generated.h has them as structs, with what a
// check needs to know. The converter writes a block. Core checks it once at load, and then only reads it.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "A package block is little endian and is read in place: swap it with blocks::swapped when the game is made"
#endif

namespace liberafx::blocks {

using Id = std::array<std::uint8_t, 16>; // RFC 4122 order; all zero: none

struct Name final { std::uint32_t offset; };       // in the names; each has a 0 behind it, and at 0 is the empty one
struct Data final { std::uint32_t offset, bytes; }; // in the block; stands at a multiple of 16
template <typename Record>
struct Rows final { std::uint32_t first, count; }; // in the table of Record

enum class FieldType : std::uint8_t { U32, I32, F32, F64, Bool, Enum, Id, Name, Bytes, DataF32, DataF64, Rows, Row };
struct FieldInfo final {
    const char* name;
    FieldType type;
    bool optional;                // an id that may be zero, rows that may be missing
    std::uint32_t lanes, offset;  // how many, and where in the record
    std::uint32_t limit;          // Enum: how many choices. Name: the most bytes. Rows: the table
    std::uint32_t maximum;        // Rows: the most
};
struct RecordInfo final {
    const char* name;
    std::uint32_t bytes, padding; // padding: bytes of zero at the end
    std::uint32_t fieldCount;
    const FieldInfo* fields;
};
struct BlockInfo final {
    std::array<std::uint8_t, 4> magic;
    std::uint32_t version, tableCount;
    const RecordInfo* records; // [table]; table 0 has one record, and a record stands behind those that name it
    const char* subject;       // "The package": how a message names what holds the block
    const char* again;         // "export the effect again": what to do about a block of another version
};

struct BlockHeader final {
    std::array<std::uint8_t, 4> magic;
    std::uint32_t version;
    std::uint32_t bytes;      // of the whole block
    std::uint32_t tableCount; // in the directory: the tables that have records
    std::uint32_t nameOffset, nameBytes;
    std::array<std::uint32_t, 2> zero;
};
static_assert(sizeof(BlockHeader) == 32 && alignof(BlockHeader) == 4 && std::is_trivially_copyable_v<BlockHeader>);
struct TableEntry final { std::uint32_t table, recordBytes, count, offset; };
static_assert(sizeof(TableEntry) == 16 && alignof(TableEntry) == 4 && std::is_trivially_copyable_v<TableEntry>);

inline constexpr std::size_t kLbBlockAlignment = 16; // of tables and data in a block
inline constexpr std::uint32_t kLbMaxBlockTables = 96;

template <typename Item>
class Span final {
public:
    Span() = default;
    Span(const Item* items, std::size_t count) noexcept : items_(items), count_(count) {}
    [[nodiscard]] auto size() const noexcept -> std::size_t { return count_; }
    [[nodiscard]] auto empty() const noexcept -> bool { return count_ == 0; }
    [[nodiscard]] auto data() const noexcept -> const Item* { return items_; }
    [[nodiscard]] auto operator[](std::size_t index) const noexcept -> const Item& { return items_[index]; }
    [[nodiscard]] auto begin() const noexcept -> const Item* { return items_; }
    [[nodiscard]] auto end() const noexcept -> const Item* { return items_ + count_; }

private:
    const Item* items_ = nullptr;
    std::size_t count_ = 0;
};

enum class BlockFault : std::uint8_t {
    None,
    Unsupported, // another version, the other byte order, or the JSON of an older tool: export again
    Damaged      // the message has the place
};

// A block that was checked. It points into the bytes it was given, or into its own copy when those do not stand at a multiple of 8.
class Block final {
public:
    Block() = default;
    Block(const Block&) = delete;
    auto operator=(const Block&) -> Block& = delete;

    // Every offset, count, name, choice, flag, id and number is checked against info; time and memory grow with size only. On a fault the
    // block is empty and message says why. size may not be larger than the block.
    LIBERA_RUNTIME_CORE_API auto open(const BlockInfo& info, const std::uint8_t* bytes, std::size_t size, std::string& message) -> BlockFault;

    [[nodiscard]] auto info() const noexcept -> const BlockInfo* { return info_; }
    [[nodiscard]] auto bytes() const noexcept -> const std::uint8_t* { return bytes_; }
    [[nodiscard]] auto size() const noexcept -> std::size_t { return info_ ? header().bytes : 0; }
    [[nodiscard]] auto header() const noexcept -> const BlockHeader& { return *reinterpret_cast<const BlockHeader*>(bytes_); }
    [[nodiscard]] auto copied() const noexcept -> bool { return !copy_.empty(); }

    template <typename Record>
    [[nodiscard]] auto table() const noexcept -> Span<Record>
    {
        return {reinterpret_cast<const Record*>(tables_[Record::kLbTable].records), tables_[Record::kLbTable].count};
    }
    template <typename Record>
    [[nodiscard]] auto rows(Rows<Record> rows) const noexcept -> Span<Record>
    {
        return rows.count == 0 ? Span<Record>{} : Span<Record>{table<Record>().data() + rows.first, rows.count};
    }
    // Of a field that has one row or none; null: none.
    template <typename Record>
    [[nodiscard]] auto row(Rows<Record> rows) const noexcept -> const Record* { return rows.count == 0 ? nullptr : table<Record>().data() + rows.first; }
    // data() is a C string too.
    [[nodiscard]] auto text(Name name) const noexcept -> std::string_view { return reinterpret_cast<const char*>(bytes_ + header().nameOffset + name.offset); }
    template <typename Number = std::uint8_t>
    [[nodiscard]] auto data(Data data) const noexcept -> Span<Number> { return {reinterpret_cast<const Number*>(bytes_ + data.offset), data.bytes / sizeof(Number)}; }

private:
    struct Table final { const std::uint8_t* records = nullptr; std::uint32_t count = 0; };
    const BlockInfo* info_ = nullptr;
    const std::uint8_t* bytes_ = nullptr;
    std::array<Table, kLbMaxBlockTables> tables_{};
    std::vector<std::uint64_t> copy_;
};

// The block with other data in some places: replace gets the table, the record, the field and the data that stands there, and gives other
// data or the same. The records keep everything but the places of their data.
using ReplaceData = std::function<Span<std::uint8_t>(std::uint32_t table, std::uint32_t record, const FieldInfo& field, Span<std::uint8_t> present)>;
LIBERA_RUNTIME_CORE_API auto withData(const Block& block, const ReplaceData& replace) -> std::vector<std::uint8_t>;

// The block with every number in the other byte order, for a game on such a machine. Packets and other binary forms in the data stay:
// they are little endian everywhere.
LIBERA_RUNTIME_CORE_API auto swapped(const Block& block) -> std::vector<std::uint8_t>;

// Well-formed UTF-8; every character is allowed, 0 too.
LIBERA_RUNTIME_CORE_API auto validUtf8(const std::uint8_t* bytes, std::size_t length) noexcept -> bool;

} // namespace liberafx::blocks
