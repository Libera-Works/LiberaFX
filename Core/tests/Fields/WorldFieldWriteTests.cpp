#include "../../Source/Fields/LbWorldField.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// world-layers.md §4.6 (writing to Fields: shape, push, time, combine, physics)
// and W7a (external shapes the engine registers).
namespace wf = liberafx::world_field;

namespace
{
const wf::TagList kWind{"Libera.Wind"};
const wf::TagList kHand{"Libera.Hand"};

bool near(double a, double b, double tolerance = 1e-9) { return std::abs(a - b) <= tolerance; }

float asFloat(std::uint32_t u)
{
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}

wf::Definition publish()
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::PublishAttractor;
    definition.publishTags = kWind;
    definition.radius = 2;
    definition.strength = 3;
    return definition;
}

wf::Definition reader(wf::Kind kind, const wf::TagList &tags)
{
    auto definition = wf::Definition{};
    definition.kind = kind;
    definition.queryTags = tags;
    definition.radius = 1;
    definition.strength = 2;
    definition.maxSources = 64;
    return definition;
}

void timeShapes()
{
    auto definition = publish();
    LIBERAFX_CHECK(wf::timeScale(definition, 100) == 1);
    definition.timeShape = wf::TimeShape::Burst;
    definition.duration = 0.5;
    LIBERAFX_CHECK(wf::timeScale(definition, 0) == 1 && wf::timeScale(definition, 0.49) == 1 && wf::timeScale(definition, 0.5) == 0);
    definition.timeShape = wf::TimeShape::Fade;
    LIBERAFX_CHECK(near(wf::timeScale(definition, 0.25), 0.5) && wf::timeScale(definition, 0.6) == 0);
    // A Field whose time is over is not published at all.
    auto frame = wf::Frame{};
    frame.addAttractor(1, definition, wf::kLbIdentity, 0.6);
    const double p[3] = {0, 0, 0};
    LIBERAFX_CHECK(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, p).count == 0);
    frame.addAttractor(1, definition, wf::kLbIdentity, 0.25);
    LIBERAFX_CHECK(near(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, p).force[0], 0)); // at the core: no pull direction
}

void pushes()
{
    // Wind: a box (half size 1) blowing along +y at strength 3, reach 2 outside it.
    auto wind = publish();
    wind.publishShape = wf::PublishShape::Box;
    wind.extent = {1, 1, 1};
    wind.forceMode = wf::ForceMode::Direction;
    wind.direction = {0, 2, 0};
    auto frame = wf::Frame{};
    auto world = wf::kLbIdentity;
    world[3] = 10; // the effect sits at x = 10
    frame.addAttractor(1, wind, world, 0);
    const double inBox[3] = {10.5, 0, 0}, outside[3] = {12, 0, 0}, far[3] = {13.5, 0, 0};
    auto s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, inBox);
    LIBERAFX_CHECK(s.inside == 1 && s.influence == 1 && near(s.force[1], 3) && near(s.force[0], 0) && s.distance == 0);
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, outside);
    LIBERAFX_CHECK(near(s.influence, 0.5) && near(s.force[1], 1.5) && near(s.distance, 1) && near(s.nearest[0], 11));
    LIBERAFX_CHECK(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, far).inside == 0);

    // Vortex around +z through the center: at +x the push points to +y.
    auto vortex = publish();
    vortex.forceMode = wf::ForceMode::Vortex;
    vortex.direction = {0, 0, 1};
    frame.clear();
    frame.addAttractor(1, vortex, wf::kLbIdentity, 0);
    const double east[3] = {1, 0, 0};
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, east);
    LIBERAFX_CHECK(near(s.force[0], 0) && near(s.force[1], 1.5) && near(s.force[2], 0));

    // Attract (the default) keeps the old pull: toward the point, Strength * (1 - d / Radius).
    frame.clear();
    frame.addAttractor(1, publish(), wf::kLbIdentity, 0);
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, east);
    LIBERAFX_CHECK(near(s.force[0], -1.5) && near(s.influence, 0.5));
}

