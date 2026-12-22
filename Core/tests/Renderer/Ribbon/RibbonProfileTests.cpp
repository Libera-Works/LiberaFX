#include "liberafx/engine/Renderer/LbRibbonProfile.h"
#include <array>
#include <cmath>
#include <cfloat>
#include <limits>
#include <vector>
#include "../../TestCheck.h"

namespace {
using namespace liberafx;
using namespace liberafx::topology;

auto point(float x, float width, float color = 1) -> LiberaRibbonPoint
{
    return {x, 0, 0, width, color, color, color, color};
}

auto close(double a, double b) -> bool { return std::abs(a - b) < 1e-5; }

void linearDistanceAndBranches()
{
    auto points = std::array<LiberaRibbonPoint, 3>{point(0, 2, 0), point(1, 4, .5f), point(4, 8, 1)};
    auto keys = std::array<RibbonProfileKey, 2>{};
    keys[0].value = 1; keys[1].distance = 1; keys[1].value = 3;
    auto output = std::array<LiberaRibbonPoint, 16>{};
    auto written = std::size_t{};
    auto diagnostic = RibbonProfileDiagnostic{};
    auto options = RibbonProfileSampling{1, .25, 0};
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), {keys.data(), keys.size()},
        options, output.data(), output.size(), written, diagnostic) == Result::Ok);
    // Distances, not node indices: first edge contributes 1/4 of the path.
    LIBERAFX_CHECK(written == 5 && output[1].x == 1 && output[4].x == 4);
    LIBERAFX_CHECK(close(output[0].width, 2) && close(output[1].width, 6));
    LIBERAFX_CHECK(close(output[2].x, 2) && close(output[2].width, (4.0 + 4.0 / 3.0) * 2));
    LIBERAFX_CHECK(close(output[2].r, 2.0 / 3.0) && close(output[4].width, 24));

    // Two branch paths are prepared independently, including shared junction.
    auto branch = std::array<LiberaRibbonPoint, 2>{points[1], point(7, 2)};
    LIBERAFX_CHECK(prepareRibbonProfile(branch.data(), branch.size(), {keys.data(), keys.size()},
        options, output.data(), output.size(), written, diagnostic) == Result::Ok);
    LIBERAFX_CHECK(written == 5 && close(output[0].width, 4) && close(output[4].width, 6));
    auto earlier = output;
    options.effectTime = 27.5;
    LIBERAFX_CHECK(prepareRibbonProfile(branch.data(), branch.size(), {keys.data(), keys.size()},
        options, output.data(), output.size(), written, diagnostic) == Result::Ok);
    for (auto i = std::size_t{}; i < written; ++i)
        LIBERAFX_CHECK(output[i].width == earlier[i].width); // static, not propagation
}

