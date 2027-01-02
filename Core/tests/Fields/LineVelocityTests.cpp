#include "../../Source/Fields/LbWorldField.h"
#include "../../Source/Topology/LbLineVelocity.h"
#include "../CountingAllocator.h"
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"

#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// Line Velocity Field (#350, docs/design/line-velocity-field.md): the velocity of a topology's points (measured, a jump left
// out, kept by a Trail), the Field that reads it, and that lines nobody asks for it pay nothing.
namespace wf = liberafx::world_field;
using liberafx::CpuParticleSnapshot;
using liberafx::topology::LineVelocity;

namespace
{
bool near(double a, double b, double tolerance = 1e-5) { return std::abs(a - b) <= tolerance; }

CpuParticleSnapshot point(std::uint64_t id, double x, double y = 0)
{
    auto result = CpuParticleSnapshot{};
    result.id = id;
    result.position[0] = static_cast<float>(x);
    result.position[1] = static_cast<float>(y);
    return result;
}

double measured(LineVelocity &lines, double time, double x)
{
    const auto p = point(1, x);
    lines.update(time, &p, 1);
    return lines.values()[0];
}

void measures()
{
    auto lines = LineVelocity{};
    // Two points in another order each time; each is found by its id.
    const CpuParticleSnapshot first[] = {point(7, 0), point(3, 10)};
    lines.update(0, first, 2);
    LIBERAFX_CHECK(lines.born().size() == 2 && lines.values()[0] == 0);
    const CpuParticleSnapshot second[] = {point(3, 10, .1), point(7, .2)};
    lines.update(.1, second, 2);
    LIBERAFX_CHECK(lines.born().empty() && near(lines.values()[1], 1) && near(lines.values()[4], 2) && lines.values()[0] == 0);
    // A new point takes the velocity it is given; the next step measures it.
    const CpuParticleSnapshot third[] = {point(3, 10, .2), point(9, 5)};
    lines.update(.2, third, 2);
    LIBERAFX_CHECK(lines.born().size() == 1 && lines.born()[0] == 1);
    const double given[3] = {0, 4, 0};
    lines.setBorn(0, given);
    LIBERAFX_CHECK(lines.values()[5] == 4 && near(lines.values()[1], 1));
    const CpuParticleSnapshot fourth[] = {point(9, 5, .3)};
    lines.update(.3, fourth, 1);
    LIBERAFX_CHECK(near(lines.values()[1], 3));
    // Going back in time starts again.
    lines.update(.1, fourth, 1);
    LIBERAFX_CHECK(lines.born().size() == 1 && lines.values()[1] == 0);
}

void jumps()
{
    auto lines = LineVelocity{};
    measured(lines, 0, 0);
    LIBERAFX_CHECK(near(measured(lines, .01, .02), 2));
    // A teleport keeps the velocity from before it, and the step after it counts again.
    LIBERAFX_CHECK(near(measured(lines, .02, 500), 2));
    LIBERAFX_CHECK(near(measured(lines, .03, 500.03), 3, 5e-3));
    // A step of length 0 (a pause), also when the point was moved in it.
    LIBERAFX_CHECK(near(measured(lines, .03, 500.03), 3, 5e-3) && near(measured(lines, .03, 0), 3, 5e-3));
    LIBERAFX_CHECK(near(measured(lines, .04, .03), 3, 5e-3));
    // The first step after a long pause: moved while nothing was built, then a short step.
    LIBERAFX_CHECK(near(measured(lines, .05, 80), 3, 5e-3));
    // At rest, jumping: no velocity at all.
    auto still = LineVelocity{};
    measured(still, 0, 1);
    measured(still, .01, 1);
    LIBERAFX_CHECK(measured(still, .02, 100) == 0 && measured(still, .03, 100) == 0);
    // From rest to a steady speed: one step late, then right.
    LIBERAFX_CHECK(measured(still, .04, 100.05) == 0 && near(measured(still, .05, 100.1), 5, 5e-3));
}

struct Trail final
{
    LiberaRibbonTopologyHandle handle = nullptr;
    LineVelocity lines;
    explicit Trail(double minDistance = 0, double maxLength = 0)
    {
        auto desc = LiberaRibbonTopologyDesc{};
        desc.rule = LIBERA_RIBBON_TOPOLOGY_TRAIL;
        desc.maxParticles = 8;
        desc.trailPoints = 32;
        desc.maxAge = 10;
        desc.minDistance = minDistance;
        desc.maxLength = maxLength;
        desc.tailWidth = desc.tailAlpha = 1;
        desc.subdivisions = 1;
        LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &handle) == LIBERA_OK);
    }
    Trail(const Trail &) = delete;
    Trail &operator=(const Trail &) = delete;
    ~Trail() { libera_ribbon_topology_destroy(handle); }
    // x and velocity of every point of the strip, tail first.
    std::vector<std::pair<double, double>> step(double time, double x)
    {
        const auto p = point(1, x);
        lines.update(time, &p, 1);
        LIBERAFX_CHECK(libera_ribbon_topology_set_values(handle, lines.values().data(), 1, LineVelocity::kStride) == LIBERA_OK);
        LIBERAFX_CHECK(libera_ribbon_topology_update(handle, time, reinterpret_cast<const LiberaCpuParticleSnapshot *>(&p), 1) == LIBERA_OK);
        const LiberaRibbonPoint *points = nullptr;
        const std::uint32_t *starts = nullptr;
        std::uint32_t count = 0, strips = 0, floats = 0;
        LIBERAFX_CHECK(libera_ribbon_topology_strips(handle, &points, &count, &starts, &strips) == LIBERA_OK);
        auto values = std::vector<float>(count * LineVelocity::kStride);
        LIBERAFX_CHECK(libera_ribbon_topology_point_values(handle, values.data(), static_cast<std::uint32_t>(values.size()), &floats) == LIBERA_OK);
        LIBERAFX_CHECK(floats == values.size());
        auto result = std::vector<std::pair<double, double>>{};
        for (auto i = 0u; i < count; ++i) result.emplace_back(points[i].x, values[i * LineVelocity::kStride]);
        return result;
    }
};

