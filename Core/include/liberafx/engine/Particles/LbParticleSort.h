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

#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <cstddef>
#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {

enum class ParticleSortMode : std::uint32_t { None = 0, ViewDepth = 1, Distance = 2, OldestFirst = 3, YoungestFirst = 4 };
inline constexpr std::uint32_t kLbParticleSortModeCount = 5;

// #226 how to sort (docs/design/particle-sort-methods.md): Exact (every particle in key order), Cells (the box cut into
// n x n x n cells drawn by their centre's key, spawn order inside a cell) or Buckets (the key range cut into B buckets,
// spawn order inside a bucket). The approximate methods apply to View Depth and Distance only.
enum class ParticleSortMethod : std::uint32_t { Exact = 0, Cells = 1, Buckets = 2 };
inline constexpr std::uint32_t kLbParticleSortMethodCount = 3;
inline constexpr std::uint32_t kLbParticleSortMinCells = 2, kLbParticleSortMaxCells = 8;
inline constexpr std::uint32_t kLbParticleSortMinBuckets = 16, kLbParticleSortMaxBuckets = 512;
inline constexpr std::uint32_t kLbParticleSortMaxDigits = 512; // 8^3 cells or 512 buckets

struct ParticleSortSettings final {
    ParticleSortMode mode = ParticleSortMode::None;
    ParticleSortMethod method = ParticleSortMethod::Exact;
    std::uint32_t resolution = 0; // Cells: cells per axis (2-8); Buckets: buckets (16-512); Exact: 0
};

// The package name of a method ("exact", "cells", "buckets"); false when unknown.
LIBERA_RUNTIME_CORE_API bool parseParticleSortMethod(const char* text, ParticleSortMethod& out) noexcept;

// True when the settings are usable: a known mode and method, Exact with resolution 0, Cells and Buckets only for
// View Depth or Distance with a resolution in range.
LIBERA_RUNTIME_CORE_API bool validParticleSortSettings(const ParticleSortSettings& settings) noexcept;

// The digits an approximate method sorts into (n^3 cells or B buckets); 0 for Exact.
LIBERA_RUNTIME_CORE_API std::uint32_t particleSortDigits(const ParticleSortSettings& settings) noexcept;

// uint32 words of work scratch sortParticles needs for count particles (0 for Exact and None).
LIBERA_RUNTIME_CORE_API std::size_t particleSortWorkWords(const ParticleSortSettings& settings, std::size_t count) noexcept;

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

// #226 the same with a method. work holds particleSortWorkWords(settings, count) uint32 of scratch the caller owns
// (may be null when that is 0). Cells measure the box of the live sort positions; Buckets the range of the finite keys.
// Inside one cell or bucket the order is ascending particle id.
LIBERA_RUNTIME_CORE_API Result sortParticles(const ParticleSortSettings& settings, const double cameraToWorld[16],
    const double* outputs, std::size_t stride, std::size_t positionOffset, const RenderParticle* particles,
    std::size_t count, float* keys, std::uint32_t* work, std::uint32_t* order) noexcept;

// #226 the per-frame plan of a GPU renderer's approximate sort over its Fixed box (centre, half size; effect space).
// The shader (gpu-particle-bucket-sort) takes digit = cellRanks[cell] with cell = clamp(floor((p - boxMin) * invCell))
// per axis, or digit = clamp(floor((key - keyMin) * keyScale), 0, B - 1) with the #168 key; dead slots digit = digits.
struct GpuParticleSortPlan final {
    std::uint32_t method = 0, digits = 0, cellsPerAxis = 0, mode = 0;
    float boxMin[3]{}, invCell[3]{};
    float keyMin = 0, keyScale = 0;
    std::uint32_t cellRanks[kLbParticleSortMaxDigits]{};
};

// Fills the plan for one frame. Exact (or an age mode) gives method 0 and digits 0: sort with the bitonic kernels.
LIBERA_RUNTIME_CORE_API Result particleSortPlan(const ParticleSortSettings& settings, const double cameraToWorld[16],
    const double boxCentre[3], const double boxExtent[3], GpuParticleSortPlan& out) noexcept;

} // namespace liberafx