void explicitWidthWave()
{
    auto points = std::array<LiberaRibbonPoint, 2>{point(0, 2, .25f), point(4, 2, .75f)};
    auto key = RibbonProfileKey{};
    key.value = 2;
    auto profile = RibbonProfile{&key, 1};
    auto sampling = RibbonProfileSampling{1, 1.0 / 16.0, 0};
    auto wave = RibbonWidthWave{1, 1, 1, 0};
    auto output = std::array<LiberaRibbonPoint, 17>{};
    auto frozen = output;
    auto written = std::size_t{};
    auto diagnostic = RibbonProfileDiagnostic{};
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling, wave,
        output.data(), output.size(), written, diagnostic) == Result::Ok && written == 17);
    LIBERAFX_CHECK(close(output[0].width, 4) && close(output[4].width, 8) &&
        close(output[12].width, 0));
    frozen = output;
    sampling.effectTime = .25;
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling, wave,
        output.data(), output.size(), written, diagnostic) == Result::Ok);
    LIBERAFX_CHECK(close(output[0].width, 0) && close(output[4].width, 4));
    for (auto index = std::size_t{}; index < written; ++index)
    {
        LIBERAFX_CHECK(output[index].x == frozen[index].x && output[index].y == frozen[index].y &&
            output[index].z == frozen[index].z && output[index].r == frozen[index].r &&
            output[index].a == frozen[index].a);
    }
    sampling.effectTime = 0;
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling, wave,
        output.data(), output.size(), written, diagnostic) == Result::Ok &&
        output[4].width == frozen[4].width); // Same scope time, not accumulated tick phase.
    sampling.effectTime = (std::numeric_limits<double>::max)();
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling, wave,
        output.data(), output.size(), written, diagnostic) == Result::Ok);
    for (auto index = std::size_t{}; index < written; ++index)
    {
        LIBERAFX_CHECK(std::isfinite(output[index].width) && output[index].width >= 0);
    }
    auto staticOutput = output;
    sampling.effectTime = 0;
    wave.amplitude = 0;
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling,
        staticOutput.data(), staticOutput.size(), written, diagnostic) == Result::Ok);
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling, wave,
        output.data(), output.size(), written, diagnostic) == Result::Ok);
    for (auto index = std::size_t{}; index < written; ++index)
    {
        LIBERAFX_CHECK(output[index].width == staticOutput[index].width);
    }
    wave.amplitude = 1.01;
    output[0].x = 99;
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling, wave,
        output.data(), output.size(), written, diagnostic) == Result::InvalidArgument &&
        written == 0 && output[0].x == 99);
    wave.amplitude = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling, wave,
        output.data(), output.size(), written, diagnostic) == Result::NonFinite && written == 0);
    for (auto invalid : {RibbonWidthWave{1, 2.01, 0, 0}, RibbonWidthWave{1, -0.01, 0, 0},
            RibbonWidthWave{1, 1, 10.01, 0}, RibbonWidthWave{1, 1, -10.01, 0},
            RibbonWidthWave{1, 1, 0, 1.01}, RibbonWidthWave{1, 1, 0, -.01}})
    {
        LIBERAFX_CHECK(validateRibbonWidthWave(invalid) == Result::InvalidArgument);
    }
    wave = {1, 1, 1, 0};
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, sampling, wave,
        output.data(), 16, written, diagnostic) == Result::InsufficientWork &&
        written == 17 && output[0].x == 99);
}

void curveInterpolation()
{
    auto points = std::array<LiberaRibbonPoint, 2>{point(0, 1), point(1, 1)};
    auto keys = std::array<RibbonProfileKey, 3>{};
    keys[0].distance = 0; keys[0].value = 1;
    keys[0].interpolation = RibbonProfileInterpolation::Constant;
    keys[1].distance = .5; keys[1].value = 3;
    keys[2].distance = 1; keys[2].value = 5;
    auto output = std::array<LiberaRibbonPoint, 101>{};
    auto written = std::size_t{};
    auto diagnostic = RibbonProfileDiagnostic{};
    auto options = RibbonProfileSampling{4, 1, 0};
    auto run = [&]() {
        return prepareRibbonProfile(points.data(), points.size(), {keys.data(), keys.size()},
            options, output.data(), output.size(), written, diagnostic);
    };
    LIBERAFX_CHECK(run() == Result::Ok && written == 5);
    LIBERAFX_CHECK(output[1].width == 1 && output[2].width == 3 && output[3].width == 4);
    keys[0].distance = .25;
    keys[2].distance = .75;
    LIBERAFX_CHECK(run() == Result::Ok && output[0].width == 1 && output[4].width == 5);

    // Editor's default-weight Hermite and weighted Bezier values at t=.5.
    keys[0] = {}; keys[1] = {};
    keys[0].value = 1; keys[0].outSlope = 3;
    keys[0].interpolation = RibbonProfileInterpolation::Cubic;
    keys[1].distance = 1; keys[1].value = 2; keys[1].inSlope = -1;
    auto profile = RibbonProfile{keys.data(), 2};
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, options,
        output.data(), output.size(), written, diagnostic) == Result::Ok);
    LIBERAFX_CHECK(close(output[2].width, 2));
    keys[0].outWeight = .2; keys[1].inWeight = .2;
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, options,
        output.data(), output.size(), written, diagnostic) == Result::Ok);
    LIBERAFX_CHECK(close(output[2].width, 1.8));
    // At u=.25, weighted Bezier x=.184375 and y=1.465625; this
    // asymmetrical case also exercises inversion instead of the midpoint.
    keys[1].inWeight = .4;
    auto asymmetric = std::array<LiberaRibbonPoint, 3>{
        point(0, 1), point(.184375f, 1), point(1, 1)};
    auto coarse = RibbonProfileSampling{1, 1, 0};
    LIBERAFX_CHECK(prepareRibbonProfile(asymmetric.data(), asymmetric.size(), profile, coarse,
        output.data(), output.size(), written, diagnostic) == Result::Ok);
    LIBERAFX_CHECK(written == 3 && close(output[1].width, 1.465625));
    // Nonnegative endpoints may overshoot below zero: clamp only the multiplier.
    keys[0].value = keys[1].value = 1;
    keys[0].outWeight = keys[1].inWeight = 1.0 / 3.0;
    keys[0].outSlope = -10; keys[1].inSlope = 10;
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), profile, options,
        output.data(), output.size(), written, diagnostic) == Result::Ok);
    LIBERAFX_CHECK(output[2].width == 0 && output[0].width == 1 && output[4].width == 1);
}

