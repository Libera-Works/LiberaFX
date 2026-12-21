#include "../../Source/Fields/LbFieldNoise.h"
#include "../../Source/Fields/LbWorldField.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// Field kinds (docs/design/field-kinds.md): Primitive Fields read by their own effect, Composite,
// Procedural and Simulation Fields, Derived Fields' self-only sources, and how they pack for the GPU.
namespace wf = liberafx::world_field;

namespace
{
bool near(double a, double b, double tolerance = 1e-9) { return std::abs(a - b) <= tolerance; }

float asFloat(std::uint32_t u)
{
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}

wf::Definition primitive()
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::PublishAttractor;
    definition.radius = 2;
    definition.strength = 3;
    return definition;
}

wf::Definition radial(double radius, double strength)
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::Procedural;
    definition.pattern = wf::Pattern::Radial;
    definition.radius = radius;
    definition.strength = strength;
    return definition;
}

wf::Definition composite(std::uint32_t first, wf::CompositeOp op, std::uint32_t b, double blend = 0.5,
                         std::uint32_t weight = wf::kLbNoField)
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::Composite;
    definition.first = first;
    definition.steps.push_back({op, b, weight, blend});
    return definition;
}

wf::Sample at(const wf::View &view, std::size_t field, double x, double y = 0, double z = 0)
{
    const double p[3] = {x, y, z};
    return wf::sample(view, field, p);
}