void combine()
{
    // Two winds at the same place: +x strength 3 and +y strength 1.
    auto strong = publish();
    strong.forceMode = wf::ForceMode::Direction;
    strong.direction = {1, 0, 0};
    auto weak = strong;
    weak.direction = {0, 1, 0};
    weak.strength = 1;
    auto frame = wf::Frame{};
    frame.addAttractor(1, strong, wf::kLbIdentity, 0);
    frame.addAttractor(2, weak, wf::kLbIdentity, 0);
    const double p[3] = {0, 0, 0};
    auto s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, p);
    LIBERAFX_CHECK(near(s.force[0], 3) && near(s.force[1], 1) && s.count == 2);
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Max, p);
    LIBERAFX_CHECK(near(s.force[0], 3) && near(s.force[1], 0));
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Min, p);
    LIBERAFX_CHECK(near(s.force[0], 0) && near(s.force[1], 1));
    // The same through a consumer's binding.
    auto definitions = std::vector<wf::Definition>{reader(wf::Kind::CollectFields, kWind)};
    definitions[0].combine = wf::Combine::Max;
    definitions[0].excludeSelf = false;
    const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(near(wf::sample(*view, 0, p).force[0], 3) && near(wf::sample(*view, 0, p).force[1], 0));
}

void physics()
{
    auto blast = publish();
    blast.timeShape = wf::TimeShape::Burst;
    blast.duration = 0.2;
    blast.physics = true;
    blast.strength = -5;
    auto frame = wf::Frame{};
    frame.addAttractor(1, blast, wf::kLbIdentity, 0, true);
    LIBERAFX_CHECK(frame.physicsEvents().size() == 1 && frame.physicsEvents()[0].impulse && frame.physicsEvents()[0].strength == -5 &&
           frame.physicsEvents()[0].radius == 2);
    frame.clear();
    frame.addAttractor(1, blast, wf::kLbIdentity, 0.1, false); // still bursting, impulse already sent
    LIBERAFX_CHECK(frame.physicsEvents().empty() && frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, blast.offset.data()).count == 1);
    auto steady = publish();
    steady.physics = true;
    steady.publishShape = wf::PublishShape::Box;
    steady.extent = {0, 3, 4};
    frame.clear();
    frame.addAttractor(1, steady, wf::kLbIdentity, 7);
    LIBERAFX_CHECK(frame.physicsEvents().size() == 1 && !frame.physicsEvents()[0].impulse && near(frame.physicsEvents()[0].radius, 7));
    // Without physics nothing is sent.
    frame.clear();
    frame.addAttractor(1, publish(), wf::kLbIdentity, 0, true);
    LIBERAFX_CHECK(frame.physicsEvents().empty());
}