void constantInternalKeyBoundary()
{
    auto keys = std::array<RibbonProfileKey, 3>{};
    keys[0].value = 1;
    keys[0].interpolation = RibbonProfileInterpolation::Constant;
    keys[1].distance = .5; keys[1].value = 3;
    keys[1].interpolation = RibbonProfileInterpolation::Constant;
    keys[2].distance = 1; keys[2].value = 5;
    auto output = std::array<LiberaRibbonPoint, 3>{};
    auto written = std::size_t{};
    auto diagnostic = RibbonProfileDiagnostic{};
    auto before = std::nextafter(.5f, 0.0f);
    auto after = std::nextafter(.5f, 1.0f);
    for (auto sample : {before, .5f, after})
    {
        auto points = std::array<LiberaRibbonPoint, 3>{
            point(0, 1), point(sample, 1), point(1, 1)};
        LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), {keys.data(), keys.size()},
            {1, 1, 0}, output.data(), output.size(), written, diagnostic) == Result::Ok);
        LIBERAFX_CHECK(written == 3 && output[0].width == 1 && output[2].width == 5);
        LIBERAFX_CHECK(output[1].width == (sample < .5f ? 1 : 3));
    }
}

void invalidInputsAndThresholds()
{
    auto points = std::array<LiberaRibbonPoint, 2>{point(0, 1), point(1, 1)};
    auto key = RibbonProfileKey{};
    auto profile = RibbonProfile{&key, 1};
    auto sampling = RibbonProfileSampling{};
    auto output = std::array<LiberaRibbonPoint, 2>{};
    auto written = std::size_t{};
    auto diagnostic = RibbonProfileDiagnostic{};
    auto run = [&](const LiberaRibbonPoint* input, std::size_t count,
        RibbonProfile p, RibbonProfileSampling s, LiberaRibbonPoint* out, std::size_t capacity) {
        written = 999;
        diagnostic = RibbonProfileDiagnostic::Sample;
        return prepareRibbonProfile(input, count, p, s, out, capacity, written, diagnostic);
    };
    auto invalid = [&](RibbonProfile p, RibbonProfileSampling s, Result expected,
        RibbonProfileDiagnostic expectedDiagnostic = RibbonProfileDiagnostic::None) {
        output[0].x = 123;
        LIBERAFX_CHECK(run(points.data(), points.size(), p, s, output.data(), output.size()) == expected);
        LIBERAFX_CHECK(written == 0 && diagnostic == expectedDiagnostic && output[0].x == 123);
    };

    LIBERAFX_CHECK(run(nullptr, 2, profile, sampling, output.data(), output.size()) == Result::InvalidArgument && written == 0);
    LIBERAFX_CHECK(run(points.data(), 1, profile, sampling, output.data(), output.size()) == Result::InvalidArgument && written == 0);
    LIBERAFX_CHECK(run(points.data(), LIBERA_RIBBON_MAX_POINTS + 1, profile, sampling,
        output.data(), output.size()) == Result::InvalidArgument &&
        diagnostic == RibbonProfileDiagnostic::TooManyPoints && written == 0);
    LIBERAFX_CHECK(run(points.data(), points.size(), profile, sampling, nullptr, 1) == Result::InvalidArgument && written == 0);
    invalid({}, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::Curve);
    invalid({&key, 10001}, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::Curve);

    sampling.minimumSegmentsPerEdge = 0;
    invalid(profile, sampling, Result::InvalidArgument);
    sampling.minimumSegmentsPerEdge = 1;
    for (auto step : {0.0, -1.0, 1.01})
    {
        sampling.maxNormalizedStep = step;
        invalid(profile, sampling, Result::InvalidArgument);
    }
    sampling.maxNormalizedStep = std::numeric_limits<double>::quiet_NaN();
    invalid(profile, sampling, Result::NonFinite);
    sampling.maxNormalizedStep = (std::numeric_limits<double>::min)();
    invalid(profile, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::TooManyPoints);
    sampling.maxNormalizedStep = 1;

    key.distance = -0.01;
    invalid(profile, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::Curve);
    key.distance = 1.01;
    invalid(profile, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::Curve);
    key.distance = 0;
    key.outSlope = std::numeric_limits<double>::infinity();
    invalid(profile, sampling, Result::NonFinite, RibbonProfileDiagnostic::Curve);
    key.outSlope = 1000001;
    invalid(profile, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::Curve);
    key.outSlope = 0; key.inWeight = .009;
    invalid(profile, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::Curve);
    key.inWeight = .01; key.outWeight = .991;
    invalid(profile, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::Curve);
    key.outWeight = .99;
    key.interpolation = static_cast<RibbonProfileInterpolation>(3);
    invalid(profile, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::Curve);
    key.interpolation = RibbonProfileInterpolation::Cubic;
    key.value = 1000000;
    LIBERAFX_CHECK(run(points.data(), points.size(), profile, sampling, output.data(), output.size()) ==
        Result::Ok && written == 2 && output[0].width == 1000000);

    key.value = 1;
    points[0].a = std::numeric_limits<float>::quiet_NaN();
    invalid(profile, sampling, Result::NonFinite, RibbonProfileDiagnostic::Point);
    points[0].a = 1;
    points[1].x = std::nextafter(1e-6f, 0.0f);
    invalid(profile, sampling, Result::InvalidArgument, RibbonProfileDiagnostic::CollapsedPosition);
    points[1].x = std::nextafter(1e-6f, std::numeric_limits<float>::infinity());
    LIBERAFX_CHECK(static_cast<double>(points[1].x) > 1e-6);
    LIBERAFX_CHECK(run(points.data(), points.size(), profile, sampling, output.data(), output.size()) ==
        Result::Ok && written == 2);
}

