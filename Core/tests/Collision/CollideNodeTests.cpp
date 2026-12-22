// #167 Collide Plane / Sphere / Box: push-out, bounce, friction, inside containers, the solid box's nearest face,
// guards and registration as built-in nodes. The GPU Collide Shape lowering is checked against the same cases in
// Converter/Gpu.Tests (CollideShapeTests.cs).
#include "../../Source/Collision/LbCollideNodes.h"
#include "../Vm/CustomInvocationFixture.h"
#include "../TestCheck.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace liberafx::collide_node_tests
{
using Inputs = std::array<double, 32>;
using Outputs = std::array<double, 12>;
using collide_node_detail::CollideFloat3;
using collide_node_detail::CollideShape;

auto near(double a, double b) -> bool { return std::fabs(a - b) < 1e-5; }

auto node(unsigned id) -> const CustomNodeDescriptor&
{
    for (const auto& entry : collide_node_detail::collideNodeDescriptors())
        if (entry.typeId[15] == id) return entry;
    std::abort();
}

void set(Inputs& inputs, unsigned input, double x, double y = 0, double z = 0)
{
    inputs[input * 4] = x;
    inputs[input * 4 + 1] = y;
    inputs[input * 4 + 2] = z;
}

void runPlane()
{
    // A particle 0.02 m below a ground at y = 0, falling at 2 m/s and sliding at 1 m/s; radius 0.05, bounce 0.5,
    // friction 0.2: it is put on the ground at y = 0.05, comes back up at 1 m/s and slides at 0.8 m/s.
    auto inputs = Inputs{};
    set(inputs, 0, 3, -0.02, 1);
    set(inputs, 1, 1, -2, 0);
    set(inputs, 2, 0.05);
    set(inputs, 3, 0.5);
    set(inputs, 4, 0.2);
    set(inputs, 5, 0, 0, 0);
    set(inputs, 6, 0, 2, 0);
    auto out = Outputs{};
    LIBERAFX_CHECK(runtime_test_fixture::invokeCustom(node(1), inputs, out) == Result::Ok);
    LIBERAFX_CHECK(near(out[0], 3) && near(out[1], 0.05) && near(out[2], 1));
    LIBERAFX_CHECK(near(out[4], 0.8) && near(out[5], 1) && near(out[6], 0) && out[8] == 1);
    // Above the ground: nothing changes and Hit is 0.
    set(inputs, 0, 3, 1, 1);
    LIBERAFX_CHECK(runtime_test_fixture::invokeCustom(node(1), inputs, out) == Result::Ok);
    LIBERAFX_CHECK(near(out[1], 1) && near(out[5], -2) && out[8] == 0);
    // Touching but already leaving: pushed out, the velocity is kept.
    set(inputs, 0, 3, 0.01, 1);
    set(inputs, 1, 0, 3, 0);
    LIBERAFX_CHECK(runtime_test_fixture::invokeCustom(node(1), inputs, out) == Result::Ok);
    LIBERAFX_CHECK(near(out[1], 0.05) && near(out[5], 3) && out[8] == 1);
    // Bounce 0 and friction 1 stop the particle where it lands.
    set(inputs, 0, 3, -0.02, 1);
    set(inputs, 1, 1, -2, 0);
    set(inputs, 3, 0);
    set(inputs, 4, 1);
    LIBERAFX_CHECK(runtime_test_fixture::invokeCustom(node(1), inputs, out) == Result::Ok);
    LIBERAFX_CHECK(near(out[4], 0) && near(out[5], 0) && near(out[6], 0));
}

void runSphere()
{
    // Solid ball of radius 1 at the origin: a particle at (0.9, 0, 0) moving -x leaves at x = 1.1 moving +x.
    auto result = collide_node_detail::collideShape(CollideShape::Sphere, false, {0.9f, 0, 0}, {-1, 0, 0}, {0.1f, 1, 0}, {0, 0, 0}, {1, 0, 0});
    LIBERAFX_CHECK(result.hit == 1 && near(result.position.x, 1.1) && near(result.velocity.x, 1));
    // Inside a ball of radius 2: a particle at (0, 1.98, 0) moving up stays 0.1 inside the wall, moving down.
    result = collide_node_detail::collideShape(CollideShape::Sphere, true, {0, 1.98f, 0}, {0, 3, 0}, {0.1f, 1, 0}, {0, 0, 0}, {2, 0, 0});
    LIBERAFX_CHECK(result.hit == 1 && near(result.position.y, 1.9) && near(result.velocity.y, -3));
    // Well inside the container: untouched.
    result = collide_node_detail::collideShape(CollideShape::Sphere, true, {0.5f, 0, 0}, {0, 3, 0}, {0.1f, 1, 0}, {0, 0, 0}, {2, 0, 0});
    LIBERAFX_CHECK(result.hit == 0 && near(result.position.x, 0.5) && near(result.velocity.y, 3));
}

void runBox()
{
    const auto half = CollideFloat3{1, 0.5f, 2};
    // Solid box: from above, a particle just over the top face lands on it.
    auto result = collide_node_detail::collideShape(CollideShape::Box, false, {0.2f, 0.52f, 0}, {0, -1, 0}, {0.05f, 0, 0}, {0, 0, 0}, half);
    LIBERAFX_CHECK(result.hit == 1 && near(result.position.y, 0.55) && near(result.velocity.y, 0));
    // Its centre got inside (deep in, nearest the +x face): it leaves through +x.
    result = collide_node_detail::collideShape(CollideShape::Box, false, {0.9f, 0, 0}, {-1, 0, 0}, {0.05f, 1, 0}, {0, 0, 0}, half);
    LIBERAFX_CHECK(result.hit == 1 && near(result.position.x, 1.05) && near(result.velocity.x, 1));
    // Near a corner, outside: the push is along the corner's direction.
    result = collide_node_detail::collideShape(CollideShape::Box, false, {1.02f, 0.52f, 0}, {0, 0, 0}, {0.05f, 0, 0}, {0, 0, 0}, half);
    LIBERAFX_CHECK(result.hit == 1 && near(result.position.x - 1, result.position.y - 0.5) && result.position.x > 1.02);
    // Inside a room: a particle at the ceiling moving up comes back down, 0.05 below it.
    result = collide_node_detail::collideShape(CollideShape::Box, true, {0, 0.49f, 0}, {0.5f, 2, 0}, {0.05f, 1, 0}, {0, 0, 0}, half);
    LIBERAFX_CHECK(result.hit == 1 && near(result.position.y, 0.45) && near(result.velocity.y, -2) && near(result.velocity.x, 0.5));
    // A particle that escaped the room comes back in.
    result = collide_node_detail::collideShape(CollideShape::Box, true, {0, 0.8f, 0}, {0, 2, 0}, {0.05f, 1, 0}, {0, 0, 0}, half);
    LIBERAFX_CHECK(result.hit == 1 && near(result.position.y, 0.45) && near(result.velocity.y, -2));
}

void runGuards()
{
    auto inputs = Inputs{};
    auto out = Outputs{};
    set(inputs, 0, std::numeric_limits<double>::quiet_NaN());
    LIBERAFX_CHECK(runtime_test_fixture::invokeCustom(node(2), inputs, out) == Result::NonFinite);
    // A zero plane normal falls back to up; a negative radius is 0.
    auto result = collide_node_detail::collideShape(CollideShape::Plane, false, {0, -1, 0}, {0, -1, 0}, {-1, 0, 0}, {0, 0, 0}, {0, 0, 0});
    LIBERAFX_CHECK(result.hit == 1 && near(result.position.y, 0) && near(result.velocity.y, 0));
}

void runRegistry()
{
    auto count = std::size_t{};
    const auto* registry = builtinNodes(count);
    for (const auto& entry : collide_node_detail::collideNodeDescriptors())
    {
        auto found = 0;
        for (auto i = std::size_t{}; i < count; ++i)
        {
            auto same = true;
            for (auto byte = 0; byte < 16; ++byte) same = same && registry[i].typeId[byte] == entry.typeId[byte];
            found += same ? 1 : 0;
        }
        LIBERAFX_CHECK(found == 1);
    }
}
} // namespace liberafx::collide_node_tests

int main()
{
    using namespace liberafx::collide_node_tests;
    runPlane();
    runSphere();
    runBox();
    runGuards();
    runRegistry();
    std::puts("collide node tests passed");
    return 0;
}