void externals()
{
    double n[3], q[3];
    auto sphere = wf::External{};
    sphere.extent = {1, 0, 0};
    const double p[3] = {3, 0, 0};
    LIBERAFX_CHECK(near(wf::signedDistance(sphere, p, n, q), 2) && near(n[0], 1) && near(q[0], 1));
    auto capsule = wf::External{};
    capsule.type = wf::ExternalType::Capsule;
    capsule.extent = {0.5, 0, 2};
    const double side[3] = {0, 1, 1.5}, top[3] = {0, 0, 3};
    LIBERAFX_CHECK(near(wf::signedDistance(capsule, side, n, q), 0.5) && near(n[1], 1));
    LIBERAFX_CHECK(near(wf::signedDistance(capsule, top, n, q), 0.5) && near(n[2], 1));
    auto box = wf::External{};
    box.type = wf::ExternalType::Box;
    box.extent = {1, 2, 3};
    const double inside[3] = {0.8, 0, 0}, corner[3] = {2, 3, 0};
    LIBERAFX_CHECK(near(wf::signedDistance(box, inside, n, q), -0.2) && near(n[0], 1) && near(q[0], 1));
    LIBERAFX_CHECK(near(wf::signedDistance(box, corner, n, q), std::sqrt(2.0)) && near(n[0], std::sqrt(0.5)) && near(q[1], 2));

    // A Collect External Shapes Field: signed distance, inside, normal, velocity and push.
    auto frame = wf::Frame{};
    auto hand = sphere;
    hand.center = {5, 0, 0};
    hand.velocity = {0, 0, 4};
    frame.addExternal(kHand, hand);
    auto other = sphere;
    other.center = {-50, 0, 0};
    // The frame keeps a pointer to the tags (as EffectWorld does), so they must outlive it: not a temporary.
    const auto rock = wf::TagList{"Libera.Rock"};
    frame.addExternal(rock, other);
    auto definitions = std::vector<wf::Definition>{reader(wf::Kind::CollectExternal, kHand)};
    auto world = wf::kLbIdentity;
    world[3] = 4; // effect origin at x = 4: effect (1.5, 0, 0) is world (5.5, 0, 0)
    const auto *view = frame.bind(&frame, 1, definitions, world);
    LIBERAFX_CHECK((*view->bindings)[0].externals.size() == 1);
    const double in[3] = {1.5, 0, 0}, out[3] = {2.5, 0, 0}, gone[3] = {-3, 0, 0};
    auto s = wf::sample(*view, 0, in);
    LIBERAFX_CHECK(s.inside == 1 && near(s.distance, -0.5) && s.influence == 1 && near(s.direction[0], 1) && near(s.force[0], 2) &&
           near(s.velocity[2], 4) && near(s.nearest[0], 2));
    s = wf::sample(*view, 0, out);
    LIBERAFX_CHECK(s.inside == 0 && near(s.distance, 0.5) && near(s.influence, 0.5) && near(s.force[0], 1) && s.count == 1);
    s = wf::sample(*view, 0, gone);
    LIBERAFX_CHECK(s.count == 0 && s.inside == 0 && s.velocity[2] == 0);

    // Packed for the GPU: kind 4, combine and strength in the header, 24 floats per shape.
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*view, words);
    const auto *e = &words[wf::kLbPackHeaderWords];
    LIBERAFX_CHECK(e[0] == 4 && e[4] == 1 && e[18] == 0 && asFloat(e[19]) == 2);
    LIBERAFX_CHECK(asFloat(words[e[5]]) == 5 && asFloat(words[e[5] + 3]) == 0 && asFloat(words[e[5] + 7]) == 1 &&
           asFloat(words[e[5] + 18]) == 4 && asFloat(words[e[5] + 19]) == 1 && e[21] == 0);
}

