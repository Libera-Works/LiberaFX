#pragma once

#include "LbWorldField.h"

#include <cmath>

// Field kinds (docs/design/field-kinds.md): the parts of world_field::bind / sample for
// Composite, Procedural and Simulation Fields (LbWorldFieldKinds.cpp, LbWorldFieldSimulation.cpp).
namespace liberafx::world_field::detail
{
// Trilinear lookup of a binding's lingering wind block, added to out (LbWorldField.cpp).
void lingerLookup(const Binding &binding, const double p[3], double out[3]) noexcept;

// One Composite fold: a = op(a, b), Blend at t, Multiply with the mask t. Samples in the same space.
void combine(Sample &a, const Sample &b, CompositeOp op, double t) noexcept;

void bindProcedural(const Definition &definition, const Matrix &world, Binding &binding) noexcept;
// A reading that a Carry begins anew (CompositeOp::Carry). Each one takes another part of a Noise: if all took the same, the
// pattern would come back with every beat of the Carry. A Noise fills all space with the same kind of pattern, so one part is
// as good as another; the other Fields have a place and are not moved. The part follows from the number of the reading alone,
// so a jump in time and a loop show the same.
struct AnewReading final
{
    double cells[3]{}; // how far away that part is, in cells of the Noise
    double reach = 0;  // metres that the flow goes in the Carry's seconds. Less than a cell: the part comes nearer, to 0.
    double gain = 1;   // on the Noise. The middle of two parts that have nothing in common is paler than each; without this the
                       // contrast would beat with the Carry.
};
// The readings are numbered: 2 for each turn of the Carry. A sequence that fills a cube of 3 cells evenly, so that neighbours
// are never near each other. Whole numbers, for the same values on the GPU (LiberaWorldFieldAnew).
// weight: of one of the two readings in their mix.
inline AnewReading anewReading(std::uint32_t number, double reach, double weight) noexcept
{
    const auto part = [number](std::uint32_t step) { return (static_cast<std::uint32_t>(number * step) >> 16) / 65536.0 * 3 - 1.5; };
    return {{part(3518319155u), part(2882110345u), part(2360945575u)}, reach, 1 / std::sqrt(weight * weight + (1 - weight) * (1 - weight))};
}

// p and the outputs are in the bind's world space.
void sampleProcedural(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                      double nearest[3], double tangent[3], bool &hasTangent, std::uint32_t needs = NeedAll,
                      const AnewReading *anew = nullptr, double centre = 0) noexcept;

// Steps the Simulation Field's grid (kept in memory) to time and copies it into the binding's linger block.
// binding.origin is the grid center in the bind's world; world samples the other bindings (the source). scratch is working
// memory reused from call to call; nothing is read from an earlier call.
void stepSimulation(const Definition &definition, Binding &binding, Memory *memory, const View &world, double time,
                    SimulationScratch &scratch);
void sampleSimulation(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
                      double velocity[3]) noexcept;
} // namespace liberafx::world_field::detail
