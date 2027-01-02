// #292: the sped-up World Field and noise bodies give exactly the bits of the bodies they replaced
// (WorldFieldReference.h), for every Field shape, for a reader of everything and for a reader of one part, and for
// positions on ties, cell borders and outside the reach. With --time it prints nanoseconds a sample instead.
#include "../TestCheck.h"
#include "../Fields/WorldFieldReference.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace wf = liberafx::world_field;
namespace ref = liberafx::world_field_reference;

namespace liberafx::node_body_tests
{
struct Random final
{
    std::uint32_t state = 292;
    std::uint32_t next() { return state = wf::noise::hash(state + 0x9e3779b9u); }
    double range(double low, double high) { return low + (high - low) * (next() / 4294967296.0); }
    double signedUnit() { return range(-1, 1); }
    // Often a multiple of 0.25, so positions meet cell borders, lattice points and each other exactly.
    double coordinate(double reach) { return next() % 3 == 0 ? std::floor(range(-reach, reach) * 4) * 0.25 : range(-reach, reach); }
};

template <typename Value> bool sameBits(const Value &a, const Value &b) { return std::memcmp(&a, &b, sizeof(Value)) == 0; }

void compareNoise()
{
    auto random = Random{};
    for (auto i = 0; i < 40000; ++i)
    {
        const double reaches[4] = {4, 300, 4000, 2e6};
        const auto reach = reaches[i % 4];
        const wf::noise::Float3 p{static_cast<float>(random.coordinate(reach)), static_cast<float>(random.coordinate(reach)),
                                  static_cast<float>(random.coordinate(reach))};
        const auto octaves = static_cast<std::int32_t>(random.next() % 10);
        const auto gain = i % 5 == 0 ? 1.0f : i % 5 == 1 ? 0.0f : static_cast<float>(random.range(-0.05, 1.05));
        const auto seed = random.next(), other = random.next();
        namespace now = wf::noise;
        LIBERAFX_CHECK(sameBits(now::gradientDerivative(p, seed), ref::noise::gradientDerivative(p, seed)));
        LIBERAFX_CHECK(sameBits(now::fbmDerivative(p, seed, octaves, gain), ref::noise::fbmDerivative(p, seed, octaves, gain)));
        LIBERAFX_CHECK(sameBits(now::gradient(p, seed), ref::noise::gradient(p, seed)));
        LIBERAFX_CHECK(sameBits(now::fbm(p, seed, octaves, gain), ref::noise::fbm(p, seed, octaves, gain)));
        LIBERAFX_CHECK(sameBits(now::turbulence(p, seed, octaves, gain), ref::noise::turbulence(p, seed, octaves, gain)));
        const auto curl = ref::noise::curl(p, seed, octaves, gain);
        LIBERAFX_CHECK(sameBits(now::curl(p, seed, octaves, gain), curl));
        auto value = -2.0f;
        LIBERAFX_CHECK(sameBits(now::curl(p, seed, octaves, gain, other, &value), curl));
        LIBERAFX_CHECK(sameBits(value, ref::noise::fbm(p, other, octaves, gain)));
    }
}

// Asks for one part at a time, for everything and for any parts together (#523), and compares them with the former body's.
void compareSample(const wf::View &view, std::size_t field, const double p[3], std::uint32_t together)
{
    const auto expected = ref::sample(view, field, p);
    for (auto bit = 0; bit <= 14; ++bit)
    {
        const auto needs = bit == 14 ? together & wf::NeedAll : bit == 13 ? static_cast<std::uint32_t>(wf::NeedAll) : 1u << bit;
        const auto actual = wf::sample(view, field, p, needs);
        LIBERAFX_CHECK(actual.overBudget == expected.overBudget);
        const auto part = [&](std::uint32_t need, const auto &a, const auto &b) {
            if ((needs & need) == 0 || sameBits(a, b)) return;
            std::fprintf(stderr, "field %zu kind %d needs %u part %u at (%.17g, %.17g, %.17g)\n", field,
                         static_cast<int>((*view.bindings)[field].kind), needs, need, p[0], p[1], p[2]);
            LIBERAFX_CHECK(false);
        };
        part(wf::NeedInfluence, actual.influence, expected.influence);
        part(wf::NeedInside, actual.inside, expected.inside);
        part(wf::NeedDistance, actual.distance, expected.distance);
        part(wf::NeedCount, actual.count, expected.count);
        part(wf::NeedDirection, actual.direction, expected.direction);
        part(wf::NeedNearest, actual.nearest, expected.nearest);
        part(wf::NeedForce, actual.force, expected.force);
        part(wf::NeedAlong, actual.along, expected.along);
        part(wf::NeedTangent, actual.tangent, expected.tangent);
        part(wf::NeedCapture, actual.captured, expected.captured);
        part(wf::NeedCapture, actual.sinceCaptured, expected.sinceCaptured);
        part(wf::NeedCapture, actual.captureOrder, expected.captureOrder);
        part(wf::NeedVelocity, actual.velocity, expected.velocity);
        part(wf::NeedColor, actual.color, expected.color);
        part(wf::NeedChannels, actual.channels, expected.channels);
    }
}

struct Scene final
{
    std::vector<std::string> names;
    std::vector<wf::Definition> definitions;
    wf::TagList tags{"a"};
    std::vector<wf::Memory> memory;
    wf::Frame frame;
    const wf::View *view = nullptr;