void trailKeeps()
{
    // 1 m/s, then 3 m/s, then the head stands still: every point keeps the speed the head laid it with.
    auto trail = Trail{};
    trail.step(0, 0);
    trail.step(1, 1);
    trail.step(2, 2);
    trail.step(3, 5);
    auto line = trail.step(4, 8);
    LIBERAFX_CHECK(line.size() == 5 && near(line[1].second, 1) && near(line[2].second, 1) && near(line[3].second, 3) && near(line[4].second, 3));
    line = trail.step(5, 8);
    LIBERAFX_CHECK(near(line[1].second, 1) && near(line[2].second, 1) && near(line[3].second, 3) && near(line[4].second, 3) && line.back().second == 0);
    // Min Distance: the head that has not laid a point yet shows its speed now.
    auto spaced = Trail{.5};
    spaced.step(0, 0);
    spaced.step(1, 1);
    line = spaced.step(2, 1.25);
    LIBERAFX_CHECK(line.size() == 3 && near(line[1].second, 1) && near(line[2].second, .25));
    // Max Length cuts between two points: the velocity there lies between theirs.
    auto cut = Trail{0, 2.5};
    cut.step(0, 0);
    cut.step(1, 1);
    line = cut.step(2, 4);
    LIBERAFX_CHECK(near(line[0].first, 1.5) && near(line[0].second, 1 + 2 * .5 / 3));
}

float asFloat(std::uint32_t u)
{
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}

const wf::TagList kTags{"_libera.derived.d0"};

wf::Definition ribbon(bool velocity)
{
    auto definition = wf::Definition{};
    definition.queryTags = kTags;
    definition.selfOnly = true;
    definition.excludeSelf = false;
    definition.radius = 1;
    definition.shape = wf::Shape::Ribbon;
    definition.lineVelocity = velocity;
    definition.strength = velocity ? 2 : 1;
    return definition;
}