void narrowProfileAndBoundaries()
{
    auto points = std::array<LiberaRibbonPoint, 2>{point(0, 2), point(1, 2)};
    auto keys = std::array<RibbonProfileKey, 4>{};
    keys[0].distance = 0; keys[0].value = 0;
    keys[1].distance = .10; keys[1].value = 0;
    keys[2].distance = .11; keys[2].value = 1;
    keys[3].distance = .12; keys[3].value = 0;
    auto output = std::array<LiberaRibbonPoint, 101>{};
    auto written = std::size_t{};
    auto diagnostic = RibbonProfileDiagnostic{};
    auto options = RibbonProfileSampling{1, .01, 0};
    auto run = [&](LiberaRibbonPoint* out, std::size_t capacity) {
        return prepareRibbonProfile(points.data(), points.size(), {keys.data(), keys.size()},
            options, out, capacity, written, diagnostic);
    };
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::Ok && written == 101);
    LIBERAFX_CHECK(output[10].width == 0 && close(output[11].width, 2) && output[12].width == 0);
    output[0].x = 123;
    LIBERAFX_CHECK(run(output.data(), 100) == Result::InsufficientWork && written == 101 && output[0].x == 123);
    LIBERAFX_CHECK(run(nullptr, 0) == Result::InsufficientWork && written == 101);
    options.maxNormalizedStep = 1;
    LIBERAFX_CHECK(run(points.data(), points.size()) == Result::InvalidArgument && written == 0);
    LIBERAFX_CHECK(run(reinterpret_cast<LiberaRibbonPoint*>(keys.data()), 1) == Result::InvalidArgument &&
        written == 0);
    options.minimumSegmentsPerEdge = 4096;
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::InvalidArgument &&
        diagnostic == RibbonProfileDiagnostic::TooManyPoints && written == 0);
    options.minimumSegmentsPerEdge = 1;
    keys[2].distance = keys[1].distance;
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::InvalidArgument && diagnostic == RibbonProfileDiagnostic::Curve);
    keys[2].distance = .11; keys[2].value = -1;
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::InvalidArgument && diagnostic == RibbonProfileDiagnostic::Curve);
    keys[2].value = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::NonFinite && diagnostic == RibbonProfileDiagnostic::Curve);
    keys[2].value = 1;
    points[0].width = -1;
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::InvalidArgument && diagnostic == RibbonProfileDiagnostic::Point);
    points[0].width = 2; points[1].x = 0;
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::InvalidArgument &&
        diagnostic == RibbonProfileDiagnostic::CollapsedPosition);
    points[1].x = 1;
    options.effectTime = std::numeric_limits<double>::infinity();
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::NonFinite);
    options.effectTime = 0;
    options.minimumSegmentsPerEdge = 2;
    points[0].x = 16777216; points[1].x = 16777218;
    LIBERAFX_CHECK(run(output.data(), output.size()) == Result::InvalidArgument &&
        diagnostic == RibbonProfileDiagnostic::CollapsedPosition);
}

