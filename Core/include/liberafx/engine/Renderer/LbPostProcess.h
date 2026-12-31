#pragma once

#include "liberafx/engine/Renderer/LbPostProcessModules.generated.h"

#include <array>
#include <cstddef>
#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

// What effects ask of the engine's post process (docs/design/post-process.md §2, §3): their Output Properties "PostProcess.<module>.<value>"
// for one camera, and how several effects merge.
namespace liberafx::post_process
{
enum class Mode : std::uint8_t
{
    Blend = 0,
    Override = 1,
};

// One effect's values for one module, seen by one camera.
struct ModuleEntry final
{
    Module module{};
    std::int32_t priority = 0;
    Mode mode = Mode::Blend;
    float weight = 1; // after the falloffs
    std::array<float, kLbModuleValues> values{};
};

// The place of an Output Property's name: 0 to kLbModuleProperties - 1 in kLbModulePropertyTable, then the values about the whole
// effect in kLbEffectPropertyTable, then those of kLbPointPropertyTable; -1 for any other name.
LIBERA_RUNTIME_CORE_API int propertyIndex(const char *name) noexcept;
// How many numbers the Output Property at that place has.
LIBERA_RUNTIME_CORE_API std::size_t propertyWidth(int index) noexcept;

// Merges each module by itself, in the order of their numbers, in any order of the entries. weights: what the Controller multiplies a
// module's result by, at its number - 1; a module without one keeps it. Only modules that change something are written: at most
// kLbModules. Entries of a module that this version does not know are left out. Returns how many were written.
LIBERA_RUNTIME_CORE_API std::size_t mergeModules(const ModuleEntry *entries, std::size_t count, const float *weights,
    std::size_t weightCount, ModuleEntry *out) noexcept;
} // namespace liberafx::post_process