// #100 (actor-field.md §2): per-shape strength and channels, Around, ignored effect instances.
void actorShapes()
{
    auto hand = wf::External{};
    hand.extent = {1, 0, 0};
    hand.center = {5, 0, 0};
    hand.strength = 0.5;
    hand.channels = {0.25, 1, 2, 3};
    const auto ignored = std::vector<std::uintptr_t>{7};
    hand.ignored = &ignored;
    auto weak = hand;
    weak.center = {5, 3, 0};
    weak.strength = 4;
    weak.channels = {9, 9, 9, 9};
    weak.ignored = nullptr;
    auto frame = wf::Frame{};
    frame.addExternal(kHand, hand);
    frame.addExternal(kHand, weak);
    auto definitions = std::vector<wf::Definition>{reader(wf::Kind::CollectExternal, kHand)};
    definitions[0].radius = 2;
    const double at[3] = {6.5, 0, 0}; // 0.5 outside the hand: weight 0.75; 2.35 from the other surface: out of reach
    // Out: node strength 2 x shape strength 0.5 x weight 0.75 along +x; Channels of the nearest shape.
    auto *view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity);
    auto s = wf::sample(*view, 0, at);
    LIBERAFX_CHECK(s.count == 1 && near(s.force[0], 0.75) && near(s.influence, 0.75) && s.channels[0] == 0.25 && s.channels[3] == 3);
    // Around: axis z x normal +x = +y, same size; Direction stays the normal.
    definitions[0].forceMode = wf::ForceMode::Vortex;
    view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity);
    s = wf::sample(*view, 0, at);
    LIBERAFX_CHECK(near(s.force[0], 0) && near(s.force[1], 0.75) && near(s.direction[0], 1));
    // On the axis (the sphere's pole) Around does not push.
    const double pole[3] = {5, 0, 1.5};
    s = wf::sample(*view, 0, pole);
    LIBERAFX_CHECK(s.count == 1 && near(s.force[0], 0) && near(s.force[1], 0) && near(s.force[2], 0));
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*view, words);
    const auto *e = &words[wf::kLbPackHeaderWords];
    LIBERAFX_CHECK(e[4] == 2 && e[21] == 2 && asFloat(words[e[5] + 19]) == 0.5f && asFloat(words[e[5] + 20]) == 0.25f &&
           asFloat(words[e[5] + 23]) == 3 && asFloat(words[e[5] + 24 + 19]) == 4);
    // Instance 7 is ignored by the hand: it collects only the other shape.
    view = frame.bind(&frame, 7, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK((*view->bindings)[0].externals.size() == 1 && (*view->bindings)[0].externals[0].strength == 4);
    s = wf::sample(*view, 0, at);
    LIBERAFX_CHECK(s.count == 0 && s.channels[0] == 0);
    // Strongest: the measure is weight x |node x shape strength|.
    definitions[0].forceMode = wf::ForceMode::Attract;
    definitions[0].combine = wf::Combine::Max;
    definitions[0].radius = 4;
    view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity);
    s = wf::sample(*view, 0, at); // hand: weight 0.875, |1|; weak: 2.35 out, weight 0.41, |8| -> weak wins
    LIBERAFX_CHECK(s.count == 2 && near(s.influence, 1 - (std::sqrt(11.25) - 1) / 4) && s.channels[0] == 0.25);
}
void linger()
{
    // A wind box (half size 1, reach 1) blowing +x at 2 with Linger 0.5 s, on a 1 m grid.
    auto wind = publish();
    wind.publishShape = wf::PublishShape::Box;
    wind.extent = {1, 1, 1};
    wind.radius = 1;
    wind.strength = 2;
    wind.forceMode = wf::ForceMode::Direction;
    wind.direction = {1, 0, 0};
    wind.linger = 0.5;
    auto grid = wf::LingerGrid{1.0};
    auto frame = wf::Frame{};
    const double at[3] = {0.5, 0.5, 0.5};
    // Blow for 3 s at 60 fps: the cells settle on the push itself.
    for (auto step = 0; step < 180; ++step)
    {
        frame.clear();
        frame.addAttractor(1, wind, wf::kLbIdentity, step / 60.0);
        frame.settle(&grid, 1.0 / 60);
    }
    // A Field that covers more cells than the grid takes from one leaves nothing, and its publisher gets its row.
    {
        auto large = wind;
        large.extent = {20, 20, 20};
        auto empty = wf::LingerGrid{1.0};
        auto refused = std::vector<std::uint32_t>{};
        frame.clear();
        frame.addAttractor(1, wind, wf::kLbIdentity, 0, false, 3, &refused);
        frame.settle(&empty, 1.0 / 60);
        LIBERAFX_CHECK(refused.empty() && empty.size() > 0);
        empty.clear();
        frame.clear();
        frame.addAttractor(1, large, wf::kLbIdentity, 0, false, 7, &refused);
        frame.settle(&empty, 1.0 / 60);
        LIBERAFX_CHECK(refused == std::vector<std::uint32_t>{7} && empty.size() == 0);
        frame.clear();
        frame.addAttractor(1, wind, wf::kLbIdentity, 0);
        frame.settle(&grid, 1.0 / 60);
    }
    auto s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, at);
    LIBERAFX_CHECK(grid.size() > 0 && s.count == 1 && s.force[0] > 3.5 && s.force[0] < 4.05); // the Field (2) plus the lingering push (~2)
    // The writer is gone: the push stays and fades with Linger (0.5 s).
    frame.clear();
    frame.settle(&grid, 1.0 / 60);
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, at);
    const auto first = s.force[0];
    LIBERAFX_CHECK(s.count == 0 && first > 1.5 && first < 2.05 && std::abs(s.force[1]) < 0.1);
    for (auto step = 0; step < 30; ++step)
    {
        frame.clear();
        frame.settle(&grid, 1.0 / 60);
    }
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, at);
    LIBERAFX_CHECK(s.force[0] > 0.3 && s.force[0] < first * 0.5); // half a second later: faded (e^-1) and spread out
    // Other tags do not feel it; readers see it in their binding (and the GPU block).
    LIBERAFX_CHECK(frame.query(wf::QueryMode::Any, wf::TagList{"Libera.Fire"}, wf::Combine::Add, at).force[0] == 0);
    auto definitions = std::vector<wf::Definition>{reader(wf::Kind::CollectFields, kWind)};
    const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
    const auto read = wf::sample(*view, 0, at);
    LIBERAFX_CHECK(std::abs(read.force[0] - s.force[0]) < 1e-5 && read.count == 0);
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*view, words);
    const auto *f = &words[wf::kLbPackHeaderWords];
    LIBERAFX_CHECK(f[20] != 0 && asFloat(words[f[20] + 3]) == 1 && words[f[20] + 4] >= 3);
    // Long after, it is gone.
    for (auto step = 0; step < 600; ++step)
    {
        frame.clear();
        frame.settle(&grid, 1.0 / 60);
    }
    LIBERAFX_CHECK(grid.size() == 0);
}
void primitives()
{
    // docs/design/field-kinds.md: Primitive Field capsule, shell, growth and delay.
    const double origin[3] = {0, 0, 0};
    auto frame = wf::Frame{};
    // Capsule: a segment along y (half length 3), reach 2. A point at (1, 2.5, 0) is 1 from the segment.
    auto capsule = publish();
    capsule.publishShape = wf::PublishShape::Capsule;
    capsule.extent = {0.5, 3, 0.5};
    frame.addAttractor(1, capsule, wf::kLbIdentity, 0);
    const double side[3] = {1, 2.5, 0}, above[3] = {0, 4.5, 0}, beyond[3] = {0, 5.5, 0};
    auto s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, side);
    LIBERAFX_CHECK(near(s.influence, 0.5) && near(s.force[0], -1.5) && near(s.force[1], 0) && near(s.nearest[1], 2.5));
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, above);
    LIBERAFX_CHECK(near(s.influence, 0.25) && near(s.force[1], -0.75)); // 1.5 above the segment's end
    LIBERAFX_CHECK(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, beyond).inside == 0);

    // Shell 1 inside reach 4: only distances 3..4 push, strongest at 3.5.
    auto shell = publish();
    shell.radius = 4;
    shell.shell = 1;
    frame.clear();
    frame.addAttractor(1, shell, wf::kLbIdentity, 0);
    const double inner[3] = {2, 0, 0}, band[3] = {3.5, 0, 0}, edge[3] = {3.25, 0, 0};
    LIBERAFX_CHECK(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, inner).count == 0);
    s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, band);
    LIBERAFX_CHECK(near(s.influence, 1) && near(s.force[0], -3));
    LIBERAFX_CHECK(near(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, edge).influence, 0.5));

    // Growth and delay: nothing before 0.5 s; then the reach grows from 2 at 4 m/s.
    auto blast = publish();
    blast.growth = 4;
    blast.delay = 0.5;
    LIBERAFX_CHECK(wf::timeScale(blast, 0.4) == 0 && wf::timeScale(blast, 0.5) == 1);
    LIBERAFX_CHECK(near(wf::reachAt(blast, 0.2), 2) && near(wf::reachAt(blast, 1.0), 4));
    frame.clear();
    frame.addAttractor(1, blast, wf::kLbIdentity, 0.4);
    LIBERAFX_CHECK(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, origin).count == 0);
    frame.addAttractor(1, blast, wf::kLbIdentity, 1.0);
    const double three[3] = {3, 0, 0};
    LIBERAFX_CHECK(near(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, three).influence, 0.25));
    // Shrinking to nothing: not published.
    auto implode = publish();
    implode.growth = -4;
    frame.clear();
    frame.addAttractor(1, implode, wf::kLbIdentity, 0.6);
    LIBERAFX_CHECK(frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, origin).count == 0);

    // GPU pack: the shell is word 19 of the attractor, the radius already grown.
    frame.clear();
    auto packed = shell;
    packed.growth = 1;
    frame.addAttractor(1, packed, wf::kLbIdentity, 1);
    auto definitions = std::vector<wf::Definition>{reader(wf::Kind::CollectFields, kWind)};
    definitions[0].excludeSelf = false;
    definitions[0].gpu = true;
    const auto *view = frame.bind(&frame, 2, definitions, wf::kLbIdentity);
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*view, words);
    const auto data = words[wf::kLbPackHeaderWords + 5];
    LIBERAFX_CHECK(near(asFloat(words[data + 3]), 5) && near(asFloat(words[data + 19]), 1));

    // A growing reach that is thicker than its shell by a last bit of a double: a shell for the CPU, and so for the GPU, where both
    // numbers are the same float. The other way round it is the whole reach on both. (A particle at the centre is pushed fully or hardly.)
    for (const auto thicker : {true, false})
    {
        packed.growth = 0;
        packed.shell = 1.5;
        packed.radius = std::nextafter(1.5, thicker ? 2.0 : 1.0);
        frame.clear();
        frame.addAttractor(1, packed, wf::kLbIdentity, 0);
        const double centre[3] = {0.02, 0, 0};
        LIBERAFX_CHECK((frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, centre).influence < 0.1) == thicker);
        wf::pack(*frame.bind(&frame, 2, definitions, wf::kLbIdentity), words);
        const auto at = words[wf::kLbPackHeaderWords + 5];
        LIBERAFX_CHECK(asFloat(words[at + 3]) == 1.5f && asFloat(words[at + 19]) == (thicker ? 1.5f : 0.0f));
    }
}

