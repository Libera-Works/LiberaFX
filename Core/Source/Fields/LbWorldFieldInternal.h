#pragma once
#include "LbWorldField.h"

#include <algorithm>
#include <cmath>

// Sampling shared by LbWorldField.cpp, LbWorldFieldLinger.cpp and LbWorldFieldExternal.cpp.
namespace liberafx::world_field::detail
{
// Combines one contribution (weight, force) into the result by the reader's rule.
struct Combiner final
{
    Combine rule = Combine::Add;
    double chosen = 0;
    bool any = false;
    void add(double weight, double magnitude, const double force[3], Sample &result, double worldForce[3]) noexcept
    {
        if (rule == Combine::Add)
        {
            result.influence = std::max(result.influence, weight);
            for (auto k = 0; k < 3; ++k) worldForce[k] += force[k];
            return;
        }
        const auto measure = weight * magnitude;
        if (any && (rule == Combine::Max ? !(measure > chosen) : !(measure < chosen))) return;
        any = true;
        chosen = measure;
        result.influence = weight;
        for (auto k = 0; k < 3; ++k) worldForce[k] = force[k];
    }
};

// Nearer than this a point is at the centre, or on the line, and has no direction from it. A particle keeps its place in float: one
// born at a centre 0.1 m from the emitter is 1.5e-9 m beside it in double, and would be pushed fully to a side of rounding.
// Four last bits of a float at p, at least of 1 m. p is the place in the effect, so an effect does the same everywhere in the World.
// The GPU has the World's place in float too, so WorldField.lsl (LiberaWorldFieldCentre) takes that one.
inline double centreSize(const double p[3]) noexcept
{
    return (1.0 / 4194304.0) * (1.0 + std::max({std::abs(p[0]), std::abs(p[1]), std::abs(p[2])}));
}
// For a place of the World that no effect asks for: the game's queries and the cells of the lingering wind.
inline constexpr double kLbCentreSize = 11.0 / 4194304.0;

// Published Fields at world position p: core distance, nearest core point, combined force.
void sampleAttractors(const std::vector<Attractor> &attractors, Combine combine, const double p[3], Sample &result,
                      double worldDirection[3], double worldForce[3], double worldNearest[3], double centre) noexcept;
// External shapes (LbWorldFieldExternal.cpp): the matching shapes of a Collect External Shapes row (#100: minus the
// shapes that ignore this instance), their GPU block, and their sample at world position p (signed distance,
// normal, push out or around, velocity, channels).
void bindExternals(const Definition &definition, const std::vector<External> &externals, EffectId instance,
                   Binding &binding);
void packExternals(const Binding &binding, std::vector<std::uint32_t> &out, std::size_t base);
void sampleExternals(const Binding &binding, const double p[3], Sample &result, double worldDirection[3], double worldForce[3],
                     double worldNearest[3], double worldVelocity[3], double centre) noexcept;
// The collected points around world position p (LbWorldFieldPoints.cpp).
void samplePoints(const Binding &binding, const double p[3], Sample &result, double worldDirection[3], double worldNearest[3],
                  std::uint32_t needs, double centre) noexcept;
// Trilinear lookup of a binding's lingering wind block at world position p, added to out.
void lingerLookup(const Binding &binding, const double p[3], double out[3]) noexcept;
} // namespace liberafx::world_field::detail
