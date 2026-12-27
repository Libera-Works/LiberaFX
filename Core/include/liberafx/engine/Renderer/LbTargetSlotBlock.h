#pragma once

// The project's render target slots as binary data (docs/design/slot-list-binary.md, #589): the engine's editor or the converter makes the
// block from the JSON list, and a game reads the block where it lies. Only Core writes and reads it. The structs here are the format.
#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "The slot block is little endian and is read in place: swap its words at load first (docs/design/slot-list-binary.md section 4)"
#endif

namespace liberafx::draw {

inline constexpr std::array<std::uint8_t, 4> kLbTargetSlotBlockMagic{'L', 'F', 'R', 'S'};

struct TargetSlotBlockHeader final
{
    std::array<std::uint8_t, 4> magic; // the bytes in this order; in reverse the block has the other byte order
    std::uint32_t version;             // formatVersions::kLbTargetSlotBlock
    std::uint32_t bytes;               // of the whole block
    std::uint32_t slotCount;           // 0 to 8
    std::uint32_t recordOffset;        // offsets count from the start of the block
    std::uint32_t recordBytes;         // of one record
    std::uint32_t nameOffset;
    std::uint32_t nameBytes; // of all names, each with a 0 behind it
};
static_assert(sizeof(TargetSlotBlockHeader) == 32 && alignof(TargetSlotBlockHeader) == 4 && std::is_trivially_copyable_v<TargetSlotBlockHeader>);
static_assert(offsetof(TargetSlotBlockHeader, magic) == 0 && offsetof(TargetSlotBlockHeader, version) == 4 && offsetof(TargetSlotBlockHeader, bytes) == 8 &&
    offsetof(TargetSlotBlockHeader, slotCount) == 12 && offsetof(TargetSlotBlockHeader, recordOffset) == 16 && offsetof(TargetSlotBlockHeader, recordBytes) == 20 &&
    offsetof(TargetSlotBlockHeader, nameOffset) == 24 && offsetof(TargetSlotBlockHeader, nameBytes) == 28);

struct TargetSlotRecord final
{
    std::array<float, 4> clear;
    std::uint32_t name;       // offset in the names
    std::uint32_t nameLength; // without the 0
    std::uint8_t blend;       // as SlotBlend: 1 to 4
    std::uint8_t format;      // as SlotFormat: 0 to 2
    std::uint8_t usedChannels;
    std::uint8_t inUse;     // 0 or 1
    std::uint8_t depthTest; // 0 or 1
    std::array<std::uint8_t, 3> zero;
};
static_assert(sizeof(TargetSlotRecord) == 32 && alignof(TargetSlotRecord) == 4 && std::is_trivially_copyable_v<TargetSlotRecord>);
static_assert(offsetof(TargetSlotRecord, clear) == 0 && offsetof(TargetSlotRecord, name) == 16 && offsetof(TargetSlotRecord, nameLength) == 20 &&
    offsetof(TargetSlotRecord, blend) == 24 && offsetof(TargetSlotRecord, format) == 25 && offsetof(TargetSlotRecord, usedChannels) == 26 &&
    offsetof(TargetSlotRecord, inUse) == 27 && offsetof(TargetSlotRecord, depthTest) == 28 && offsetof(TargetSlotRecord, zero) == 29);

inline constexpr std::size_t kLbMaxTargetSlotBlock =
    sizeof(TargetSlotBlockHeader) + kLbMaxTargetSlots * (sizeof(TargetSlotRecord) + kLbMaxTargetSlotName + 1); // 808

class TargetSlotView;
// Checks a block and shows its slots where they lie: no copy, and no allocation but the text of an error. bytes has to stand at a multiple
// of 4; size may be larger than the block. On failure view has no slots, and error says why (JSON and the other byte order by name).
LIBERA_RUNTIME_CORE_API auto viewTargetSlots(const void* bytes, std::size_t size, TargetSlotView& view, std::string& error) -> bool;

// The slots of a block that was checked. It points into the bytes: they stay where they are for as long as it is used.
class TargetSlotView final
{
public:
    [[nodiscard]] auto size() const noexcept -> std::size_t { return count_; }
    [[nodiscard]] auto slot(std::size_t index) const noexcept -> const TargetSlotRecord& { return records_[index]; }
    // With a 0 behind it, so data() is a C string too.
    [[nodiscard]] auto name(std::size_t index) const noexcept -> std::string_view { return {names_ + records_[index].name, records_[index].nameLength}; }

private:
    friend LIBERA_RUNTIME_CORE_API auto viewTargetSlots(const void* bytes, std::size_t size, TargetSlotView& view, std::string& error) -> bool;
    const TargetSlotRecord* records_ = nullptr;
    const char* names_ = nullptr;
    std::size_t count_ = 0;
};

// One slot of a view as an engine keeps it.
inline auto targetSlotOf(const TargetSlotView& view, std::size_t index) -> TargetSlot
{
    const auto& record = view.slot(index);
    return {std::string(view.name(index)), static_cast<SlotBlend>(record.blend), record.clear, record.inUse != 0, record.depthTest != 0,
        record.usedChannels, static_cast<SlotFormat>(record.format)};
}

// The block of slots that readTargetSlots gave. False: they break its rules (error says which), and out is empty.
LIBERA_RUNTIME_CORE_API auto writeTargetSlots(const std::vector<TargetSlot>& slots, std::vector<std::uint8_t>& out, std::string& error) -> bool;

// A block with a place for its copy, which is taken only when bytes does not stand at a multiple of 4. It cannot move: the view may
// point into it. No bytes at all (null, 0) give the default slots, those of a project that never changed them.
class TargetSlotBlock final
{
public:
    TargetSlotBlock() = default;
    TargetSlotBlock(const TargetSlotBlock&) = delete;
    auto operator=(const TargetSlotBlock&) -> TargetSlotBlock& = delete;

    LIBERA_RUNTIME_CORE_API auto load(const void* bytes, std::size_t size, std::string& error) -> bool;
    [[nodiscard]] auto slots() const noexcept -> const TargetSlotView& { return view_; }
    [[nodiscard]] auto copied() const noexcept -> bool { return copied_; }

private:
    alignas(TargetSlotBlockHeader) std::array<std::uint8_t, kLbMaxTargetSlotBlock> copy_{};
    TargetSlotView view_;
    bool copied_ = false;
};

} // namespace liberafx::draw
