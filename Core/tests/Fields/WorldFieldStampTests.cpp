// The number of a Field that says whether it is the same as in the frame before (docs/design/fluid-fill.md): a fluid that stands still is made again
// only when the number changes.
#include "../../Source/Fields/LbWorldField.h"
#include "../../Source/Fields/LbWorldFieldStamp.h"
#include "../TestCheck.h"

#include <cstdio>
#include <vector>

namespace wf = liberafx::world_field;

namespace world_field_stamp_tests
{
using Words = std::vector<std::uint32_t>;

auto ball(double x, double radius = 1) -> wf::Definition
{
    auto shape = wf::SdfShape{};
    shape.primitive = wf::SdfPrimitive::Sphere;
    shape.center = {x, 0, 0};
    shape.size = {1, 0, 0};
    auto field = wf::Definition{};
    field.kind = wf::Kind::Sdf;
    field.radius = radius;
    field.sdfShapes = {shape};
    return field;
}

auto pattern(double speed) -> wf::Definition
{
    auto field = wf::Definition{};
    field.kind = wf::Kind::Procedural;
    field.radius = 2;
    field.frequency = 1;
    field.speed = speed;
    return field;
}

auto packed(const std::vector<wf::Definition>& fields, double time = 0, const wf::Matrix& world = wf::kLbIdentity) -> Words
{
    auto frame = wf::Frame{};
    const auto* view = frame.bind(&frame, 1, fields, world, time);
    LIBERAFX_CHECK(view != nullptr);
    auto words = Words{};
    wf::pack(*view, words);
    return words;
}

auto stamp(const Words& words, std::int64_t field = 0) -> std::uint64_t { return wf::stampOf(words.data(), words.size(), field); }
} // namespace world_field_stamp_tests

int main()
{
    using namespace world_field_stamp_tests;
    const auto still = stamp(packed({ball(0)}));
    LIBERAFX_CHECK(still != 0 && still == stamp(packed({ball(0)})));
    LIBERAFX_CHECK(still == stamp(packed({ball(0)}, 5)));                 // time alone changes nothing
    LIBERAFX_CHECK(still == stamp(packed({ball(0), ball(3)})));           // neither does another Field behind it
    LIBERAFX_CHECK(still != stamp(packed({ball(0.01)})));                 // its shape does,
    LIBERAFX_CHECK(still != stamp(packed({ball(0, 1.01)})));              // its soft edge,
    auto moved = wf::kLbIdentity;
    moved[3] = 0.5;
    LIBERAFX_CHECK(still != stamp(packed({ball(0)}, 0, moved)));          // and the place of the effect
    LIBERAFX_CHECK(stamp(packed({ball(3), ball(0)}), 1) == stamp(packed({ball(4), ball(0)}), 1)); // the Field before it moves, not this one

    // A pattern moves with the clock only when it has a speed.
    LIBERAFX_CHECK(stamp(packed({pattern(0)}, 1)) != 0 && stamp(packed({pattern(0)}, 1)) == stamp(packed({pattern(0)}, 2)));
    LIBERAFX_CHECK(stamp(packed({pattern(1)}, 1)) != stamp(packed({pattern(1)}, 2)));

    // What is another Field in every frame has no number: a fluid, here one that has published nothing.
    auto fluid = wf::Definition{};
    fluid.kind = wf::Kind::CollectFluids;
    fluid.radius = 1;
    LIBERAFX_CHECK(stamp(packed({fluid})) == 0);

    // Words that are not whole, or have no such Field.
    const auto words = packed({ball(0)});
    LIBERAFX_CHECK(wf::stampOf(nullptr, 0, 0) == 0 && stamp(words, 1) == 0 && stamp(words, -1) == 0 && stamp(words, 1000) == 0);
    for (auto size = std::size_t{0}; size < words.size(); ++size) LIBERAFX_CHECK(wf::stampOf(words.data(), size, 0) == 0);
    std::puts("World Field stamp: ok");
    return 0;
}