// #562: a particle born at a field's centre keeps its place in float, the field its own in double. A side of rounding is no direction.
void centres()
{
    for (const auto offset : {0.0, 0.1, 0.3, 7.7})
        for (const auto emitter : {0.0, 10.7, 1000.3, 5000.1})
        {
            auto world = wf::kLbIdentity;
            world[3] = emitter;
            const double born[3] = {static_cast<double>(static_cast<float>(offset)) + emitter, 0, 0}, beside[3] = {born[0] + 0.01, 0, 0};
            for (const auto mode : {wf::ForceMode::Attract, wf::ForceMode::Vortex})
            {
                auto field = publish();
                field.offset = {offset, 0, 0};
                field.forceMode = mode;
                field.direction = {0, 1, 0};
                auto frame = wf::Frame{};
                frame.addAttractor(1, field, world, 0);
                auto s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, born);
                LIBERAFX_CHECK(s.inside == 1 && near(s.influence, 1, 1e-6) && s.force[0] == 0 && s.force[2] == 0);
                s = frame.query(wf::QueryMode::Any, kWind, wf::Combine::Add, beside);
                LIBERAFX_CHECK(std::abs(mode == wf::ForceMode::Vortex ? s.force[2] : s.force[0]) > 2.9);
            }
        }
}

