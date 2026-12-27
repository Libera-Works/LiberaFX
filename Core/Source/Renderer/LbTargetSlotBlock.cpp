#include "liberafx/engine/Renderer/LbTargetSlotBlock.h"
#include "liberafx/engine/Package/LbFormatVersions.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::draw {
namespace target_slot_block_detail {

constexpr char kLbDefaultName[] = "Distortion";
static_assert(std::string_view(kLbDefaultName) == kLbDistortionSlot);

// The list of a project that has none of its own. A test holds it to what readTargetSlots gives for "{}".
struct DefaultBlock final
{
    TargetSlotBlockHeader header{kLbTargetSlotBlockMagic, formatVersions::kLbTargetSlotBlock,
        sizeof(TargetSlotBlockHeader) + sizeof(TargetSlotRecord) + sizeof kLbDefaultName, 1, sizeof(TargetSlotBlockHeader), sizeof(TargetSlotRecord),
        sizeof(TargetSlotBlockHeader) + sizeof(TargetSlotRecord), sizeof kLbDefaultName};
    TargetSlotRecord record{{}, 0, sizeof kLbDefaultName - 1, static_cast<std::uint8_t>(SlotBlend::Add),
        static_cast<std::uint8_t>(SlotFormat::RG16F), 2, 0, 1, {}};
    std::array<char, sizeof kLbDefaultName> name{'D', 'i', 's', 't', 'o', 'r', 't', 'i', 'o', 'n', '\0'};
};
constexpr DefaultBlock kLbDefaultBlock{};
static_assert(offsetof(DefaultBlock, record) == sizeof(TargetSlotBlockHeader) &&
    offsetof(DefaultBlock, name) == sizeof(TargetSlotBlockHeader) + sizeof(TargetSlotRecord));

// Whether length bytes from offset on lie within size.
auto within(std::uint32_t offset, std::uint64_t length, std::uint32_t size) noexcept -> bool { return offset <= size && length <= size - offset; }

auto aligned(const void* bytes) noexcept -> bool { return reinterpret_cast<std::uintptr_t>(bytes) % alignof(TargetSlotBlockHeader) == 0; }

// The slot list as a game gave it before the block: { or [, after a byte order mark and spaces.
auto looksLikeJson(const std::uint8_t* bytes, std::size_t size) noexcept -> bool
{
    auto index = std::size_t{size >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf ? 3u : 0u};
    while (index < size && (bytes[index] == ' ' || bytes[index] == '\t' || bytes[index] == '\r' || bytes[index] == '\n')) ++index;
    return index < size && (bytes[index] == '{' || bytes[index] == '[');
}

// What is wrong with a record, or nothing.
auto wrongRecord(const TargetSlotRecord& record, const char* names, std::uint32_t nameBytes) noexcept -> const char*
{
    if (record.nameLength == 0 || record.nameLength > kLbMaxTargetSlotName || !within(record.name, std::uint64_t{record.nameLength} + 1, nameBytes) ||
        std::memchr(names + record.name, 0, std::size_t{record.nameLength} + 1) != names + record.name + record.nameLength)
        return "its name";
    if (record.blend < static_cast<std::uint8_t>(SlotBlend::Add) || record.blend > static_cast<std::uint8_t>(SlotBlend::Multiply)) return "its blend";
    if (record.format > static_cast<std::uint8_t>(SlotFormat::RGBA8)) return "its format";
    if (record.usedChannels > 4) return "its used channels";
    if (record.inUse > 1 || record.depthTest > 1) return "a flag";
    if (!std::all_of(record.clear.begin(), record.clear.end(), [](float value) { return std::isfinite(value); })) return "its clear value";
    return nullptr;
}

} // namespace target_slot_block_detail

using namespace target_slot_block_detail;

