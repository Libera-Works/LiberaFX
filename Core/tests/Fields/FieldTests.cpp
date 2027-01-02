#include "liberafx/engine/Fields/LbField.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using liberafx::Result;
using namespace liberafx::field;

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
bool near(double a, double b, double epsilon = 1e-9) { return std::abs(a - b) <= epsilon; }

Descriptor descriptor(Semantic semantic, ValueType type, Unit unit, OutOfBounds policy = OutOfBounds::Clamp)
{
    Descriptor d;
    d.semantic = semantic;
    d.valueType = type;
    d.unit = unit;
    d.outOfBounds = policy;
    return d;
}

void descriptorsAgreeWithSemantics()
{
    require(validDescriptor(descriptor(Semantic::Velocity, ValueType::Vector3, Unit::MetresPerSecond)), "velocity m/s");
    require(!validDescriptor(descriptor(Semantic::Velocity, ValueType::Scalar, Unit::MetresPerSecond)), "scalar velocity");
    require(!validDescriptor(descriptor(Semantic::Velocity, ValueType::Vector3, Unit::Metres)), "velocity in metres");
    require(validDescriptor(descriptor(Semantic::Distance, ValueType::Scalar, Unit::Metres)), "distance");
    require(!validDescriptor(descriptor(Semantic::Direction, ValueType::Vector2, Unit::None)), "2D direction");
    require(validDescriptor(descriptor(Semantic::Influence, ValueType::Scalar, Unit::Normalized)), "influence");
    auto bad = descriptor(Semantic::Custom, ValueType::Vector4, Unit::None, OutOfBounds::Default);
    bad.defaultValue[2] = std::nan("");
    require(!validDescriptor(bad), "non-finite default");
    auto badEnum = descriptor(Semantic::Custom, static_cast<ValueType>(9), Unit::None);
    require(!validDescriptor(badEnum), "unknown value type");
}

void gridSamplesBilinearAndOutOfBounds()
{
    // 2x2 scalar grid on the XZ plane spanning [0,2]x[0,2]; cell centres at 0.5 and 1.5.
    const std::vector<float> values{0, 1, 2, 3};
    Grid2DView grid;
    grid.axisU = {2, 0, 0};
    grid.axisV = {0, 0, 2};
    grid.width = grid.height = 2;
    grid.values = values.data();
    grid.valueCount = values.size();
    auto d = descriptor(Semantic::Density, ValueType::Scalar, Unit::Normalized);
    Sample sample;
    const double centre[3]{1, 5, 1};
    require(sampleGrid2D(d, grid, centre, 3, sample) == Result::Ok, "centre sample");
    require(sample.inside && near(sample.value[0], 1.5), "bilinear centre");
    const double corner[3]{0.5, 0, 1.5};
    require(sampleGrid2D(d, grid, corner, 3, sample) == Result::Ok && near(sample.value[0], 2), "cell centre");

    const double outside[3]{-4, 0, 1.5};
    require(sampleGrid2D(d, grid, outside, 3, sample) == Result::Ok && !sample.inside && near(sample.value[0], 2), "clamp");
    d.outOfBounds = OutOfBounds::Zero;
    require(sampleGrid2D(d, grid, outside, 3, sample) == Result::Ok && near(sample.value[0], 0), "zero");
    d.outOfBounds = OutOfBounds::Default;
    d.defaultValue = {7, 8, 9, 10};
    require(sampleGrid2D(d, grid, outside, 3, sample) == Result::Ok && near(sample.value[0], 7) && sample.value[1] == 0,
        "default keeps only declared components");
    d.sampling = Sampling::Nearest;
    d.outOfBounds = OutOfBounds::Clamp;
    const double nearCorner[3]{0.9, 0, 0.9};
    require(sampleGrid2D(d, grid, nearCorner, 3, sample) == Result::Ok && near(sample.value[0], 0), "nearest");

    require(sampleGrid2D(d, grid, centre, 2, sample) == Result::InvalidArgument, "short position");
    grid.valueCount = 3;
    require(sampleGrid2D(d, grid, centre, 3, sample) == Result::InvalidArgument, "value count");
}