// docs/design/field-inputs.md: numbers that change during play.
void liveNumbers()
{
    const auto set = [](wf::Definition &field, wf::Number number, double value, double age) {
        wf::setNumber(field, number, 0, &value, age, age);
    };
    // A wired Field that never changes is the one with its numbers in the boxes, to the last bit.
    auto boxed = publish();
    boxed.timeShape = wf::TimeShape::Fade;
    boxed.duration = 0.7;
    boxed.delay = 0.1;
    boxed.growth = 0.3;
    auto wired = boxed;
    for (auto step = 0; step < 60; ++step)
    {
        const auto age = step * 0.0166;
        for (const auto &[number, value] : {std::pair{wf::Number::Delay, 0.1}, {wf::Number::Growth, 0.3}, {wf::Number::Duration, 0.7}})
            set(wired, number, value, age);
        wf::passTime(wired, age);
        LIBERAFX_CHECK(wf::timeScale(wired, age) == wf::timeScale(boxed, age) && wf::reachAt(wired, age) == wf::reachAt(boxed, age));
    }
    // Delay counts until the Field begins. One that gets shorter than the age begins at the step before, not in the past.
    auto field = publish();
    field.timeShape = wf::TimeShape::Burst;
    field.duration = 0.5;
    field.delay = 5;
    wf::passTime(field, 0);
    wf::passTime(field, 1);
    set(field, wf::Number::Delay, 0.5, 1.1);
    wf::passTime(field, 1.1);
    LIBERAFX_CHECK(field.play.begun && field.play.begin == 1 && wf::timeScale(field, 1.1) == 1);
    set(field, wf::Number::Delay, 9, 1.2);
    wf::passTime(field, 1.2);
    LIBERAFX_CHECK(wf::timeScale(field, 1.2) == 1);
    // Over stays over.
    wf::passTime(field, 1.6);
    set(field, wf::Number::Duration, 100, 1.7);
    wf::passTime(field, 1.7);
    LIBERAFX_CHECK(wf::timeScale(field, 1.7) == 0);
    // Time that goes back starts again.
    wf::passTime(field, 0);
    LIBERAFX_CHECK(!field.play.begun && !field.play.over);
    // Growth adds up, from the beginning on. The radius can change beside it.
    auto grows = publish();
    grows.radius = 2;
    grows.growth = 1;
    grows.delay = 1;
    wf::passTime(grows, 0);
    set(grows, wf::Number::Growth, 2, 0.5); // not begun: no metres yet
    wf::passTime(grows, 0.5);
    wf::passTime(grows, 2);
    LIBERAFX_CHECK(near(wf::reachAt(grows, 2), 4));
    set(grows, wf::Number::Growth, -1, 3);
    LIBERAFX_CHECK(near(wf::reachAt(grows, 3), 6));
    wf::passTime(grows, 3);
    LIBERAFX_CHECK(near(wf::reachAt(grows, 4), 5));
    set(grows, wf::Number::Radius, 3, 4);
    LIBERAFX_CHECK(near(wf::reachAt(grows, 4), 6));

    // A Noise flows on when its speed changes, for the CPU and in the words of the GPU; before that they are the numbers themselves.
    auto noise = std::vector<wf::Definition>(1);
    noise[0].kind = wf::Kind::Procedural;
    noise[0].speed = 0.5;
    auto frame = wf::Frame{};
    const auto moved = [&](double time) {
        auto words = std::vector<std::uint32_t>{};
        wf::pack(*frame.bind(&noise, 1, noise, wf::kLbIdentity, time), words);
        const auto *words0 = &words[wf::kLbPackHeaderWords];
        return std::pair{asFloat(words0[14]), asFloat(words0[17])};
    };
    LIBERAFX_CHECK((moved(2) == std::pair{0.5f, 2.0f}));
    set(noise[0], wf::Number::Speed, 0.5, 2);
    LIBERAFX_CHECK((moved(2) == std::pair{0.5f, 2.0f}));
    set(noise[0], wf::Number::Speed, 4, 2);
    LIBERAFX_CHECK((moved(2) == std::pair{1.0f, 1.0f}) && (moved(3) == std::pair{1.0f, 5.0f}));

    // Without its numbers, or without a reach, a Field gives nothing.
    auto radial = noise;
    radial[0].pattern = wf::Pattern::Radial;
    radial[0].radius = 2;
    const double at[3] = {0.5, 0, 0};
    LIBERAFX_CHECK(wf::sample(*frame.bind(&radial, 1, radial, wf::kLbIdentity, 0), 0, at).influence > 0);
    radial[0].waiting = true;
    LIBERAFX_CHECK(wf::sample(*frame.bind(&radial, 1, radial, wf::kLbIdentity, 0), 0, at).influence == 0);
    radial[0].waiting = false;
    radial[0].radius = 0;
    LIBERAFX_CHECK(wf::sample(*frame.bind(&radial, 1, radial, wf::kLbIdentity, 0), 0, at).influence == 0);

    // Wrong numbers become the nearest allowed ones.
    double value[3] = {std::nan(""), -4, 2e9};
    LIBERAFX_CHECK(!wf::allowNumber(wf::Number::ShapeSize, value) && value[0] == 0 && value[1] == 0 && value[2] == 1e6);
    value[0] = 2.6;
    LIBERAFX_CHECK(wf::allowNumber(wf::Number::Octaves, value) && value[0] == 3);
    // Three turns in degrees, as the converter writes them.
    auto sdf = wf::Definition{};
    sdf.kind = wf::Kind::Sdf;
    sdf.sdfShapes.resize(1);
    const double turns[3] = {90, 0, 90};
    wf::setNumber(sdf, wf::Number::ShapeRotation, 0, turns, 0, 0);
    LIBERAFX_CHECK(near(sdf.sdfShapes[0].rotation[0], 0.5) && near(sdf.sdfShapes[0].rotation[1], 0.5) &&
                   near(sdf.sdfShapes[0].rotation[2], 0.5) && near(sdf.sdfShapes[0].rotation[3], 0.5));
    LIBERAFX_CHECK(!wf::numberFits(publish(), wf::Number::Hover, 0) && wf::numberFits(publish(), wf::Number::Delay, 0) &&
                   !wf::numberFits(publish(), wf::Number::Delay, 1));
}

} // namespace

int main()
{
    liveNumbers();
    centres();
    primitives();
    timeShapes();
    pushes();
    combine();
    physics();
    externals();
    actorShapes();
    linger();
    return 0;
}
