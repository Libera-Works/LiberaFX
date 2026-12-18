#pragma once
#include "LbWorldField.h"

#include <algorithm>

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

// Published Fields at world position p: core distance, nearest core point, combined force.
void sampleAttractors(const std::vector<Attractor> &attractors, Combine combine, const double p[3], Sample &result,
                      double worldDirection[3], double worldForce[3], double worldNearest[3]) noexcept;
// External shapes (LbWorldFieldExternal.cpp): the matching shapes of a Collect External Shapes row (#100: minus the
// shapes that ignore this instance), their GPU block, and their sample at world position p (signed distance,
// normal, push out or around, velocity, channels).
void bindExternals(const Definition &definition, const std::vector<External> &externals, std::uintptr_t instance,
                   Binding &binding);
void packExternals(const Binding &binding, std::vector<std::uint32_t> &out, std::size_t base);
void sampleExternals(const Binding &binding, const double p[3], Sample &result, double worldDirection[3], double worldForce[3],
                     double worldNearest[3], double worldVelocity[3]) noexcept;
// The collected points around world position p (LbWorldFieldPoints.cpp).
void samplePoints(const Binding &binding, const double p[3], Sample &result, double worldDirection[3], double worldNearest[3],
                  std::uint32_t needs) noexcept;
// Trilinear lookup of a binding's lingering wind block at world position p, added to out.
void lingerLookup(const Binding &binding, const double p[3], double out[3]) noexcept;
} // namespace liberafx::world_field::detail