    std::uint32_t add(std::string name, wf::Definition definition)
    {
        names.push_back(std::move(name));
        definitions.push_back(std::move(definition));
        return static_cast<std::uint32_t>(definitions.size() - 1);
    }
};

wf::SdfShape randomShape(Random &random, bool plain)
{
    auto shape = wf::SdfShape{};
    shape.op = static_cast<wf::SdfOp>(random.next() % 6);
    shape.primitive = static_cast<wf::SdfPrimitive>(random.next() % 5);
    shape.smooth = random.next() % 4 == 0 ? 0 : random.range(0.01, 0.6);
    for (auto &c : shape.center) c = random.coordinate(1.5);
    for (auto &s : shape.size) s = random.range(0.1, 1.2);
    if (plain) return shape;
    double q[4], length = 0;
    for (auto &v : q) v = random.signedUnit(), length += v * v;
    for (auto k = 0; k < 4; ++k) shape.rotation[static_cast<std::size_t>(k)] = q[k] / std::sqrt(length);
    return shape;
}

// Every Field kind whose sampling changed, then Composites of them.
void build(Scene &scene, Random &random, const wf::Matrix &world, bool single, bool dense)
{
    for (auto pattern = 0; pattern < 3; ++pattern)
        for (auto octaves = 1u; octaves <= (pattern == 0 && !single ? 4u : 1u); ++octaves)
        {
            auto d = wf::Definition{};
            d.kind = wf::Kind::Procedural;
            d.pattern = static_cast<wf::Pattern>(pattern);
            d.octaves = single ? 2 : octaves;
            d.seed = random.next();
            d.radius = 1.5;
            d.strength = random.range(-3, 3);
            d.falloff = octaves == 1 ? 1 : 1.7;
            d.offset = {random.signedUnit(), random.signedUnit(), random.signedUnit()};
            const char *names[3] = {"noise", "gradient", "radial"};
            scene.add(names[pattern], d);
        }
    for (auto i = 0; i < (single ? 1 : 12); ++i)
    {
        auto d = wf::Definition{};
        d.kind = wf::Kind::Sdf;
        d.radius = i % 3 == 0 ? 0.25 : 1.5;
        d.strength = random.range(-3, 3);
        d.sdfForce = static_cast<wf::SdfForce>(i % 4);
        d.hover = 0.1;
        for (auto n = 0; n < (single ? 3 : 1 + i % 5); ++n) d.sdfShapes.push_back(randomShape(random, i % 2 == 0));
        scene.add("sdf shapes", d);
    }
    {
        auto grid = std::make_shared<bake::Data>();
        grid->header.kind = bake::Kind::Sdf;
        grid->header.channels = 1;
        grid->header.dims = {8, 9, 10};
        grid->header.boxMin = {-1, -1, -1};
        grid->header.boxSize = {2, 2.25, 2.5};
        for (auto i = 0; i < 8 * 9 * 10; ++i) grid->values.push_back(static_cast<float>(random.range(-0.5, 1)));
        auto d = wf::Definition{};
        d.kind = wf::Kind::Sdf;
        auto cells = wf::SdfShape{};
        cells.primitive = wf::SdfPrimitive::Grid;
        cells.grid = grid;
        d.sdfShapes = {cells};
        scene.add("sdf grid", d);
        // #513 turned and combined with a formula
        cells = randomShape(random, false);
        cells.primitive = wf::SdfPrimitive::Grid;
        cells.grid = grid;
        d.sdfShapes = {randomShape(random, true), cells};
        scene.add("sdf grid and shape", d);
    }
    for (auto ribbon = 0; ribbon < 2; ++ribbon)
        for (auto self = 0; self < 2; ++self)
            for (const auto radius : {0.2, 0.75})
            {
                auto d = wf::Definition{};
                d.kind = wf::Kind::CollectParticles;
                d.shape = ribbon != 0 ? wf::Shape::Ribbon : wf::Shape::Points;
                d.selfOnly = self != 0;
                d.excludeSelf = self == 0;
                d.queryTags = {"a"};
                d.radius = radius;
                d.flow = 0.7;
                d.swirl = -0.4;
                d.memory = ribbon == 0 && self != 0;
                scene.add(ribbon != 0 ? "ribbon" : "points", d);
            }
    {
        auto d = wf::Definition{};
        d.kind = wf::Kind::CollectParticles;
        d.shape = wf::Shape::Ribbon;
        d.selfOnly = d.lineVelocity = true;
        d.excludeSelf = false;
        d.queryTags = {"a"};
        d.radius = 0.75;
        d.strength = 1.3;
        scene.add("line velocity", d);
    }
    for (auto combine = 0; combine < 3; ++combine)
    {
        auto d = wf::Definition{};
        d.kind = wf::Kind::CollectFields;
        d.queryTags = {"f"};
        d.excludeSelf = false;
        d.combine = static_cast<wf::Combine>(combine);
        scene.add("attractors", d);
    }
    const auto leaves = static_cast<std::uint32_t>(scene.definitions.size());
    for (auto i = 0; i < (single ? 0 : 30); ++i)
    {
        auto d = wf::Definition{};
        d.kind = wf::Kind::Composite;
        d.first = random.next() % leaves;
        for (auto step = 0; step < 1 + i % 3; ++step)
            d.steps.push_back({static_cast<wf::CompositeOp>((i + step) % 5), random.next() % leaves,
                               random.next() % 2 == 0 ? wf::kLbNoField : random.next() % leaves, random.range(0, 1)});
        scene.add("composite", d);
    }
    // Two sources each of this instance and another one. Trails whose ids have gaps, and points repeated exactly.
    for (auto source = 0; source < 4; ++source)
    {
        std::vector<double> points;
        std::vector<std::uint64_t> ids;
        std::vector<std::uint32_t> colors;
        double at[3] = {random.coordinate(1.5), random.coordinate(1.5), random.coordinate(1.5)};
        auto id = std::uint64_t{1};
        for (auto i = 0; i < (dense ? 1500 : 160); ++i)
        {
            if (i % 40 == 39) id += 5;
            if (i % 11 != 0)
                for (auto &c : at) c = std::clamp(c + random.coordinate(0.25), -2.0, 2.0);
            points.insert(points.end(), at, at + 3);
            ids.push_back(id++);
            colors.push_back(random.next());
        }
        auto &filled = scene.frame.beginSource(source < 2 ? 1 : 2, static_cast<std::uintptr_t>(source + 1), scene.tags);
        for (std::size_t i = 0; i < points.size(); ++i) filled.velocities.push_back(random.range(-9, 9));
        filled.points = std::move(points);
        filled.ids = std::move(ids);
        filled.colors = std::move(colors);
    }
    for (auto i = 0; i < 6; ++i)
    {
        auto d = wf::Definition{};
        d.kind = wf::Kind::PublishAttractor;
        d.publishTags = {"f"};
        d.publishShape = static_cast<wf::PublishShape>(i % 3);
        d.forceMode = static_cast<wf::ForceMode>(i / 2);
        d.offset = {random.signedUnit(), random.signedUnit(), random.signedUnit()};
        d.shell = i == 4 ? 0.3 : 0;
        d.strength = random.range(-2, 2);
        scene.frame.addAttractor(2, d, wf::kLbIdentity, 0.5);
    }
    scene.memory.resize(scene.definitions.size());
    scene.view = scene.frame.bind(&scene, 1, scene.definitions, world, 0.6, &scene.memory);
}

wf::Matrix worldOf(int variant)
{
    if (variant == 0) return wf::kLbIdentity;
    // A turn about Z (3-4-5), a scale (uneven in the last) and a move.
    const auto x = variant == 1 ? 1.0 : 1.5, y = variant == 1 ? 1.0 : 0.5;
    return {0.8 * x, -0.6 * y, 0, 0.3, 0.6 * x, 0.8 * y, 0, -0.2, 0, 0, 1, 0.1, 0, 0, 0, 1};
}

void compareFields()
{
    auto random = Random{};
    for (auto round = 0; round < 12; ++round)
    {
        Scene scene;
        build(scene, random, worldOf(round % 3), false, round % 2 != 0);
        for (auto i = 0; i < 160; ++i)
        {
            const auto reach = i % 8 == 0 ? 40.0 : 2.25;
            double p[3] = {random.coordinate(reach), random.coordinate(reach), random.coordinate(reach)};
            // Exactly on a collected point, a shape centre, or the origin.
            if (i % 8 == 1)
                for (std::size_t f = 0; f < scene.definitions.size(); ++f)
                {
                    const auto &points = (*scene.view->bindings)[f].points;
                    if (points.empty()) continue;
                    wf::transformPoint(scene.view->inverse, &points[random.next() % (points.size() / 3) * 3], p);
                }
            if (i == 2) p[0] = p[1] = p[2] = 0;
            for (std::size_t field = 0; field < scene.definitions.size(); ++field) compareSample(*scene.view, field, p, random.next());
        }
    }
}

using Vec3 = std::array<double, 3>;
Vec3 sub(const Vec3 &a, const Vec3 &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 along(const Vec3 &a, const Vec3 &ab, double t) { return {a[0] + ab[0] * t, a[1] + ab[1] * t, a[2] + ab[2] * t}; }
double dot(const Vec3 &a, const Vec3 &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// The former PolylineIndex::query over its own copy of the grid: every member of every cell in reach, in cell order,
// the first of equal distances wins.
struct Polyline final
{
    struct Segment final
    {
        Vec3 a, b;
        double start;
    };
    std::vector<Segment> segments;
    std::vector<std::vector<std::uint32_t>> members;
    Vec3 minimum{};
    std::uint32_t cells[3]{};
    double cell = 1, total = 0;

    std::uint32_t cellOf(double value, int axis) const
    {
        const auto k = static_cast<std::size_t>(axis);
        return std::min(static_cast<std::uint32_t>(std::floor((value - minimum[k]) / cell)), cells[k] - 1);
    }
    std::size_t at(std::uint32_t x, std::uint32_t y, std::uint32_t z) const { return (std::size_t{z} * cells[1] + y) * cells[0] + x; }

    void build(const std::vector<double> &points, const std::vector<std::uint32_t> &strips, double cellSize)
    {
        cell = cellSize;
        std::size_t first = 0;
        for (const auto strip : strips)
        {
            for (auto i = first; i + 1 < first + strip; ++i)
            {
                const auto *q = &points[i * 3];
                segments.push_back({{q[0], q[1], q[2]}, {q[3], q[4], q[5]}, total});
                const auto ab = sub(segments.back().b, segments.back().a);
                total += std::sqrt(dot(ab, ab));
            }
            first += strip;
        }
        auto maximum = minimum = segments[0].a;
        for (const auto &s : segments)
            for (std::size_t k = 0; k < 3; ++k)
            {
                minimum[k] = std::min({minimum[k], s.a[k], s.b[k]});
                maximum[k] = std::max({maximum[k], s.a[k], s.b[k]});
            }
        for (std::size_t k = 0; k < 3; ++k) cells[k] = static_cast<std::uint32_t>(std::floor((maximum[k] - minimum[k]) / cell)) + 1;
        members.resize(std::size_t{cells[0]} * cells[1] * cells[2]);
        for (std::uint32_t index = 0; index < segments.size(); ++index)
        {
            const auto &s = segments[index];
            std::uint32_t lo[3], hi[3];
            for (auto axis = 0; axis < 3; ++axis)
            {
                const auto k = static_cast<std::size_t>(axis);
                lo[axis] = cellOf(std::min(s.a[k], s.b[k]), axis);
                hi[axis] = cellOf(std::max(s.a[k], s.b[k]), axis);
            }
            for (auto z = lo[2]; z <= hi[2]; ++z)
                for (auto y = lo[1]; y <= hi[1]; ++y)
                    for (auto x = lo[0]; x <= hi[0]; ++x) members[at(x, y, z)].push_back(index);
        }
    }

    Result query(const Vec3 &p, const field::ProximitySettings &settings, std::size_t budget, field::ProximityResult &out) const
    {
        out = {};
        std::uint32_t lo[3], hi[3];
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto k = static_cast<std::size_t>(axis);
            const auto a = (p[k] - settings.radius - minimum[k]) / cell, b = (p[k] + settings.radius - minimum[k]) / cell;
            if (b < 0 || a > static_cast<double>(cells[k])) return Result::Ok;
            lo[axis] = static_cast<std::uint32_t>(std::clamp(std::floor(a), 0.0, static_cast<double>(cells[k] - 1)));
            hi[axis] = static_cast<std::uint32_t>(std::clamp(std::floor(b), 0.0, static_cast<double>(cells[k] - 1)));
        }
        auto best = std::numeric_limits<double>::infinity(), nearestT = 0.0;
        std::uint32_t nearest = 0;
        std::size_t visited = 0;
        for (auto z = lo[2]; z <= hi[2]; ++z)
            for (auto y = lo[1]; y <= hi[1]; ++y)
                for (auto x = lo[0]; x <= hi[0]; ++x)
                    for (const auto index : members[at(x, y, z)])
                    {
                        if (++visited > budget) return Result::InstructionBudgetExceeded;
                        const auto &s = segments[index];
                        const auto ab = sub(s.b, s.a);
                        const auto squared = dot(ab, ab);
                        const auto t = squared > 0 ? std::clamp(dot(sub(p, s.a), ab) / squared, 0.0, 1.0) : 0.0;
                        const auto d = sub(along(s.a, ab, t), p);
                        const auto distance = std::sqrt(dot(d, d));
                        if (distance < best) best = distance, nearest = index, nearestT = t;
                    }
        if (!(best <= settings.radius)) return Result::Ok;
        const auto &s = segments[nearest];
        const auto ab = sub(s.b, s.a), toward = sub(along(s.a, ab, nearestT), p);
        const auto length = std::sqrt(dot(ab, ab));
        out.distance = best;
        for (std::size_t k = 0; k < 3; ++k)
        {
            out.direction[k] = best > 0 ? toward[k] * (1 / best) : 0;
            out.tangent[k] = length > 0 ? ab[k] * (1 / length) : 0;
        }
        out.influence = math::deterministic::pow(std::clamp(1 - best / settings.radius, 0.0, 1.0), settings.falloff);
        out.parameter = total > 0 ? (s.start + length * nearestT) / total : 0;
        out.inside = true;
        return Result::Ok;
    }
};

bool sameProximity(const field::ProximityResult &a, const field::ProximityResult &b)
{
    return sameBits(a.distance, b.distance) && sameBits(a.direction, b.direction) && sameBits(a.tangent, b.tangent) &&
           sameBits(a.influence, b.influence) && sameBits(a.parameter, b.parameter) && a.inside == b.inside;
}

void comparePolylines()
{
    auto random = Random{};
    auto inside = 0, overBudget = 0;
    for (auto round = 0; round < 160; ++round)
    {
        // Short and long segments, axis-aligned ones on cell borders, folds back over themselves and repeated points.
        std::vector<double> points;
        std::vector<std::uint32_t> strips;
        const auto stride = round % 4 == 0 ? 1.5 : 0.3;
        for (auto strip = 0; strip < 1 + round % 5; ++strip)
        {
            Vec3 at{random.coordinate(2), random.coordinate(2), random.coordinate(2)};
            const auto count = 2 + random.next() % 60;
            for (auto i = 0u; i < count; ++i)
            {
                const auto kind = random.next() % 6;
                if (kind == 0) at[random.next() % 3] += 0.25;
                else if (kind == 1 && i > 1)
                    for (std::size_t k = 0; k < 3; ++k) at[k] = points[points.size() - 6 + k];
                else if (kind > 2)
                    for (auto &c : at) c += random.signedUnit() * stride;
                points.insert(points.end(), at.begin(), at.end());
            }
            strips.push_back(count);
        }
        const auto cell = round % 3 == 0 ? 0.25 : random.range(0.2, 1.5);
        field::PolylineIndex index;
        LIBERAFX_CHECK(index.build(points.data(), points.size() / 3, strips.data(), strips.size(), cell) == Result::Ok);
        Polyline expected;
        expected.build(points, strips, cell);
        for (auto i = 0; i < 400; ++i)
        {
            auto settings = field::ProximitySettings{};
            settings.radius = i % 2 == 0 ? cell : random.range(0.1, 2);
            settings.falloff = i % 3 == 0 ? 2 : 1;
            Vec3 p{random.coordinate(3), random.coordinate(3), random.coordinate(3)};
            if (i % 5 == 0)
            {
                // On a point, or straight beside one: both segments that meet there are equally near.
                const auto from = random.next() % (points.size() / 3) * 3;
                for (std::size_t k = 0; k < 3; ++k) p[k] = points[from + k];
                if (i % 10 == 0) p[random.next() % 3] += 0.125;
            }
            const auto budget = i % 7 == 0 ? std::size_t{random.next() % 60} : std::size_t{1} << 20;
            auto a = field::ProximityResult{}, b = field::ProximityResult{};
            const auto status = index.query(p.data(), settings, budget, a);
            LIBERAFX_CHECK(status == expected.query(p, settings, budget, b));
            LIBERAFX_CHECK(status != Result::Ok || sameProximity(a, b));
            inside += status == Result::Ok && a.inside ? 1 : 0;
            overBudget += status == Result::InstructionBudgetExceeded ? 1 : 0;
        }
    }
    LIBERAFX_CHECK(inside > 10000 && overBudget > 1000);
}

// Nanoseconds a sample of each Field shape, former and present body, as the World Field node asks for it.
void time()
{
    auto random = Random{};
    Scene scene;
    build(scene, random, worldOf(1), true, true);
    std::vector<double> positions;
    for (auto i = 0; i < 4096 * 3; ++i) positions.push_back(random.range(-2, 2));
    auto sink = 0.0;
    const auto measure = [&](const auto &body) {
        auto best = 1e30;
        for (auto round = 0; round < 15; ++round)
        {
            const auto start = std::chrono::steady_clock::now();
            for (std::size_t i = 0; i < positions.size(); i += 3) sink += body(&positions[i]);
            best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count());
        }
        return best / (static_cast<double>(positions.size()) / 3);
    };
    for (std::size_t field = 0; field < scene.definitions.size(); ++field)
        std::printf("%-12s former %7.1f ns  force %7.1f  influence %7.1f  everything %7.1f\n", scene.names[field].c_str(),
                    measure([&](const double *p) { return ref::sample(*scene.view, field, p).force[0]; }),
                    measure([&](const double *p) { return wf::sample(*scene.view, field, p, wf::NeedForce).force[0]; }),
                    measure([&](const double *p) { return wf::sample(*scene.view, field, p, wf::NeedInfluence).influence; }),
                    measure([&](const double *p) { return wf::sample(*scene.view, field, p).force[0]; }));
    const auto at = [](const double *p) { return wf::noise::Float3{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])}; };
    std::printf("%-12s former %7.1f ns  now %7.1f\n", "Curl Noise x3", measure([&](const double *p) { return ref::noise::curl(at(p), 7, 3, 0.5f)[0]; }),
                measure([&](const double *p) { return wf::noise::curl(at(p), 7, 3, 0.5f)[0]; }));
    std::printf("%-12s former %7.1f ns  now %7.1f\n", "FBM x3", measure([&](const double *p) { return ref::noise::fbm(at(p), 7, 3, 0.5f); }),
                measure([&](const double *p) { return wf::noise::fbm(at(p), 7, 3, 0.5f); }));
    std::printf("(%g)\n", sink);
}
} // namespace liberafx::node_body_tests

int main(int count, char **arguments)
{
    using namespace liberafx::node_body_tests;
    if (count > 1 && std::strcmp(arguments[1], "--time") == 0)
    {
        time();
        return 0;
    }
    compareNoise();
    comparePolylines();
    compareFields();
    std::puts("node body bit tests passed");
    return 0;
}
