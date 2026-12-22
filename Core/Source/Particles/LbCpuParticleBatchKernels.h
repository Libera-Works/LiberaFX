#pragma once
// CPU particle batch kernels (#144 stage 4) that other batch drivers share: the batched Render Graph evaluation
// (#151, RenderGraph/LbRenderGraphBatch.cpp) runs table steps through the same kernels as the particle stages.
#include "LbCpuParticleBatchPlan.h"

#include <cstring>

namespace liberafx::cpu_particle_detail {
struct ParticleStorage;
}
namespace liberafx::cpu_particle_batch_kernels_detail {
using cpu_particle_detail::BatchStep;
using cpu_particle_detail::BatchWork;
inline constexpr auto kLbLanes = cpu_particle_detail::kLbBatchLanes;

// False when any of `words` columns holds an infinity or NaN in its first `size` lanes. Bit tests rather than
// std::isfinite: some MSVC toolsets call out per element (#151).
inline auto finiteWords(const float* first, unsigned words, std::size_t size, std::size_t stride = kLbLanes) noexcept -> bool
{
    auto bad = 0u;
    for (auto word = 0u; word < words; ++word)
    {
        const auto* column = first + std::size_t{word} * stride;
        for (auto p = std::size_t{}; p < size; ++p)
        {
            auto bits = std::uint32_t{};
            std::memcpy(&bits, column + p, sizeof(bits));
            bad |= (bits & 0x7f800000u) == 0x7f800000u ? 1u : 0u;
        }
    }
    return bad == 0;
}

inline void copyWords(float* out, const float* in, unsigned words, std::size_t size, std::size_t stride = kLbLanes) noexcept
{
    for (auto word = 0u; word < words; ++word)
        std::memcpy(out + std::size_t{word} * stride, in + std::size_t{word} * stride, size * sizeof(float));
}

// A table step (step.kind == Table) over `size` lanes: the interpreter's operation, lane by lane.
auto table(BatchWork& work, const BatchStep& step, std::size_t size) noexcept -> Result;
auto readsFinite(const BatchWork& work, const BatchStep& step, std::size_t size) noexcept -> bool;

// #151: what the gates keep after the step, once the block's values hold.
void storeGates(const BatchWork& work, cpu_particle_detail::ParticleStorage& data, const std::uint32_t* particles,
    std::size_t firstLane, std::size_t size) noexcept;
} // namespace liberafx::cpu_particle_batch_kernels_detail
