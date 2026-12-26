#pragma once

#include "LbWorldField.h"

#include <cstdint>
#include <memory>
#include <vector>

// Particle Field (#120, docs/design/field-kinds.md §10.6): the parts of world_field::bind for a Field made from one
// particle system's particles (LbWorldFieldGather.cpp). The grid reads, packs and samples as a one-grid Collect Libera
// Fluids binding (LbWorldFieldFluids.cpp).
namespace liberafx::world_field::detail
{
// The fixed-point grid of a CPU source: the frame's sources carrying the Field's internal tag of this instance
// (captured at the frame start: one frame late), at most particle_field::kLbMaxParticles of them (lowest ids first).
// sources: the frame's first sourceCount sources. cells: particle_field::kLbWordsPerCell words a cell. truncated: some
// particles were left out.
void gatherCpu(const Definition &definition, std::uint32_t field, const SourceSet *sources, std::size_t sourceCount,
               EffectId instance, const double boxMin[3], const std::uint32_t dims[3], std::vector<GatherItem> &items,
               std::vector<std::uint32_t> &cells, bool &truncated);

// Turns fixed-point sums into a world-space grid (velocity xyz, influence) for sampling and packing: Density pushes
// down the density gradient, Velocity / Attribute carry their mean faded where a cell holds less than full density.
// fluid: a new one, or one of an earlier frame that nobody holds. density: memory to work in.
void resolveGather(const Definition &definition, const double boxMin[3], const std::uint32_t dims[3],
                   const std::vector<std::uint32_t> &cells, std::vector<double> &density, Fluid &fluid);

// The grid box of a Particle Field in the bind's world: its centre is the offset (world is the effect-to-world matrix).
void gatherBox(const Definition &definition, const Matrix &world, double boxMin[3], std::uint32_t dims[3]) noexcept;
} // namespace liberafx::world_field::detail