void fields()
{
    auto frame = wf::Frame{};
    // Two lines: x 0..2 at y 0 (velocity y 1 -> 3) and y 5 (velocity z 7).
    auto &source = frame.beginSource(1, 10, kTags);
    source.points = {0, 0, 0, 2, 0, 0, 0, 5, 0, 2, 5, 0};
    source.ids = {1, 2, 4, 5};
    source.velocities = {0, 1, 0, 0, 3, 0, 0, 0, 7, 0, 0, 7};
    auto masked = wf::Definition{};
    masked.kind = wf::Kind::Composite;
    masked.first = 0;
    masked.steps.push_back({wf::CompositeOp::Multiply, 1, wf::kLbNoField, .5});
    const auto definitions = std::vector<wf::Definition>{ribbon(true), ribbon(false), masked};
    // The consumer is turned a quarter around Z: its x is the world's y.
    const auto turned = wf::Matrix{0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto *view = frame.bind(&frame, 1, definitions, turned);
    const double at[3] = {.25, -.5, 0}; // world (.5, .25, 0)
    const auto own = wf::sample(*view, 0, at);
    LIBERAFX_CHECK(own.inside == 1 && near(own.velocity[0], 1.5) && near(own.velocity[1], 0) && near(own.force[0], 3) && near(own.influence, .75));
    LIBERAFX_CHECK(near(wf::sample(*view, 0, at, wf::NeedVelocity).velocity[0], 1.5) && near(wf::sample(*view, 0, at, wf::NeedForce).force[0], 3));
    const auto derived = wf::sample(*view, 1, at);
    LIBERAFX_CHECK(derived.velocity[0] == 0 && near(derived.force[0], -.75));
    LIBERAFX_CHECK(near(wf::sample(*view, 2, at).velocity[0], 1.5 * .75));
    const double upper[3] = {5, -1, 0}, away[3] = {3, 0, 0};
    LIBERAFX_CHECK(near(wf::sample(*view, 0, upper).velocity[2], 7) && wf::sample(*view, 0, away).velocity[0] == 0 && wf::sample(*view, 0, away).inside == 0);

    auto words = std::vector<std::uint32_t>{};
    wf::pack(*view, words);
    const auto field = [&](std::size_t i, std::size_t word) { return words[wf::kLbPackHeaderWords + wf::kLbPackFieldWords * i + word]; };
    LIBERAFX_CHECK((field(0, 2) & 12u) == 8u && field(0, 4) == 2 && (field(1, 2) & 12u) == 4u && field(1, 23) == 0);
    const auto ends = field(0, 23);
    LIBERAFX_CHECK(asFloat(words[ends + 1]) == 1 && asFloat(words[ends + 5]) == 3 && asFloat(words[ends + 10]) == 7 && asFloat(words[ends + 14]) == 7);
}

// #559: too many segments in reach of one place. A fan of lines through one point: every segment is in one cell.
void crowded()
{
    for (const auto segments : {4095u, 4096u, 4097u})
    {
        const auto tags = wf::TagList{"trails"}; // the source points to it
        auto frame = wf::Frame{};
        auto &source = frame.beginSource(1, 10, tags);
        for (auto i = 0u; i <= segments; ++i)
        {
            source.points.insert(source.points.end(), {i % 2 * .5, i * 1e-5, 0});
            source.ids.push_back(i + 1);
        }
        auto definition = ribbon(false);
        definition.selfOnly = false;
        definition.queryTags = tags;
        definition.radius = 2;
        definition.maxSources = 5000;
        const auto *view = frame.bind(&frame, 1, {definition}, wf::kLbIdentity);
        const double at[3] = {.25, 0, 0};
        const auto over = segments > wf::kLbMostSegmentsInReach;
        LIBERAFX_CHECK(wf::sample(*view, 0, at).overBudget == over && (wf::sample(*view, 0, at).inside == 0) == over);
        const auto told = wf::crowdedSegments((*view->bindings)[0]);
        LIBERAFX_CHECK(told == (over ? segments : 0u));
        const auto text = wf::crowdedText(definition, 4097);
        LIBERAFX_CHECK(text.find("the tag trails and Radius 2 has 4097") != std::string::npos && text.find("at most 4096") != std::string::npos);
        LIBERAFX_CHECK(wf::crowdedText(ribbon(false), 4097).find("_libera") == std::string::npos);
    }
}

// #559: what the Fields leave out of two sources of 3 and 4 points, with a maximum of 5, 6 and 7, and what the author reads.
void leftOut()
{
    const auto tags = wf::TagList{"trails"};
    auto frame = wf::Frame{};
    bool collected[2]{};
    for (auto index = 0u; index < 2; ++index)
    {
        auto &source = frame.beginSource(1, 10 + index, tags, &collected[index]);
        for (auto i = 0u; i < 3 + index; ++i)
        {
            source.points.insert(source.points.end(), {double(i), double(index), 0});
            source.ids.push_back(i + 1);
        }
        source.colors.assign(source.ids.size(), 0);
    }
    auto definitions = std::vector<wf::Definition>{};
    for (const auto shape : {wf::Shape::Ribbon, wf::Shape::Points})
        for (const auto most : {2u, 5u, 6u, 7u})
        {
            auto definition = ribbon(false);
            definition.selfOnly = false;
            definition.queryTags = tags;
            definition.shape = shape;
            definition.maxSources = most;
            definitions.push_back(definition);
        }
    const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
    for (auto index = std::size_t{0}; index < definitions.size(); ++index)
    {
        const auto &binding = (*view->bindings)[index];
        LIBERAFX_CHECK(binding.leftOut == 7 - definitions[index].maxSources && binding.truncated == (binding.leftOut != 0));
    }
    // A source that a Points Field did not come to is not marked by the count.
    collected[0] = collected[1] = false;
    frame.bind(&frame, 1, {definitions[4]}, wf::kLbIdentity);
    LIBERAFX_CHECK(collected[0] && !collected[1]);
    const auto text = wf::leftOutText(definitions[1], 2);
    LIBERAFX_CHECK(text.find("the tag trails and Radius 1 takes at most 5 points, and left 2 out") != std::string::npos &&
        text.find("Raise Max particles") != std::string::npos);
    const auto derived = wf::leftOutText(ribbon(false), 24);
    LIBERAFX_CHECK(derived.find("_libera") == std::string::npos && derived.find("with Radius 1 takes at most 4096 points") != std::string::npos &&
        derived.find("Trail") != std::string::npos);
}

// Lines without a reader of their velocity: what one more frame of the Field allocates, and what the Field holds.
struct Cost final
{
    std::uint64_t allocations = 0;
    std::int64_t bytes = 0; // held since before the first frame
    std::size_t words = 0, held = 0;
};

Cost cost(bool velocity)
{
    namespace counting = liberafx::counting_allocator;
    const auto definitions = std::vector<wf::Definition>{ribbon(velocity)};
    const auto bytes = counting::liveBytes();
    auto frame = wf::Frame{};
    auto result = Cost{};
    auto words = std::vector<std::uint32_t>{};
    for (auto round = 0; round < 3; ++round)
    {
        frame.clear();
        const auto allocations = counting::allocations();
        auto &source = frame.beginSource(1, 10, kTags);
        for (auto i = 0; i < 256; ++i)
        {
            source.points.insert(source.points.end(), {i * .1, 0, 0});
            source.ids.push_back(static_cast<std::uint64_t>(i) + 1);
            if (velocity) source.velocities.insert(source.velocities.end(), {1, 0, 0});
        }
        const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
        wf::pack(*view, words);
        result = {counting::allocations() - allocations, counting::liveBytes() - bytes, words.size(),
                  source.velocities.capacity() + (*view->bindings)[0].lineVelocities.capacity()};
    }
    return result;
}

void costsNothing()
{
    const auto derived = cost(false), asked = cost(true);
    std::printf("256 line points a frame: Derived Field %llu allocations, %lld bytes held, %zu words packed, %zu velocities held; "
                "Line Velocity Field %llu, %lld, %zu, %zu\n",
                static_cast<unsigned long long>(derived.allocations), static_cast<long long>(derived.bytes), derived.words, derived.held,
                static_cast<unsigned long long>(asked.allocations), static_cast<long long>(asked.bytes), asked.words, asked.held);
    // #388: the third frame is written in the memory of the ones before it. 255 segments of 8 words more for the one that asks;
    // no velocity held for the other.
    LIBERAFX_CHECK(derived.allocations == 0 && asked.allocations == 0);
    LIBERAFX_CHECK(derived.held == 0 && asked.words == derived.words + 255 * 8 && asked.bytes > derived.bytes);
}
} // namespace

int main()
{
    measures();
    jumps();
    trailKeeps();
    fields();
    crowded();
    leftOut();
    costsNothing();
    return 0;
}
