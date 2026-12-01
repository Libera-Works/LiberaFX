#pragma once

#include "liberafx/LbCpuTopologyAttributes.h"
#include "liberafx/internal/LbCpuRibbonPlaybackInternal.h"
#include <array>

namespace liberafx::topology::internal {

// Private, bounded staging for the single-root Sprite profile. The adapter
// owns this object, invalidates the previously submitted draw separately, and
// discards the frame before any further operation on playback. This is not a
// renderer or an authorization to use an opaque scene/material.
struct CpuSpriteTopologyFrame final {
    std::array<CpuParticleSnapshot, cpuTopologyAlphaMaxParticles> particles{};
    std::array<CpuParticleTiming, cpuTopologyAlphaMaxParticles> timings{};
    std::size_t count = 0;
    std::uint64_t epoch = 0;
    EffectTimeSnapshot time{};
    bool valid = false;

    // Scratch is never a published frame, including after failure.
    std::array<CpuParticleSnapshot, cpuTopologyAlphaMaxParticles> hostParticles{};
    std::array<CpuParticleSnapshot, cpuTopologyAlphaMaxParticles> evaluated{};
    std::array<CpuParticleTiming, cpuTopologyAlphaMaxParticles> hostTimings{};
    std::array<std::size_t, cpuTopologyAlphaMaxParticles> alignment{};
    std::array<std::size_t, cpuTopologyAlphaMaxEdges + 1> neighbors{};
    std::array<double, cpuTopologyAlphaMaxParticles> input{}, result{};
};

// Must be called at a serialized successful playback boundary. Reads timing
// and evaluates alpha while borrowing the same Host and Chain. Only the exact
// root stream is accepted. No engine work or publication takes place here.
// On every failure valid is cleared; the old arrays are not a usable frame.
LIBRA_RUNTIME_CORE_API auto captureCpuSpriteTopologyFrame(CpuRibbonPlayback& playback,
    const SpawnableCpuTopologyStream& stream, const CpuTopologyAlphaOperation& operation,
    CpuSpriteTopologyFrame& storage) noexcept -> Result;

}