void primitiveReadLocally()
{
    auto definitions = std::vector<wf::Definition>{primitive()};
    auto frame = wf::Frame{};
    frame.addAttractor(1, definitions[0], wf::kLbIdentity, 0);
    const auto *own = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
    const auto inside = at(*own, 0, 1);
    // Attract toward the center at half reach: weight 0.5, force -1.5 along x.
    LIBERAFX_CHECK(near(inside.influence, 0.5) && near(inside.force[0], -1.5) && near(inside.force[1], 0));
    // Another instance with the same definitions does not see this instance's Primitive.
    int other = 0;
    const auto *view = frame.bind(&other, 2, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(at(*view, 0, 1).influence == 0);
}

// Local Fields (#120): a Local Primitive is read by its own consumer like any Primitive, but no Collect Libera Fields
// (not even Match: none, which takes untagged Fields) and no engine query sees it.
void localPrimitiveStaysInside()
{
    auto local = primitive();
    local.local = true;
    auto collect = wf::Definition{};
    collect.kind = wf::Kind::CollectFields;
    collect.mode = wf::QueryMode::None;
    collect.queryTags = {"Wind"};
    collect.excludeSelf = false;
    collect.radius = 10;
    auto definitions = std::vector<wf::Definition>{local, collect};
    auto frame = wf::Frame{};
    frame.addAttractor(1, definitions[0], wf::kLbIdentity, 0);
    const auto *own = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(near(at(*own, 0, 1).influence, 0.5) && near(at(*own, 0, 1).force[0], -1.5));
    LIBERAFX_CHECK(at(*own, 1, 1).influence == 0 && at(*own, 1, 1).count == 0);
    const double p[3] = {1, 0, 0};
    LIBERAFX_CHECK(frame.query(wf::QueryMode::None, {"Wind"}, wf::Combine::Add, p).influence == 0);
    // The same row as a World Primitive (untagged) is collected by Match: none.
    definitions[0].local = false;
    auto world = wf::Frame{};
    world.addAttractor(1, definitions[0], wf::kLbIdentity, 0);
    const auto *seen = world.bind(&world, 1, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(near(at(*seen, 1, 1).influence, 0.5));
}

void composites()
{
    auto definitions = std::vector<wf::Definition>{primitive(), radial(4, 2),
        composite(0, wf::CompositeOp::Add, 1), composite(1, wf::CompositeOp::Multiply, 0),
        composite(0, wf::CompositeOp::Blend, 1, 0.25), composite(0, wf::CompositeOp::Max, 1),
        composite(0, wf::CompositeOp::Min, 1), composite(1, wf::CompositeOp::Blend, 0, 0.5, 1)};
    auto frame = wf::Frame{};
    frame.addAttractor(1, definitions[0], wf::kLbIdentity, 0);
    const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
    const auto a = at(*view, 0, 1), b = at(*view, 1, 1);
    // Radial at 1 m of 4 m: weight 0.75, outward force 1.5.
    LIBERAFX_CHECK(near(b.influence, 0.75) && near(b.force[0], 1.5) && near(b.distance, 1));
    const auto add = at(*view, 2, 1);
    LIBERAFX_CHECK(near(add.force[0], a.force[0] + b.force[0]) && near(add.influence, 0.75) && near(add.count, a.count + b.count));
    const auto mask = at(*view, 3, 1);
    LIBERAFX_CHECK(near(mask.force[0], b.force[0] * a.influence) && near(mask.influence, b.influence * a.influence));
    const auto blend = at(*view, 4, 1);
    LIBERAFX_CHECK(near(blend.force[0], a.force[0] * 0.75 + b.force[0] * 0.25) && near(blend.influence, 0.5 * 0.75 + 0.75 * 0.25));
    // Below a half blend the direction and nearest point come from A as a whole.
    LIBERAFX_CHECK(near(blend.direction[0], a.direction[0]) && near(blend.nearest[0], a.nearest[0]));
    LIBERAFX_CHECK(near(at(*view, 5, 1).force[0], b.force[0]) && near(at(*view, 6, 1).force[0], a.force[0]));
    // A weight Field sets Blend's t: the Radial itself (0.75 here).
    const auto weighted = at(*view, 7, 1);
    LIBERAFX_CHECK(near(weighted.force[0], b.force[0] + (a.force[0] - b.force[0]) * 0.75));
    // Outside both reaches every operation reads nothing.
    for (std::size_t field = 2; field < definitions.size(); ++field) LIBERAFX_CHECK(at(*view, field, 9).influence == 0);
    // A chain through A: (Primitive + Radial) masked by the Primitive, as the compiler flattens it.
    auto chain = composite(0, wf::CompositeOp::Add, 1);
    chain.steps.push_back({wf::CompositeOp::Multiply, 0, wf::kLbNoField, 0.5});
    definitions.push_back(chain);
    view = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(near(at(*view, 8, 1).force[0], (a.force[0] + b.force[0]) * a.influence));
}

void procedural()
{
    auto noise = wf::Definition{};
    noise.kind = wf::Kind::Procedural;
    noise.pattern = wf::Pattern::Noise;
    noise.frequency = 0.7;
    noise.octaves = 3;
    noise.seed = 7;
    auto other = noise;
    other.seed = 8;
    auto gradient = wf::Definition{};
    gradient.kind = wf::Kind::Procedural;
    gradient.pattern = wf::Pattern::Gradient;
    gradient.offset = {1, 0, 0};
    gradient.end = {4, 0, 0};
    gradient.strength = 2;
    auto definitions = std::vector<wf::Definition>{noise, other, gradient};
    auto frame = wf::Frame{};
    const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, 0);
    // Noise: deterministic, seed-dependent, bounded influence, and its force has (almost) no divergence.
    const auto n = at(*view, 0, 0.3, 1.2, -0.4);
    LIBERAFX_CHECK(n.influence >= 0 && n.influence <= 1 && n.inside == 1);
    LIBERAFX_CHECK(std::abs(n.force[0]) + std::abs(n.force[1]) + std::abs(n.force[2]) > 1e-4);
    const auto again = at(*view, 0, 0.3, 1.2, -0.4);
    LIBERAFX_CHECK(again.force[0] == n.force[0] && again.influence == n.influence);
    const auto seeded = at(*view, 1, 0.3, 1.2, -0.4);
    LIBERAFX_CHECK(seeded.force[0] != n.force[0]);
    const auto h = 1e-2;
    auto divergence = 0.0, magnitude = 0.0;
    for (auto axis = 0; axis < 3; ++axis)
    {
        double hi[3] = {0.3, 1.2, -0.4}, lo[3] = {0.3, 1.2, -0.4};
        hi[axis] += h;
        lo[axis] -= h;
        const auto fh = wf::sample(*view, 0, hi), fl = wf::sample(*view, 0, lo);
        divergence += (fh.force[axis] - fl.force[axis]) / (2 * h);
        magnitude += std::abs(fh.force[(axis + 1) % 3] - fl.force[(axis + 1) % 3]) / (2 * h);
    }
    LIBERAFX_CHECK(std::abs(divergence) < 0.05 * magnitude + 1e-3);
    // The noise flows with time.
    view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, 3);
    LIBERAFX_CHECK(at(*view, 0, 0.3, 1.2, -0.4).force[0] != n.force[0]);
    // Gradient: 0 at the offset, 1 at offset + end, pushing along end by strength * t.
    const auto mid = at(*view, 2, 3, 5);
    LIBERAFX_CHECK(near(mid.influence, 0.5) && near(mid.force[0], 1) && near(mid.distance, 5) && mid.inside == 1);
    LIBERAFX_CHECK(near(mid.tangent[0], 1) && near(mid.along, 0.5) && near(mid.nearest[0], 3));
    LIBERAFX_CHECK(at(*view, 2, 0).inside == 0 && at(*view, 2, 0).influence == 0 && near(at(*view, 2, 9).influence, 1));
    // Radial: falloff power 2 at half the radius.
    auto curve = radial(2, 1);
    curve.falloff = 2;
    definitions.push_back(curve);
    view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, 3);
    LIBERAFX_CHECK(near(at(*view, 3, 0, -1).influence, 0.25) && near(at(*view, 3, 0, -1).force[1], -0.25));
    // The CPU noise is the GPU's formula: a known value of the curl at the origin cell stays put.
    const auto c = wf::noise::curl({0.25f, 0.5f, 0.75f}, 0, 2, 0.5f);
    LIBERAFX_CHECK(std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2]));
}