auto viewTargetSlots(const void* bytes, std::size_t size, TargetSlotView& view, std::string& error) -> bool
{
    view = TargetSlotView{};
    error.clear();
    const auto fail = [&](const char* text) { error = text; return false; };
    const auto* data = static_cast<const std::uint8_t*>(bytes);
    if (!data) return fail("There is no slot block.");
    auto magic = kLbTargetSlotBlockMagic;
    if (size < magic.size() || !std::equal(magic.begin(), magic.end(), data))
    {
        std::reverse(magic.begin(), magic.end());
        if (size >= magic.size() && std::equal(magic.begin(), magic.end(), data)) return fail("The slot block was written in the other byte order.");
        if (looksLikeJson(data, size))
            return fail("This slot list is JSON. A game takes the block that the engine's editor or \"LiberaFxConverter slots\" makes from it.");
        return fail("This is not a slot block.");
    }
    if (!aligned(data)) return fail("The slot block does not stand at a multiple of 4 bytes.");
    if (size < sizeof(TargetSlotBlockHeader)) return fail("The slot block is cut off.");
    const auto& header = *reinterpret_cast<const TargetSlotBlockHeader*>(data);
    if (header.version != formatVersions::kLbTargetSlotBlock)
    {
        error = "The slot block has version " + std::to_string(header.version) + ", and this runtime reads version " +
            std::to_string(formatVersions::kLbTargetSlotBlock) + ": convert the list again.";
        return false;
    }
    if (header.bytes > size) return fail("The slot block is cut off.");
    if (header.bytes < sizeof(TargetSlotBlockHeader) || header.bytes > kLbMaxTargetSlotBlock || header.slotCount > kLbMaxTargetSlots ||
        header.recordBytes != sizeof(TargetSlotRecord) || header.recordOffset < sizeof(TargetSlotBlockHeader) ||
        header.recordOffset % alignof(TargetSlotRecord) != 0 || header.nameOffset < sizeof(TargetSlotBlockHeader) ||
        !within(header.recordOffset, std::uint64_t{header.slotCount} * sizeof(TargetSlotRecord), header.bytes) ||
        !within(header.nameOffset, header.nameBytes, header.bytes))
        return fail("The header of the slot block is damaged.");
    const auto* records = reinterpret_cast<const TargetSlotRecord*>(data + header.recordOffset);
    const auto* names = reinterpret_cast<const char*>(data + header.nameOffset);
    for (auto index = std::uint32_t{}; index < header.slotCount; ++index)
        if (const auto* wrong = wrongRecord(records[index], names, header.nameBytes))
        {
            error = "Slot " + std::to_string(index + 1) + " of the slot block is damaged: " + wrong + ".";
            return false;
        }
    view.records_ = records;
    view.names_ = names;
    view.count_ = header.slotCount;
    return true;
}

auto writeTargetSlots(const std::vector<TargetSlot>& slots, std::vector<std::uint8_t>& out, std::string& error) -> bool
{
    out.clear();
    error.clear();
    if (slots.size() > kLbMaxTargetSlots)
    {
        error = "A slot block holds at most 8 slots, not " + std::to_string(slots.size()) + ".";
        return false;
    }
    auto names = std::string{};
    auto records = std::vector<TargetSlotRecord>{};
    for (const auto& slot : slots)
    {
        if (slot.name.empty() || slot.name.size() > kLbMaxTargetSlotName)
        {
            error = "A slot of a slot block has a name of 1 to 64 characters, not " + std::to_string(slot.name.size()) + ".";
            return false;
        }
        records.push_back({slot.clear, static_cast<std::uint32_t>(names.size()), static_cast<std::uint32_t>(slot.name.size()),
            static_cast<std::uint8_t>(slot.blend), static_cast<std::uint8_t>(slot.format), slot.usedChannels, static_cast<std::uint8_t>(slot.inUse), static_cast<std::uint8_t>(slot.depthTest), {}});
        names.append(slot.name).push_back('\0');
    }
    const auto recordBytes = records.size() * sizeof(TargetSlotRecord);
    const auto nameOffset = sizeof(TargetSlotBlockHeader) + recordBytes;
    const auto header = TargetSlotBlockHeader{kLbTargetSlotBlockMagic, formatVersions::kLbTargetSlotBlock, static_cast<std::uint32_t>(nameOffset + names.size()),
        static_cast<std::uint32_t>(records.size()), sizeof(TargetSlotBlockHeader), sizeof(TargetSlotRecord), static_cast<std::uint32_t>(nameOffset),
        static_cast<std::uint32_t>(names.size())};
    auto block = std::vector<std::uint8_t>(header.bytes);
    std::memcpy(block.data(), &header, sizeof header);
    if (!records.empty()) std::memcpy(block.data() + sizeof header, records.data(), recordBytes);
    if (!names.empty()) std::memcpy(block.data() + nameOffset, names.data(), names.size());
    // The rules for the values stand in one place, the check of the reader.
    auto check = TargetSlotBlock{};
    if (!check.load(block.data(), block.size(), error)) return false;
    out = std::move(block);
    return true;
}

auto TargetSlotBlock::load(const void* bytes, std::size_t size, std::string& error) -> bool
{
    copied_ = false;
    if (!bytes && size == 0) return viewTargetSlots(&kLbDefaultBlock, kLbDefaultBlock.header.bytes, view_, error);
    if (!bytes || aligned(bytes)) return viewTargetSlots(bytes, size, view_, error);
    copied_ = true;
    const auto taken = std::min(size, copy_.size()); // more may lie behind the block
    std::memcpy(copy_.data(), bytes, taken);
    return viewTargetSlots(copy_.data(), taken, view_, error);
}

} // namespace liberafx::draw
