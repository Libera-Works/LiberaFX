#include "LbInteropInternal.h"
#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"
#include "liberafx/engine/Renderer/LbTargetSlotBlock.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// The project's render target slots (docs/design/post-process.md §9.2).
namespace interop_render_target_slots_detail
{
using namespace liberafx::draw;
static_assert(sizeof(LiberaRenderTargetSlot) == 108, "LiberaRenderTargetSlot layout");
static_assert(LIBERA_RENDER_TARGET_SLOTS == kLbMaxTargetSlots && sizeof(LiberaRenderTargetSlot::name) > kLbMaxTargetSlotName, "The slots' limits");
static_assert(LIBERA_RENDER_TARGET_RG16F == static_cast<int>(SlotFormat::RG16F) && LIBERA_RENDER_TARGET_RGBA16F == static_cast<int>(SlotFormat::RGBA16F) &&
    LIBERA_RENDER_TARGET_RGBA8 == static_cast<int>(SlotFormat::RGBA8), "The slots' formats");

static_assert(LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES == kLbMaxTargetSlotBlock, "The size of a slot block");

struct Fields final
{
    std::string_view name;
    std::uint32_t blend, format, inUse, depthTest, usedChannels;
    const std::array<float, 4>& clear;
};

LiberaRenderTargetSlot toC(const Fields& slot) noexcept
{
    auto out = LiberaRenderTargetSlot{};
    out.structSize = sizeof(out);
    out.blend = slot.blend;
    out.inUse = slot.inUse;
    out.depthTest = slot.depthTest;
    out.usedChannels = slot.usedChannels;
    out.format = slot.format;
    std::copy(slot.clear.begin(), slot.clear.end(), out.clear);
    std::memcpy(out.name, slot.name.data(), slot.name.size());
    return out;
}

void tell(const std::string& error, char* message, uint64_t capacity) noexcept
{
    if (!message || !capacity) return;
    const auto length = static_cast<std::size_t>(std::min<uint64_t>(error.size(), capacity - 1));
    std::memcpy(message, error.data(), length);
    message[length] = '\0';
}

bool takes(const uint8_t* bytes, uint64_t byteCount) noexcept { return (bytes || !byteCount) && byteCount <= SIZE_MAX; }
bool takes(const LiberaRenderTargetSlot* slots, uint32_t capacity) noexcept
{
    return !capacity || (slots && slots->structSize >= sizeof(LiberaRenderTargetSlot));
}

std::string_view textOf(const uint8_t* json, uint64_t byteCount) noexcept
{
    return json ? std::string_view(reinterpret_cast<const char*>(json), static_cast<std::size_t>(byteCount)) : std::string_view("{}");
}

// The records of `size` slots; fields(index) gives each.
template <typename Get>
LiberaResult give(std::size_t size, LiberaRenderTargetSlot* slots, uint32_t capacity, uint32_t& count, const Get& fields) noexcept
{
    count = static_cast<uint32_t>(size);
    if (size > capacity) return LIBERA_INSUFFICIENT_WORK;
    const auto stride = capacity ? slots->structSize : 0u; // the caller's record may be a later, longer one
    for (auto index = std::size_t{}; index < size; ++index)
    {
        auto* to = reinterpret_cast<uint8_t*>(slots) + index * stride;
        const auto from = toC(fields(index));
        std::memset(to, 0, stride);
        std::memcpy(to, &from, sizeof(from));
        std::memcpy(to, &stride, sizeof(stride));
    }
    return LIBERA_OK;
}
} // namespace interop_render_target_slots_detail
using namespace interop_render_target_slots_detail;

LiberaResult LIBERA_INTEROP_CALL libera_render_target_slots_read(const uint8_t* json, uint64_t byteCount,
    LiberaRenderTargetSlot* slots, uint32_t capacity, uint32_t* count, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!count) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    if (!takes(json, byteCount) || !takes(slots, capacity)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto native = std::vector<TargetSlot>{};
        auto error = std::string{};
        if (!readTargetSlots(textOf(json, byteCount), native, error))
        {
            tell(error, message, messageCapacity);
            return LIBERA_INVALID_ARGUMENT;
        }
        return give(native.size(), slots, capacity, *count, [&](std::size_t index)
        {
            const auto& slot = native[index];
            return Fields{slot.name, static_cast<uint32_t>(slot.blend), static_cast<uint32_t>(slot.format), slot.inUse ? 1u : 0u, slot.depthTest ? 1u : 0u, slot.usedChannels, slot.clear};
        });
    }
    catch (...) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_render_target_slots_convert(const uint8_t* json, uint64_t byteCount,
    uint8_t* block, uint32_t capacity, uint32_t* size, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!size) return LIBERA_INVALID_ARGUMENT;
    *size = 0;
    if (!takes(json, byteCount) || (capacity && !block)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto slots = std::vector<TargetSlot>{};
        auto bytes = std::vector<std::uint8_t>{};
        auto error = std::string{};
        if (!readTargetSlots(textOf(json, byteCount), slots, error) || !writeTargetSlots(slots, bytes, error))
        {
            tell(error, message, messageCapacity);
            return LIBERA_INVALID_ARGUMENT;
        }
        *size = static_cast<uint32_t>(bytes.size());
        if (bytes.size() > capacity) return LIBERA_INSUFFICIENT_WORK;
        std::memcpy(block, bytes.data(), bytes.size());
        return LIBERA_OK;
    }
    catch (...) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_render_target_slots_view(const uint8_t* block, uint64_t byteCount,
    LiberaRenderTargetSlot* slots, uint32_t capacity, uint32_t* count, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!count) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    if (!takes(block, byteCount) || !takes(slots, capacity)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto native = TargetSlotBlock{};
        auto error = std::string{};
        if (!native.load(block, static_cast<std::size_t>(byteCount), error))
        {
            tell(error, message, messageCapacity);
            return LIBERA_INVALID_ARGUMENT;
        }
        const auto& view = native.slots();
        return give(view.size(), slots, capacity, *count, [&](std::size_t index)
        {
            const auto& slot = view.slot(index);
            return Fields{view.name(index), slot.blend, slot.format, slot.inUse, slot.depthTest, slot.usedChannels, slot.clear};
        });
    }
    catch (...) { return LIBERA_OUT_OF_MEMORY; }
}

float LIBERA_INTEROP_CALL libera_render_target_slot_scale(double scale)
{
    return targetSlotScale(scale);
}
