#pragma once

#include "LbWorldField.h"

// Field kinds (docs/design/field-kinds.md): the parts of world_field::bind / sample for
// Composite, Procedural and Simulation Fields (LbWorldFieldKinds.cpp, LbWorldFieldSimulation.cpp).
namespace liberafx::world_field::detail
{
// Trilinear lookup of a binding's lingering wind block, added to out (LbWorldField.cpp).
void lingerLookup(const Binding &binding, const double p[3], double out[3]) noexcept;

// One Composite fold: a = op(a, b), Blend at t, Multiply with the mask t. Samples in the same space.
void combine(Sample &a, const Sample &b, CompositeOp op, double t) noexcept;

void bindProcedural(const Definition &definition, const Matrix &world, Binding &binding) noexcept;
// p and the outputs are in the bind's world space.
void sampleProcedural(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                      double nearest[3], double tangent[3], bool &hasTangent, std::uint32_t needs = NeedAll) noexcept;

// Steps the Simulation Field's grid (kept in memory) to time and copies it into the binding's linger block.
// binding.origin is the grid center in the bind's world; world samples the other bindings (the source). scratch is working
// memory reused from call to call; nothing is read from an earlier call.
void stepSimulation(const Definition &definition, Binding &binding, Memory *memory, const View &world, double time,
                    SimulationScratch &scratch);
void sampleSimulation(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                      double velocity[3]) noexcept;
} // namespace liberafx::world_field::detail