void planeVelocityMapsOntoAxes()
{
    // One cell, in-plane velocity (u=1, v=-2) on a plane whose U axis is world +Z, V axis world +X.
    const std::vector<float> values{1, -2};
    Grid2DView grid;
    grid.axisU = {0, 0, 4};
    grid.axisV = {4, 0, 0};
    grid.width = grid.height = 1;
    grid.storedType = ValueType::Vector2;
    grid.values = values.data();
    grid.valueCount = values.size();
    Sample sample;
    const double p[3]{1, 0, 1};
    auto d3 = descriptor(Semantic::Velocity, ValueType::Vector3, Unit::MetresPerSecond);
    require(sampleGrid2D(d3, grid, p, 3, sample) == Result::Ok, "vector3 velocity");
    require(near(sample.value[0], -2) && near(sample.value[1], 0) && near(sample.value[2], 1), "axis mapping");
    auto d2 = descriptor(Semantic::Velocity, ValueType::Vector2, Unit::MetresPerSecond);
    require(sampleGrid2D(d2, grid, p, 3, sample) == Result::Ok && near(sample.value[0], 1) && near(sample.value[1], -2), "vector2");
    auto scalar = descriptor(Semantic::Density, ValueType::Scalar, Unit::Normalized);
    require(sampleGrid2D(scalar, grid, p, 3, sample) == Result::InvalidValueType, "type mismatch");
}

void polylineProximity()
{
    // Two strips: an L along +X then +Z, and a separate short segment far away.
    const std::vector<double> points{0, 0, 0, 10, 0, 0, 10, 0, 10, 50, 50, 50, 51, 50, 50};
    const std::vector<std::uint32_t> strips{3, 2};
    PolylineIndex index;
    require(index.build(points.data(), 5, strips.data(), strips.size(), 1) == Result::Ok, "build");
    require(index.segmentCount() == 3, "segment count");
    ProximitySettings settings{2, 2};
    ProximityResult result;
    const double p[3]{5, 1, 0};
    require(index.query(p, settings, 64, result) == Result::Ok, "query");
    require(result.inside && near(result.distance, 1), "distance");
    require(near(result.direction[1], -1) && near(result.tangent[0], 1), "direction/tangent");
    require(near(result.influence, 0.25), "influence falloff");
    require(near(result.parameter, 5.0 / 21.0), "parameter along total length");

    const double far[3]{5, 5, 0};
    require(index.query(far, settings, 64, result) == Result::Ok && !result.inside && result.influence == 0, "outside radius");
    require(index.query(p, settings, 0, result) == Result::InstructionBudgetExceeded, "budget");

    Sample sample;
    auto influence = descriptor(Semantic::Influence, ValueType::Scalar, Unit::Normalized);
    require(sampleProximity(influence, index, settings, 64, p, 3, sample) == Result::Ok && near(sample.value[0], 0.25), "influence field");
    auto distance = descriptor(Semantic::Distance, ValueType::Scalar, Unit::Metres);
    require(sampleProximity(distance, index, settings, 64, far, 3, sample) == Result::Ok && !sample.inside &&
        near(sample.value[0], 2), "clamped distance outside");
    auto velocity = descriptor(Semantic::Velocity, ValueType::Vector3, Unit::MetresPerSecond);
    require(sampleProximity(velocity, index, settings, 64, p, 3, sample) == Result::InvalidValueType, "unsupported semantic");

    const std::vector<std::uint32_t> badStrips{0};
    require(index.build(points.data(), 0, badStrips.data(), 1, 1) == Result::InvalidArgument, "empty strip");
    require(index.segmentCount() == 3, "failed build keeps previous index");
}

