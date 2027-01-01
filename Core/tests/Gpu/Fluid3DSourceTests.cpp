// #565: the source of a Fluid 3D in the same table as that of a Fluid 2D (Fluid2DSourceTests.cpp): its speed, a source that only pours, and the force
// "Push at the source" (docs/design/fluid-sources.md).

#include "../TestCheck.h"
#include "../../Source/Gpu/LbFluid3DReference.h"

#include <cmath>
#include <cstdio>

namespace fluid3d_source_tests
{
using namespace liberafx;
using namespace liberafx::gpu_reference;
using fluid3d_simulation::Cells;
using fluid3d_simulation::Simulation;

constexpr auto kLbCells = 24;
constexpr auto kLbMiddle = std::size_t(kLbCells / 2 + kLbCells * (kLbCells / 2 + kLbCells * (kLbCells / 2)));
constexpr auto kLbPush = 11u; // GpuForceKind SourcePush

auto settings(std::uint32_t model) -> gpu::Fluid3DSettings
{
    auto s = gpu::Fluid3DSettings{};
    s.model = model;
    s.width = s.height = s.depth = kLbCells;
    s.pressureIterations = 20;
    s.buoyancy = 0;
    s.sourceX = s.sourceY = s.sourceZ = 0.5f;
    s.sourceRadius = 0.3f;
    s.sourceAmount = 0;
    s.sourceTemperature = 0;
    return s;
}

auto play(const gpu::Fluid3DSettings& s, int steps, float step) -> Simulation
{
    auto run = Simulation(s, 4);
    for (auto index = 0; index < steps; ++index) run.step(step);
    return run;
}

auto velocity(const Simulation& run) -> const Cells& { return run.fields[std::size_t(gpu::Fluid3DField::Velocity)]; }

auto speedOf(const float4& v) -> float { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

auto speeds() -> void
{
    auto wrong = 0;
    for (const auto model : {0u, 1u})
        for (const auto speed : {0.5f, 2.0f})
            for (const auto steps : {30, 60})
            {
                auto s = settings(model);
                s.sourceVelocityY = speed;
                const auto found = velocity(play(s, steps, 0.5f / float(steps)))[kLbMiddle].y;
                const auto good = std::fabs(found - speed) < 0.2f * speed;
                std::printf("model %u, %.1f m/s, %d steps in half a second: %.3f m/s%s\n", model, speed, steps, found, good ? "" : "  WRONG");
                wrong += good ? 0 : 1;
            }
    LIBERAFX_CHECK(wrong == 0);
}

auto pours() -> void
{
    for (const auto model : {0u, 1u})
    {
        auto none = settings(model);
        none.forceCount = 1;
        none.forces[0].kind = 2; // curl noise: it does not come to rest in a closed box
        none.forces[0].frequency = 2;
        auto pouring = none, holding = none;
        none.sourceEnabled = false;
        pouring.sourceSetsSpeed = false;
        pouring.sourceVelocityY = 3;
        holding.sourceVelocityY = 0;
        const auto free = play(none, 20, 1.0f / 60), poured = play(pouring, 20, 1.0f / 60);
        for (auto index = std::size_t{0}; index < velocity(free).size(); ++index)
        {
            const auto &a = velocity(free)[index], &b = velocity(poured)[index];
            LIBERAFX_CHECK(a.x == b.x && a.y == b.y && a.z == b.z);
        }
        const auto moved = speedOf(velocity(free)[kLbMiddle]), held = speedOf(velocity(play(holding, 20, 1.0f / 60))[kLbMiddle]);
        std::printf("model %u: %.3f m/s without a source, %.3f m/s where it holds the flow\n", model, moved, held);
        LIBERAFX_CHECK(held < 0.5f * moved);
    }
}

auto pushes() -> void
{
    auto s = settings(0);
    s.sourceSetsSpeed = false;
    s.forceCount = 1;
    s.forces[0].kind = kLbPush;
    s.forces[0].z = 4;
    const auto pushed = velocity(play(s, 30, 1.0f / 60))[kLbMiddle];
    std::printf("a push of 4 m/s2 along z for half a second: %.3f m/s\n", pushed.z);
    LIBERAFX_CHECK(pushed.z > 0.2f && std::fabs(pushed.x) < 0.1f * pushed.z && std::fabs(pushed.y) < 0.1f * pushed.z);
    s.sourceSeconds = 0.001f; // the push ends with the source
    auto run = Simulation(s, 4);
    run.time = 1;
    run.step(1.0f / 60);
    LIBERAFX_CHECK(speedOf(velocity(run)[kLbMiddle]) == 0);
}
} // namespace fluid3d_source_tests

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a check that fails ends the program: its numbers must be out before
    fluid3d_source_tests::speeds();
    fluid3d_source_tests::pours();
    fluid3d_source_tests::pushes();
    return 0;
}
