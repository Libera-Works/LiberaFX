#pragma once

#include "liberafx/engine/Renderer/LbPostProcessModules.generated.h"

#include <array>
#include <cstddef>
#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

// Post Process (#112, docs/design/post-process.md): the Screen card block and how several effects merge into one
// block per view per frame.
namespace liberafx::post_process
{
inline constexpr std::size_t kLbParameters = 16;
using Block = std::array<float, kLbParameters>;

enum Parameter : std::size_t
{
    Exposure = 0, Saturation = 1, Contrast = 2, TintR = 3, TintG = 4, TintB = 5, Vignette = 6, Aberration = 7,
    FlashR = 8, FlashG = 9, FlashB = 10, RadialBlur = 11, BlurCentreU = 12, BlurCentreV = 13, Bloom = 14, DistortionScale = 15,
};

enum class Mode : std::uint8_t
{
    Blend = 0,
    Override = 1,
};

// One Screen card this frame in one view: its deltas (the blur centre is a position, not a delta), its weight after
// the falloffs, priority and mode.
struct Entry final
{
    Block values{};
    float weight = 1;
    std::int32_t priority = 0;
    Mode mode = Mode::Blend;
};

// The neutral block: all deltas 0, the blur centre at the screen centre.
LIBERA_RUNTIME_CORE_API Block neutral() noexcept;

// Merges the entries (any order gives the same block). active = how many entries took part.
LIBERA_RUNTIME_CORE_API Block merge(const Entry *entries, std::size_t count, std::uint32_t &active) noexcept;

// #526 (docs/design/post-process.md §2, §3): what replaces the Screen above. One effect's values for one module, seen by one camera.
struct ModuleEntry final
{
    Module module{};
    std::int32_t priority = 0;
    Mode mode = Mode::Blend;
    float weight = 1; // after the falloffs
    std::array<float, kLbModuleValues> values{};
};

// The place of an Output Property's name: 0 to kLbModuleProperties - 1 in kLbModulePropertyTable, then the values about the whole
// effect in kLbEffectPropertyTable; -1 for any other name.
LIBERA_RUNTIME_CORE_API int propertyIndex(const char *name) noexcept;
// How many numbers the Output Property at that place has.
LIBERA_RUNTIME_CORE_API std::size_t propertyWidth(int index) noexcept;

// Merges each module by itself, in the order of their numbers, in any order of the entries. weights: what the Controller multiplies a
// module's result by, at its number - 1; a module without one keeps it. Only modules that change something are written: at most
// kLbModules. Entries of a module that this version does not know are left out. Returns how many were written.
LIBERA_RUNTIME_CORE_API std::size_t mergeModules(const ModuleEntry *entries, std::size_t count, const float *weights,
    std::size_t weightCount, ModuleEntry *out) noexcept;
} // namespace liberafx::post_process
