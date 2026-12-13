#pragma once

// #168 per-particle sort inside one renderer (docs/design/particle-sort.md). A renderer's Sort Mode decides the
// order its instances are drawn in: none (simulation order), back to front by view depth or by distance from the
// camera, or by age. Core owns the key and the order so CPU, GPU and every engine draw the same sequence; engines
// only apply the permutation when they write instances.
//
// Rules (CPU and GPU, the same in every engine):
//   - Keys come from the Render Graph's position output and the Render View, both in effect space (the conversion to
//     host space is a similarity, so the order is the same there).
//   - View Depth: dot(position - camera, forward), farthest first. Distance: |position - camera|, farthest first
//     (squared, no square root). Oldest First: larger age first. Youngest First: smaller age first.
//   - The key is rounded to binary32 (the GPU's precision), so both paths compare the same numbers.
//   - Ties and non-finite keys: a non-finite key sorts last; equal keys keep ascending particle id.

#include "liberafx/LbRenderGraph.h"
#include "liberafx/LbRuntimeResult.h"

#include <cstddef>
#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {

enum class ParticleSortMode : std::uint32_t { None = 0, ViewDepth = 1, Distance = 2, OldestFirst = 3, YoungestFirst = 4 };
inline constexpr std::uint32_t kLbParticleSortModeCount = 5;

// The package name of a mode ("none", "viewDepth", "distance", "oldestFirst", "youngestFirst"); false when unknown.
LIBERA_RUNTIME_CORE_API bool parseParticleSortMode(const char* text, ParticleSortMode& out) noexcept;

// The binary32 key of one particle: drawing ascending keys gives the mode's order. A non-finite key becomes +inf.
// cameraToWorld is the Render View (RenderGraphEvaluator::setView layout); position is effect space.
LIBERA_RUNTIME_CORE_API float particleSortKey(ParticleSortMode mode, const double cameraToWorld[16],
    const double position[3], double age) noexcept;

// Writes order[0..count) = the particle indices in draw order. positions: the evaluated Render Graph outputs
// (stride doubles per particle, the position at positionOffset), in effect space, before convertRenderOutputsToHost;
// particles: the same particles (age and id). None writes 0..count-1. Allocation-free: keys holds count floats of
// scratch the caller owns.
LIBERA_RUNTIME_CORE_API Result sortParticles(ParticleSortMode mode, const double cameraToWorld[16],
    const double* outputs, std::size_t stride, std::size_t positionOffset, const RenderParticle* particles,
    std::size_t count, float* keys, std::uint32_t* order) noexcept;

} // namespace liberafx
