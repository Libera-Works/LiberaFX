#pragma once

#include "LbWorldField.h"

#include <cstdint>
#include <memory>
#include <vector>

// Fluid Field (docs/design/field-kinds.md §7.1): the parts of world_field::bind / pack / sample for
// Collect Libera Fluids, which reads the coarse grids of tagged Fluid 2D / 3D simulations: on the CPU what engines
// read back, on the GPU what they copy into the reader's block (#455) (LbWorldFieldFluids.cpp).
namespace liberafx::world_field::detail
{
// Whether only a Field of the source's own effect reads it (every tag is under kLbInternalTag): a Derived Field, or the row
// of a Fluid 2D / 3D. Such a source stays out of every query, Match none included.
bool internalOnly(const std::vector<std::string> &tags) noexcept;
// The fluids of the frame a Collect Libera Fluids definition takes (tags, exclude self, at most maxSources). A selfOnly one
// takes the fluid of the scope that owns it: scopes as in Frame::bind.
void bindFluids(const Definition &definition, const std::vector<std::shared_ptr<const Fluid>> &fluids, EffectId instance,
                const std::vector<std::uint64_t> *scopes, Binding &binding);
// p and the outputs are in world space: the summed velocity, force = velocity * strength, the strongest density.
void sampleFluids(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                  double velocity[3]) noexcept;
// A fluid grid that a reader's block needs: the header that the engine places, and the fluid.
struct FluidGridWant final
{
    std::size_t header = 0;
    const Fluid *fluid = nullptr;
    bool otherEffect = false;
};
// Appends the fluids' headers to out and fills the field words at base (see world_field::pack). A Particle Field also
// appends its cells; the grids of fluids are added to wants instead.
void packFluids(const Binding &binding, std::vector<std::uint32_t> &out, std::size_t base, std::vector<FluidGridWant> &wants);
// Appends the list of the wanted grids and points word 31 at it (nothing when there is none).
void packFluidGrids(const std::vector<FluidGridWant> &wants, std::vector<std::uint32_t> &out);

// Builds a world-space fluid from an engine's grid: domainToWorld maps the fluid's domain metres to world
// (row-major, column vectors), the grid box is [boxMin, boxMin + boxSize] in domain metres, cells carry
// velocity along the domain axes (m/s) and density (null: it stands still). A fluid whose
// matrix is singular contains no point. False when a value is not finite.
bool makeFluid(const Matrix &domainToWorld, const double boxMin[3], const double boxSize[3], const std::uint32_t dims[3],
               const float *cells, Fluid &out);
} // namespace liberafx::world_field::detail
