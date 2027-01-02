#pragma once
// #437 (docs/design/spread-births.md): the births of one step are spread along the way that their emitter took in it, and over its
// time when the emitter stands still (#624). The
// CPU particles (LbCpuParticleSimulation.cpp) and the GPU rows of a host (LbSpawnableHostBirthSpread.cpp) both use this;
// LiberaGpuPlaceBirth in GpuParticle.lsl evaluates the packed rows by the same rule.
#include "liberafx/engine/Vm/LbVfxRuntime.h"

#include <array>
#include <cstdint>
#include <vector>

namespace liberafx::birth_spread {
// The state of an Emitter Rate and an Emission Burst node (LbCpuParticleNodes.cpp).
struct EmitterState final {
    double total = 0, previousTime = -1, previousTrigger = 0;
};
// The Emitter Rate nodes whose births a system spreads, in the program of its scope.
struct Rates final {
    std::vector<std::uint32_t> indices; // of the nodes in that program, looked up once; reserve before the first frame
    // The sum of their exact totals and of the whole parts they gave out. False when one is not there.
    auto read(Instance& scope, const std::vector<std::array<std::uint8_t, 16>>& nodes, double& total, double& whole) noexcept -> bool;
};

using Matrix = std::array<double, 16>; // row-major, affine
using Rows = std::array<double, 12>;   // its first three rows

// From one matrix to another: the place goes straight, the linear part turns evenly about an axis and stretches evenly.
struct Way final {
    Rows from{}; // the start
    Rows to{};   // the end, its linear part turned back by the whole angle
    Rows end{};  // the end itself
    std::array<double, 3> axis{0, 0, 1};
    double angle = 0; // radians, 0 .. pi
    // The rows at `part` of the way: 1 or more gives the end bit for bit.
    auto at(double part) const noexcept -> Rows;
    // What is left of it from there: end x at(part)^-1, the identity when that cannot be inverted.
    auto rest(double part) const noexcept -> Matrix;
};
auto makeWay(const Matrix& previous, const Matrix& current) noexcept -> Way;

// #632: the Emitter Delta of Spawn: what the emitter goes in the time of a step, when `share` is that time by the time of its way. Less than 1:
// the last part of the way; more: the way goes on straight behind its start; 0: none, the identity.
struct Delta final {
    Matrix matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::array<double, 3> position{};
};
auto lastPart(const Matrix& previous, const Matrix& current, double share) noexcept -> Delta;

// When the births of a step come: birth k (from 0) at part(k) of it, those after `count` (bursts) at its end.
struct Births final {
    std::uint32_t count = 0;
    double fraction = 0; // how far the next birth had come when the step started, 0 .. 1
    double amount = 0;   // births in the step, with fraction
    bool moves = false;  // the emitter did; else only the age of the births differs, and there is no way to work out
    auto part(std::uint64_t index) const noexcept -> double;
};

// The step before, of one system.
struct Track final {
    Matrix matrix{};
    double total = 0;            // the exact totals of its rates
    double whole = 0;            // the sum of their whole parts
    bool started = false;
    // Moves on to this step. True when its births are to be spread: the emitter gave birth and did not jump. One that stands
    // still (#624) must have given birth to two or more: with one a step there is nothing to tell apart.
    auto advance(const Matrix& current, double nextTotal, double nextWhole, bool jumped, Births& births, Matrix& previous) noexcept -> bool;
};

// The rows a GPU particle kernel reads (FieldMappings kLbGpuBirthRow): (count, fraction, 1 / amount, angle), from, to, (axis,
// 1 for an emitter that stands still).
inline constexpr std::uint32_t kLbGpuRows = 8;
using GpuRows = std::array<float, kLbGpuRows * 4>;
auto pack(const Way& way, const Births& births) noexcept -> GpuRows;
} // namespace liberafx::birth_spread