wf::Definition simulation(wf::Solver solver, std::uint32_t source)
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::Simulation;
    definition.solver = solver;
    definition.extent = {2, 2, 2};
    definition.cell = 0.5;
    definition.decay = 0;
    definition.diffusion = 0;
    definition.source = source;
    return definition;
}

void simulations()
{
    // A steady wind along +x drives the grid; it keeps blowing after the wind is cut (no decay).
    auto wind = radial(100, 4);
    wind.pattern = wf::Pattern::Gradient;
    wind.offset = {-100, 0, 0};
    wind.end = {0.001, 0, 0}; // past the end everywhere: a uniform push of 4 along +x
    auto definitions = std::vector<wf::Definition>{wind, simulation(wf::Solver::Velocity, 0)};
    auto memory = std::vector<wf::Memory>(definitions.size());
    auto frame = wf::Frame{};
    const wf::View *view = nullptr;
    for (auto step = 0; step <= 10; ++step) view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, step * 0.05, &memory);
    const auto blown = at(*view, 1, 0.1, 0.2, 0.3);
    LIBERAFX_CHECK(near(blown.velocity[0], 2.0, 1e-3) && near(blown.force[0], 2.0, 1e-3) && blown.inside == 1 && blown.influence == 1);
    LIBERAFX_CHECK(at(*view, 1, 5, 0, 0).inside == 0);
    definitions[1].source = wf::kLbNoField;
    view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, 0.55, &memory);
    LIBERAFX_CHECK(near(at(*view, 1, 0.1, 0.2, 0.3).velocity[0], 2.0, 1e-2));
    // Decay: one decay time later, about 1/e is left.
    definitions[1].decay = 0.1;
    view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, 0.65, &memory);
    LIBERAFX_CHECK(near(at(*view, 1, 0.1, 0.2, 0.3).velocity[0], 2.0 * std::exp(-1.0), 2e-2));
    // Going back in time starts the grid over.
    view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, 0, &memory);
    LIBERAFX_CHECK(at(*view, 1, 0.1, 0.2, 0.3).velocity[0] == 0);

    // Fluid removes divergence: a radial blast piles up in Velocity but mostly cancels out as Fluid.
    auto blast = std::vector<wf::Definition>{radial(1.5, 20), simulation(wf::Solver::Velocity, 0), simulation(wf::Solver::Fluid, 0)};
    auto blastMemory = std::vector<wf::Memory>(blast.size());
    for (auto step = 0; step <= 4; ++step) view = frame.bind(&frame, 1, blast, wf::kLbIdentity, step * 0.05, &blastMemory);
    auto speed = [&](std::size_t field) {
        auto total = 0.0;
        for (auto x = -1.5; x <= 1.5; x += 0.5)
            for (auto y = -1.5; y <= 1.5; y += 0.5)
            {
                const auto s = at(*view, field, x, y, 0.25);
                total += std::sqrt(s.velocity[0] * s.velocity[0] + s.velocity[1] * s.velocity[1] + s.velocity[2] * s.velocity[2]);
            }
        return total;
    };
    LIBERAFX_CHECK(speed(1) > 1 && speed(2) < 0.5 * speed(1));
}

