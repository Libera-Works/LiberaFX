#pragma once
#include "liberafx/engine/Particles/LbCpuParticles.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// How fast the points of a topology move (#350, docs/design/line-velocity-field.md): the place now minus the place at the
// update before, by point id. It exists only for lines that a Line Velocity Field reads.
namespace liberafx::topology
{
class LineVelocity final
{
  public:
    static constexpr std::uint32_t kStride = 4; // floats a point: velocity xyz, 0 (libera_ribbon_topology_set_values)
    // A step this many times faster than the one before it is a jump (a teleport), not a movement.
    static constexpr double kJump = 4;

    // Forgets every point (a restart, a seek).
    void reset() noexcept;
    // values() for these points. A time that did not move keeps the velocities and takes the new places; one that went
    // back starts again.
    void update(double time, const CpuParticleSnapshot *points, std::size_t count);
    const std::vector<float> &values() const noexcept { return values_; }
    // The points of the last update without an earlier place (indices): their velocity is 0 until setBorn gives one.
    const std::vector<std::uint32_t> &born() const noexcept { return born_; }
    void setBorn(std::size_t place, const double velocity[3]) noexcept; // of born()[place]

  private:
    struct Point final
    {
        std::uint64_t id = 0;
        float position[3]{}, velocity[3]{};
        float speed = -1;        // of the last step as measured, a jump included; below 0: not known yet
        std::uint32_t index = 0; // in the update's points
    };
    std::vector<Point> before_, now_; // sorted by id
    std::vector<float> values_;
    std::vector<std::uint32_t> born_, bornAt_; // indices, and their places in now_
    double time_ = 0;
    bool started_ = false;
};
} // namespace liberafx::topology
