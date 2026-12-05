#include "liberafx/LbField.h"

#include <cmath>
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
        std::cout << "Field tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Field test failed: " << error.what() << '\n';
        return 1;
    }
}
