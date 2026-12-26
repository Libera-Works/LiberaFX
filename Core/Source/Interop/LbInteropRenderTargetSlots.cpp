#include "LbInteropInternal.h"
#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"

#include <algorithm>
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

LiberaRenderTargetSlot toC(const TargetSlot& slot) noexcept
{
    auto out = LiberaRenderTargetSlot{};
    out.structSize = sizeof(out);
    out.blend = static_cast<uint32_t>(slot.blend);
    out.inUse = slot.inUse ? 1u : 0u;
    out.depthTest = slot.depthTest ? 1u : 0u;
    out.usedChannels = slot.usedChannels;
    out.format = static_cast<uint32_t>(slot.format);
    std::copy(slot.clear.begin(), slot.clear.end(), out.clear);
    std::memcpy(out.name, slot.name.data(), slot.name.size());
    return out;
}
} // namespace interop_render_target_slots_detail
using namespace interop_render_target_slots_detail;

LiberaResult LIBERA_INTEROP_CALL libera_render_target_slots_read(const uint8_t* json, uint64_t byteCount,
    LiberaRenderTargetSlot* slots, uint32_t capacity, uint32_t* count, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!count) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    if ((!json && byteCount) || byteCount > SIZE_MAX || (capacity && (!slots || slots->structSize < sizeof(LiberaRenderTargetSlot)))) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto native = std::vector<TargetSlot>{};
        auto error = std::string{};
        const auto text = json ? std::string_view(reinterpret_cast<const char*>(json), static_cast<std::size_t>(byteCount)) : std::string_view("{}");
        if (!readTargetSlots(text, native, error))
        {
            if (message && messageCapacity)
            {
                const auto length = std::min<std::size_t>(error.size(), static_cast<std::size_t>(messageCapacity - 1));
                std::memcpy(message, error.data(), length);
                message[length] = '\0';
            }
            return LIBERA_INVALID_ARGUMENT;
        }
        *count = static_cast<uint32_t>(native.size());
        if (native.size() > capacity) return LIBERA_INSUFFICIENT_WORK;
        const auto stride = capacity ? slots->structSize : 0u; // the caller's record may be a later, longer one
        for (auto index = std::size_t{}; index < native.size(); ++index)
        {
            auto* to = reinterpret_cast<uint8_t*>(slots) + index * stride;
            const auto from = toC(native[index]);
            std::memset(to, 0, stride);
            std::memcpy(to, &from, sizeof(from));
            std::memcpy(to, &stride, sizeof(stride));
        }
        return LIBERA_OK;
    }
    catch (...) { return LIBERA_OUT_OF_MEMORY; }
}

float LIBERA_INTEROP_CALL libera_render_target_slot_scale(double scale)
{
    return targetSlotScale(scale);
}
