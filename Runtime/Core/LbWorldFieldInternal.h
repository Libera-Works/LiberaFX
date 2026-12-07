#pragma once
#include "LbWorldField.h"

// Sampling shared by LbWorldField.cpp and LbWorldFieldLinger.cpp.
namespace liberafx::world_field::detail
{
// Published Fields at world position p: core distance, nearest core point, combined force.
void sampleAttractors(const std::vector<Attractor> &attractors, Combine combine, const double p[3], Sample &result,
                      double worldDirection[3], double worldForce[3], double worldNearest[3]) noexcept;
// External shapes at world position p (signed distance, normal, push out, velocity).
void sampleExternals(const Binding &binding, const double p[3], Sample &result, double worldDirection[3], double worldForce[3],
                     double worldNearest[3], double worldVelocity[3]) noexcept;
// Trilinear lookup of a binding's lingering wind block at world position p, added to out.
void lingerLookup(const Binding &binding, const double p[3], double out[3]) noexcept;
} // namespace liberafx::world_field::detail