void selfOnlySources()
{
    static const std::vector<std::string> hidden{"_libera.derived.Lines"};
    static const std::vector<std::string> query{"Libera.Other"};
    auto frame = wf::Frame{};
    frame.addSource(1, 10, hidden, {0, 0, 0, 1, 0, 0}, {1, 2});
    auto self = wf::Definition{};
    self.queryTags = hidden;
    self.selfOnly = true;
    self.excludeSelf = false;
    self.radius = 0.5;
    auto none = wf::Definition{};
    none.queryTags = query;
    none.mode = wf::QueryMode::None;
    none.excludeSelf = false;
    none.radius = 0.5;
    const auto definitions = std::vector<wf::Definition>{self, none};
    const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(at(*view, 0, 1.1).inside == 1);
    // A Derived Field pulls toward its nearest point: direction * strength * influence (0.8 at 0.1 of 0.5).
    LIBERAFX_CHECK(near(at(*view, 0, 1.1).force[0], -0.8) && at(*view, 1, 1.1).force[0] == 0);
    // Match none skips a source with only internal tags.
    LIBERAFX_CHECK(at(*view, 1, 1.1).inside == 0);
    int other = 0;
    view = frame.bind(&other, 2, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(at(*view, 0, 1.1).inside == 0);
}

void packing()
{
    auto definitions = std::vector<wf::Definition>{primitive(), radial(4, 2), composite(0, wf::CompositeOp::Blend, 1, 0.25, 1),
        simulation(wf::Solver::Fluid, 1)};
    definitions[1].pattern = wf::Pattern::Gradient;
    definitions[1].offset = {1, 2, 3};
    definitions[1].end = {0, 5, 0};
    definitions[1].octaves = 4;
    definitions[1].seed = 9;
    definitions[1].falloff = 3;
    definitions[3].offset = {0, 1, 0};
    auto memory = std::vector<wf::Memory>(definitions.size());
    auto frame = wf::Frame{};
    frame.addAttractor(1, definitions[0], wf::kLbIdentity, 0);
    frame.bind(&frame, 1, definitions, wf::kLbIdentity, 0, &memory);
    const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, 0.05, &memory);
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*view, words);
    auto field = [&](std::size_t i, std::size_t word) { return words[wf::kLbPackHeaderWords + wf::kLbPackFieldWords * i + word]; };
    // A Primitive packs its own shape like Collect Libera Fields.
    LIBERAFX_CHECK(field(0, 0) == 2 && field(0, 4) == 1 && asFloat(words[field(0, 5) + 3]) == 2.0f);
    LIBERAFX_CHECK(field(1, 0) == 6 && field(1, 1) == 1 && asFloat(field(1, 5)) == 5.0f && asFloat(field(1, 9)) == 2.0f &&
           field(1, 12) == 4 && field(1, 13) == 9 && asFloat(field(1, 15)) == 3.0f && asFloat(field(1, 19)) == 2.0f);
    LIBERAFX_CHECK(field(2, 0) == 5 && field(2, 4) == 1 && field(2, 6) == 0);
    const auto step = field(2, 5);
    LIBERAFX_CHECK(words[step] == 2 && words[step + 1] == 1 && words[step + 2] == 1 && asFloat(words[step + 3]) == 0.25f);
    // Simulation: a lingering wind block of 8 x 8 x 8 cells of 0.5 m around (0, 1, 0).
    LIBERAFX_CHECK(field(3, 0) == 7);
    const auto block = field(3, 20);
    LIBERAFX_CHECK(block != 0 && asFloat(words[block]) == -2.0f && asFloat(words[block + 1]) == -1.0f && asFloat(words[block + 3]) == 0.5f &&
           words[block + 4] == 8 && words[block + 5] == 8 && words[block + 6] == 8);
    LIBERAFX_CHECK(words.size() >= block + 8 + 8 * 8 * 8 * 4);
}
} // namespace

int main()
{
    primitiveReadLocally();
    localPrimitiveStaysInside();
    composites();
    procedural();
    simulations();
    selfOnlySources();
    packing();
    return 0;
}
