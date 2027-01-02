#pragma once

#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/engine/Host/LbEffectPlan.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// #579: the compute programs that an effect needs, one list for every engine. The driver compiles a program when it is first used, for
// seconds, so an engine makes them while the game loads. Draw shaders are not in it: they belong to the materials of the engine.
namespace liberafx::host
{
inline constexpr std::size_t kLbProgramModules = static_cast<std::size_t>(gpu_work::Module::Procedural) + 1;
inline constexpr std::uint32_t kLbEveryKernel = 0xffffffffu;

// How the engine draws what CPU particles and CPU ribbons show.
struct EffectProgramOptions final
{
    std::uint32_t featureLevel = 0;
    bool cpuDraws = true;      // the Render Graphs of CPU sprites and models run on the GPU
    bool batches = true;       // the sprites of several effects run in one dispatch
    bool cpuTopologies = false; // the ribbons of CPU particles are built on the GPU
    bool stripPixels = false;   // #647: a Procedural Material runs in the pixels of a GPU ribbon's strip, not on a surface made of it
};

struct EffectPrograms final
{
    std::array<std::uint32_t, kLbProgramModules> kernels{}; // by gpu_work::Module: a bit for each kernel, which may be more than it has

    auto of(gpu_work::Module module) const noexcept -> std::uint32_t { return kernels[static_cast<std::size_t>(module)]; }
    auto has(gpu_work::Module module) const noexcept -> bool { return of(module) != 0; }
    void add(gpu_work::Module module, std::uint32_t which = kLbEveryKernel) noexcept { kernels[static_cast<std::size_t>(module)] |= which; }
};

// Of all scopes of the effect. A scope that cannot be read is left out: the start says why. Without the boxes that only an editor measures.
LIBERA_RUNTIME_CORE_API auto effectPrograms(const EffectPlan& plan, const EffectProgramOptions& options) -> EffectPrograms;

// What a development build writes once for an effect asset that plays before its shaders were prepared; empty when the effect has nothing
// for the graphics driver to compile. call: what prepares it in this engine.
LIBERA_RUNTIME_CORE_API auto unpreparedText(const EffectPlan& plan, std::uint32_t featureLevel, std::string_view asset, std::string_view call) -> std::string;
} // namespace liberafx::host