void limitsAndOverflow()
{
    auto points = std::array<LiberaRibbonPoint, 2>{point(0, 1), point(8190, 1)};
    auto key = RibbonProfileKey{};
    auto options = RibbonProfileSampling{4095, 1, 0};
    auto output = std::vector<LiberaRibbonPoint>(4096);
    auto written = std::size_t{};
    auto diagnostic = RibbonProfileDiagnostic{};
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), {&key, 1}, options,
        output.data(), output.size(), written, diagnostic) == Result::Ok && written == 4096);
    points[0].width = points[1].width = FLT_MAX;
    key.value = 2;
    output[0].x = 123;
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), {&key, 1}, options,
        output.data(), output.size(), written, diagnostic) == Result::ArithmeticOverflow &&
        diagnostic == RibbonProfileDiagnostic::Sample && written == 0 && output[0].x == 123);
    key.value = 1;
    points[0].width = 0;
    options.minimumSegmentsPerEdge = 1;
    LIBERAFX_CHECK(prepareRibbonProfile(points.data(), points.size(), {&key, 1}, options,
        output.data(), output.size(), written, diagnostic) == Result::Ok && output[0].width == 0);
}
}

int main()
{
    linearDistanceAndBranches();
    explicitWidthWave();
    curveInterpolation();
    constantInternalKeyBoundary();
    narrowProfileAndBoundaries();
    invalidInputsAndThresholds();
    limitsAndOverflow();
}
