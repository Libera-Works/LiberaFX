#pragma once

// The project's render target slots (docs/design/post-process.md §9.2): one reader for every engine. The textures are the engine's.
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx::draw {

inline constexpr std::size_t kLbMaxTargetSlots = 8, kLbMaxTargetSlotName = 64;
inline constexpr std::string_view kLbDistortionSlot = "Distortion"; // the slot that the module Distortion reads

// The pixel format of a slot's texture. The number is part of the engines' interfaces.
enum class SlotFormat : std::uint8_t { RG16F = 0, RGBA16F = 1, RGBA8 = 2 };

struct TargetSlot final
{
    std::string name;
    SlotBlend blend = SlotBlend::Add; // never Slot
    std::array<float, 4> clear{};
    bool inUse = false;    // clearMode InUse: kept between frames while an effect draws into the slot
    bool depthTest = true; // fragments behind the scene are discarded
    std::uint8_t usedChannels = 0;         // 1 + the last channel with a label
    SlotFormat format = SlotFormat::RG16F; // when the game picks none: RG16F for R and G, else RGBA16F
};

// Reads a slot list: project.lfxsettings ("renderTargetSlots"), RenderTargets.json ("defaultSlots") or an array of slots, as UTF-8.
// Follows the rules of the editor (Editor/Models/Graph/RenderTargets.cs); Core/tests/Renderer/RenderTargetSlotCases.json holds both to them.
// An object without a list gives the default slots (Distortion): the project never changed them, and that is no mistake.
// On failure out is empty, and error names the slot and the value.
LIBERA_RUNTIME_CORE_API auto readTargetSlots(std::string_view text, std::vector<TargetSlot>& out, std::string& error) -> bool;

// "Add", "Max", "Alpha" or "Multiply"; Slot for any other name.
LIBERA_RUNTIME_CORE_API auto slotBlend(std::string_view name) noexcept -> SlotBlend;

// The part of the view's size that a slot's texture gets: 0.0625 to 1. 0 when scale is not a number above 0: refuse it.
LIBERA_RUNTIME_CORE_API auto targetSlotScale(double scale) noexcept -> float;

} // namespace liberafx::draw
