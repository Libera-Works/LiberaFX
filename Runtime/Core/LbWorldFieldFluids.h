#pragma once

#include "LbWorldField.h"

#include <cstdint>
#include <memory>
#include <vector>

// Fluid Field (docs/design/field-kinds.md §7.1): the parts of world_field::bind / pack / sample for
// Collect Libera Fluids, which reads the coarse grids engines read back from tagged Fluid 2D / 3D
// simulations (LbWorldFieldFluids.cpp).
namespace liberafx::world_field::detail
{
// The fluids of the frame a Collect Libera Fluids definition takes (tags, exclude self, at most maxSources).
void bindFluids(const Definition &definition, const std::vector<std::shared_ptr<const Fluid>> &fluids, std::uintptr_t instance,
                Binding &binding);
// p and the outputs are in world space: the summed velocity, force = velocity * strength, the strongest density.
void sampleFluids(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                  double velocity[3]) noexcept;
// Appends the fluids' headers and cells to out and fills the field words at base (see world_field::pack).
void packFluids(const Binding &binding, std::vector<std::uint32_t> &out, std::size_t base);

// Builds a world-space fluid from an engine's grid: domainToWorld maps the fluid's domain metres to world
// (row-major, column vectors), the grid box is [boxMin, boxMin + boxSize] in domain metres, cells carry
// velocity along the domain axes (m/s) and density. False when the matrix is singular or a value is not finite.
bool makeFluid(const Matrix &domainToWorld, const double boxMin[3], const double boxSize[3], const std::uint32_t dims[3],
               const float *cells, Fluid &out);
} // namespace liberafx::world_field::detail