void proximityMatchesBruteForce()
{
    // A wavy polyline; the index must agree with scanning every segment.
    std::vector<double> points;
    for (int i = 0; i < 200; ++i) points.insert(points.end(), {i * 0.25, std::sin(i * 0.2) * 3, std::cos(i * 0.13) * 2});
    const std::uint32_t strip = 200;
    PolylineIndex index;
    require(index.build(points.data(), 200, &strip, 1, 0.75) == Result::Ok, "wavy build");
    ProximitySettings settings{1.5, 1};
    for (int s = 0; s < 500; ++s)
    {
        const double p[3]{std::fmod(s * 0.37, 50), std::fmod(s * 0.71, 8) - 4, std::fmod(s * 0.53, 6) - 3};
        auto best = 1e300;
        for (int i = 0; i + 1 < 200; ++i)
        {
            const double* a = &points[i * 3];
            const double* b = a + 3;
            double ab[3]{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ap[3]{p[0] - a[0], p[1] - a[1], p[2] - a[2]};
            const auto t = std::fmax(0, std::fmin(1, (ab[0] * ap[0] + ab[1] * ap[1] + ab[2] * ap[2]) /
                (ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2])));
            const double d[3]{a[0] + ab[0] * t - p[0], a[1] + ab[1] * t - p[1], a[2] + ab[2] * t - p[2]};
            best = std::fmin(best, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        }
        ProximityResult result;
        require(index.query(p, settings, 1u << 20, result) == Result::Ok, "wavy query");
        require(result.inside == (best <= settings.radius), "inside agrees");
        if (result.inside) require(near(result.distance, best, 1e-9), "distance agrees");
    }
}

// #270: query() skips segments by a bounding sphere. The pre-#270 loop, rebuilt here over the exported grid (same cells,
// same member order) with the build's double segments, must give the same bits: distance, direction, tangent, parameter
// and inside, ties on shared vertices and the budget included.
void proximityBitsMatchFullScan()
{
    using Vec = std::array<double, 3>;
    const auto sub = [](const Vec& a, const Vec& b) { return Vec{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const auto add = [](const Vec& a, const Vec& b) { return Vec{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; };
    const auto scale = [](const Vec& a, double s) { return Vec{a[0] * s, a[1] * s, a[2] * s}; };
    const auto dot = [](const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto length = [&](const Vec& a) { return std::sqrt(dot(a, a)); };
    const auto same = [](double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; };
    std::mt19937 random(270);
    for (auto round = 0; round < 40; ++round)
    {
        // A lattice web (shared vertices, equal distances) or random strips, small or far from the origin.
        const auto lattice = round % 2 == 0;
        const auto offset = round % 4 < 2 ? 0.0 : 1000.0;
        auto unit = std::uniform_real_distribution<double>(-3.0, 3.0);
        std::vector<double> points;
        std::vector<std::uint32_t> strips;
        for (auto strip = 0; strip < 12; ++strip)
        {
            const auto count = 2u + random() % 9u;
            strips.push_back(count);
            for (auto i = 0u; i < count; ++i)
                for (auto axis = 0; axis < 3; ++axis)
                    points.push_back(offset + (lattice ? std::round(unit(random)) * 0.5 : unit(random)));
        }
        const auto cellSize = 0.25 + 0.25 * (round % 5);
        PolylineIndex index;
        require(index.build(points.data(), points.size() / 3, strips.data(), strips.size(), cellSize) == Result::Ok, "bits build");
        std::vector<std::uint32_t> words;
        std::array<std::uint32_t, 3> offsets{};
        std::array<double, 3> minimum{};
        std::array<std::uint32_t, 3> cells{};
        double size = 0, total = 0;
        index.exportGrid(words, offsets, minimum, cells, size, total);
        const std::vector<std::uint32_t> cellStart(words.begin() + offsets[1], words.begin() + offsets[2]), cellSegments(words.begin() + offsets[2], words.end());
        struct Seg { Vec a, b; double start; };
        std::vector<Seg> segments;
        auto lengthSoFar = 0.0;
        for (std::size_t first = 0, strip = 0; strip < strips.size(); first += strips[strip++])
            for (auto i = first; i + 1 < first + strips[strip]; ++i)
            {
                Seg s{{points[i * 3], points[i * 3 + 1], points[i * 3 + 2]}, {points[i * 3 + 3], points[i * 3 + 4], points[i * 3 + 5]}, lengthSoFar};
                lengthSoFar += length(sub(s.b, s.a));
                segments.push_back(s);
            }
        for (const auto budget : {std::size_t{0}, std::size_t{8}, std::size_t{20}})
        {
            // #559: what the densest place meets, found by asking in every cell with the cell size as the radius.
            auto answered = [&](std::size_t allowed) {
                auto settings = ProximitySettings{};
                settings.radius = size;
                auto result = ProximityResult{};
                for (auto z = 0u; z < cells[2]; ++z)
                    for (auto y = 0u; y < cells[1]; ++y)
                        for (auto x = 0u; x < cells[0]; ++x)
                        {
                            const Vec middle{minimum[0] + (x + .5) * size, minimum[1] + (y + .5) * size, minimum[2] + (z + .5) * size};
                            if (index.query(middle.data(), settings, allowed, result) != Result::Ok) return false;
                        }
                return true;
            };
            const auto most = index.mostInReach(budget);
            require(most == 0 ? answered(budget) : most > budget && answered(most) && !answered(most - 1), "densest place");
        }
        for (auto sample = 0; sample < 400; ++sample)
        {
            ProximitySettings settings;
            settings.radius = 0.1 + 0.4 * (sample % 6);
            const auto budget = sample % 7 == 0 ? std::size_t{8} : std::size_t{1} << 20;
            Vec p{offset + unit(random), offset + unit(random), offset + unit(random)};
            if (lattice && sample % 3 == 0)
                for (auto& v : p) v = offset + std::round((v - offset) * 2.0) * 0.5; // on a vertex: ties
            // The pre-#270 loop.
            auto best = std::numeric_limits<double>::infinity();
            std::size_t visited = 0;
            std::uint32_t nearest = 0;
            double nearestT = 0;
            auto outsideGrid = false, overBudget = false;
            std::array<std::uint32_t, 3> lo{}, hi{};
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const auto a = (p[axis] - settings.radius - minimum[axis]) / size;
                const auto b = (p[axis] + settings.radius - minimum[axis]) / size;
                if (b < 0 || a > double(cells[axis])) outsideGrid = true;
                lo[axis] = std::uint32_t(std::clamp(std::floor(a), 0.0, double(cells[axis] - 1)));
                hi[axis] = std::uint32_t(std::clamp(std::floor(b), 0.0, double(cells[axis] - 1)));
            }
            if (!outsideGrid)
                for (auto z = lo[2]; z <= hi[2] && !overBudget; ++z)
                    for (auto y = lo[1]; y <= hi[1] && !overBudget; ++y)
                        for (auto x = lo[0]; x <= hi[0] && !overBudget; ++x)
                        {
                            const auto cell = (std::size_t(z) * cells[1] + y) * cells[0] + x;
                            for (auto member = cellStart[cell]; member < cellStart[cell + 1]; ++member)
                            {
                                if (++visited > budget) { overBudget = true; break; }
                                const auto& s = segments[cellSegments[member]];
                                const auto ab = sub(s.b, s.a);
                                const auto denominator = dot(ab, ab);
                                const auto t = denominator > 0 ? std::clamp(dot(sub(p, s.a), ab) / denominator, 0.0, 1.0) : 0.0;
                                const auto distance = length(sub(add(s.a, scale(ab, t)), p));
                                if (distance < best) { best = distance; nearest = cellSegments[member]; nearestT = t; }
                            }
                        }
            ProximityResult result;
            const auto status = index.query(p.data(), settings, budget, result);
            require((status == Result::InstructionBudgetExceeded) == overBudget, "bits budget");
            if (overBudget) continue;
            require(status == Result::Ok, "bits query");
            const auto inside = !outsideGrid && best <= settings.radius;
            require(result.inside == inside, "bits inside");
            if (!inside) continue;
            const auto& s = segments[nearest];
            const auto ab = sub(s.b, s.a);
            const auto toward = sub(add(s.a, scale(ab, nearestT)), p);
            const auto segmentLength = length(ab);
            const auto direction = best > 0 ? scale(toward, 1 / best) : Vec{};
            const auto tangent = segmentLength > 0 ? scale(ab, 1 / segmentLength) : Vec{};
            require(same(result.distance, best), "bits distance");
            for (auto axis = 0; axis < 3; ++axis)
                require(same(result.direction[axis], direction[axis]) && same(result.tangent[axis], tangent[axis]), "bits direction/tangent");
            require(same(result.parameter, total > 0 ? (s.start + segmentLength * nearestT) / total : 0), "bits parameter");
        }
    }
}

}

int main()
{
    try
    {
        descriptorsAgreeWithSemantics();
        gridSamplesBilinearAndOutOfBounds();
        planeVelocityMapsOntoAxes();
        polylineProximity();
        proximityMatchesBruteForce();
        proximityBitsMatchFullScan();
        std::cout << "Field tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Field test failed: " << error.what() << '\n';
        return 1;
    }
}
