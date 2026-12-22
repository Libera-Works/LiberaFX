#include "liberafx/engine/Renderer/LbRibbonProfile.h"
#include "../../Math/LbDeterministicMath.h"
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cstdint>
#include <limits>

namespace liberafx::topology {
namespace ribbon_profile {

constexpr auto defaultWeight = 1.0 / 3.0;

auto validateSampling(RibbonProfileSampling sampling) noexcept -> Result
{
    if (sampling.minimumSegmentsPerEdge == 0) return Result::InvalidArgument;
    if (!std::isfinite(sampling.maxNormalizedStep) || !std::isfinite(sampling.effectTime))
        return Result::NonFinite;
    return sampling.maxNormalizedStep > 0 && sampling.maxNormalizedStep <= 1
        ? Result::Ok : Result::InvalidArgument;
}

auto validFloat(double value) noexcept -> bool
{
    return std::isfinite(value) && std::abs(value) <= FLT_MAX;
}

auto overlap(const void* a, std::size_t aCount, std::size_t aSize,
    const void* b, std::size_t bCount, std::size_t bSize) noexcept -> bool
{
    if (!aCount || !bCount) return false;
    auto max = (std::numeric_limits<std::uintptr_t>::max)();
    if (aCount > max / aSize || bCount > max / bSize) return true;
    auto aStart = reinterpret_cast<std::uintptr_t>(a);
    auto bStart = reinterpret_cast<std::uintptr_t>(b);
    auto aBytes = aCount * aSize;
    auto bBytes = bCount * bSize;
    if (aBytes > max - aStart || bBytes > max - bStart) return true;
    return aStart < bStart + bBytes && bStart < aStart + aBytes;
}

auto distance(const LiberaRibbonPoint& a, const LiberaRibbonPoint& b) noexcept -> double
{
    auto x = static_cast<double>(a.x) - b.x;
    auto y = static_cast<double>(a.y) - b.y;
    auto z = static_cast<double>(a.z) - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

auto validateCurve(RibbonProfile profile) noexcept -> Result
{
    if (!profile.keys || profile.keyCount == 0 || profile.keyCount > 10000)
        return Result::InvalidArgument;
    auto previous = -1.0;
    for (auto i = std::size_t{}; i < profile.keyCount; ++i)
    {
        const auto& k = profile.keys[i];
        if (!std::isfinite(k.distance) || !std::isfinite(k.value) ||
            !std::isfinite(k.inSlope) || !std::isfinite(k.outSlope) ||
            !std::isfinite(k.inWeight) || !std::isfinite(k.outWeight))
            return Result::NonFinite;
        if (k.distance < 0 || k.distance > 1 || k.distance <= previous ||
            k.value < 0 || k.value > 1e6 || std::abs(k.inSlope) > 1e6 ||
            std::abs(k.outSlope) > 1e6 || k.inWeight < 0.01 || k.inWeight > 0.99 ||
            k.outWeight < 0.01 || k.outWeight > 0.99 ||
            static_cast<std::uint32_t>(k.interpolation) > 2)
            return Result::InvalidArgument;
        previous = k.distance;
    }
    return Result::Ok;
}

// Mirrors FCurve.Evaluate, including its 8-iteration weighted solver and
// exact-key Constant behavior. Do not substitute the existing GPU LUT.
auto evaluate(RibbonProfile profile, double t) noexcept -> double
{
    const auto* keys = profile.keys;
    if (t <= keys[0].distance) return keys[0].value;
    if (t >= keys[profile.keyCount - 1].distance) return keys[profile.keyCount - 1].value;
    auto low = std::size_t{};
    auto high = profile.keyCount - 1;
    while (high - low > 1)
    {
        auto middle = low + (high - low) / 2;
        if (t <= keys[middle].distance) high = middle;
        else low = middle;
    }
    const auto& a = keys[low];
    const auto& b = keys[high];
    auto span = b.distance - a.distance;
    auto x = (t - a.distance) / span;
    if (a.interpolation == RibbonProfileInterpolation::Constant)
        return t < b.distance ? a.value : b.value;
    if (a.interpolation == RibbonProfileInterpolation::Linear)
        return a.value + (b.value - a.value) * x;
    if (std::abs(a.outWeight - defaultWeight) < 1e-9 &&
        std::abs(b.inWeight - defaultWeight) < 1e-9)
    {
        return (2*x*x*x - 3*x*x + 1)*a.value + (x*x*x - 2*x*x + x)*span*a.outSlope +
            (-2*x*x*x + 3*x*x)*b.value + (x*x*x - x*x)*span*b.inSlope;
    }
    auto w0 = a.outWeight;
    auto w1 = b.inWeight;
    auto x1 = w0;
    auto x2 = 1.0 - w1;
    auto lo = 0.0;
    auto hi = 1.0;
    auto u = x;
    for (auto iter = 0; iter < 8; ++iter)
    {
        auto inv = 1.0 - u;
        auto bx = 3*inv*inv*u*x1 + 3*inv*u*u*x2 + u*u*u;
        auto err = bx - x;
        if (std::abs(err) < 1e-9) break;
        if (err < 0) lo = u; else hi = u;
        auto dx = 3*inv*inv*x1 + 6*inv*u*(x2-x1) + 3*u*u*(1.0-x2);
        auto next = dx > 1e-9 ? u - err / dx : (lo + hi) * 0.5;
        u = next > lo && next < hi ? next : (lo + hi) * 0.5;
    }
    auto inv = 1.0 - u;
    auto y1 = a.value + w0 * span * a.outSlope;
    auto y2 = b.value - w1 * span * b.inSlope;
    return inv*inv*inv*a.value + 3*inv*inv*u*y1 + 3*inv*u*u*y2 + u*u*u*b.value;
}

auto segments(double edgeLength, double total, RibbonProfileSampling sampling) noexcept -> double
{
    return (std::max)(static_cast<double>(sampling.minimumSegmentsPerEdge),
        std::ceil((edgeLength / total) / sampling.maxNormalizedStep));
}

auto lerp(float a, float b, double t) noexcept -> double
{
    if (t == 0) return a;
    if (t == 1) return b;
    return static_cast<double>(a) + (static_cast<double>(b) - a) * t;
}

}

Result validateRibbonProfile(RibbonProfile profile, RibbonProfileSampling sampling,
    RibbonProfileDiagnostic& diagnostic) noexcept
{
    diagnostic = RibbonProfileDiagnostic::None;
    auto samplingResult = ribbon_profile::validateSampling(sampling);
    if (samplingResult != Result::Ok) return samplingResult;
    auto result = ribbon_profile::validateCurve(profile);
    if (result != Result::Ok)
        diagnostic = RibbonProfileDiagnostic::Curve;
    return result;
}

Result validateRibbonWidthWave(RibbonWidthWave wave) noexcept
{
    if (!std::isfinite(wave.amplitude) || !std::isfinite(wave.distanceCycles) ||
        !std::isfinite(wave.cyclesPerSecond) || !std::isfinite(wave.phaseCycles))
    {
        return Result::NonFinite;
    }
    if (wave.amplitude < 0 || wave.amplitude > 1 || wave.distanceCycles < 0 ||
        wave.distanceCycles > 2 || std::abs(wave.cyclesPerSecond) > 10 ||
        wave.phaseCycles < 0 || wave.phaseCycles > 1)
    {
        return Result::InvalidArgument;
    }
    return Result::Ok;
}

static Result prepareRibbonProfileImpl(const LiberaRibbonPoint* points, std::size_t pointCount,
    RibbonProfile profile, RibbonProfileSampling sampling, LiberaRibbonPoint* output,
    std::size_t outputCapacity, std::size_t& written, RibbonProfileDiagnostic& diagnostic,
    const RibbonWidthWave* wave) noexcept
{
    using namespace ribbon_profile;
    written = 0;
    diagnostic = RibbonProfileDiagnostic::None;
    if (!points || pointCount < 2 || (outputCapacity && !output) ||
        sampling.minimumSegmentsPerEdge == 0)
        return Result::InvalidArgument;
    if (pointCount > LIBERA_RIBBON_MAX_POINTS)
    {
        diagnostic = RibbonProfileDiagnostic::TooManyPoints;
        return Result::InvalidArgument;
    }
    auto samplingResult = validateSampling(sampling);
    if (samplingResult != Result::Ok) return samplingResult;
    if (wave)
    {
        const auto waveStatus = validateRibbonWidthWave(*wave);
        if (waveStatus != Result::Ok)
        {
            diagnostic = RibbonProfileDiagnostic::Sample;
            return waveStatus;
        }
    }
    if (!profile.keys || profile.keyCount == 0 || profile.keyCount > 10000)
    {
        diagnostic = RibbonProfileDiagnostic::Curve;
        return Result::InvalidArgument;
    }
    if (overlap(points, pointCount, sizeof(*points), profile.keys, profile.keyCount, sizeof(*profile.keys)) ||
        overlap(points, pointCount, sizeof(*points), output, outputCapacity, sizeof(*output)) ||
        overlap(profile.keys, profile.keyCount, sizeof(*profile.keys), output, outputCapacity, sizeof(*output)))
        return Result::InvalidArgument;
    auto result = validateCurve(profile);
    if (result != Result::Ok)
    {
        diagnostic = RibbonProfileDiagnostic::Curve;
        return result;
    }

    auto total = 0.0;
    for (auto i = std::size_t{}; i < pointCount; ++i)
    {
        const auto& p = points[i];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
            !std::isfinite(p.width) || !std::isfinite(p.r) || !std::isfinite(p.g) ||
            !std::isfinite(p.b) || !std::isfinite(p.a))
        {
            diagnostic = RibbonProfileDiagnostic::Point;
            return Result::NonFinite;
        }
        if (p.width < 0)
        {
            diagnostic = RibbonProfileDiagnostic::Point;
            return Result::InvalidArgument;
        }
        if (i)
        {
            auto d = distance(points[i - 1], p);
            if (d <= 1e-6)
            {
                diagnostic = RibbonProfileDiagnostic::CollapsedPosition;
                return Result::InvalidArgument;
            }
            total += d;
        }
    }
    auto required = std::size_t{1};
    for (auto i = std::size_t{1}; i < pointCount; ++i)
    {
        auto n = segments(distance(points[i - 1], points[i]), total, sampling);
        if (!std::isfinite(n) || n > LIBERA_RIBBON_MAX_POINTS - required)
        {
            diagnostic = RibbonProfileDiagnostic::TooManyPoints;
            return Result::InvalidArgument;
        }
        required += static_cast<std::size_t>(n);
    }

    auto temporalCycles = 0.0;
    if (wave && wave->cyclesPerSecond != 0)
    {
        const auto period = 1.0 / std::abs(wave->cyclesPerSecond);
        // Avoid overflow in time*rate and keep large finite times bounded.
        temporalCycles = std::isfinite(period)
            ? std::fmod(sampling.effectTime, period) * wave->cyclesPerSecond
            : sampling.effectTime * wave->cyclesPerSecond;
    }
    // Validate all output first, including float-rounded adjacent positions.
    // Only the second pass writes, so capacity and numerical errors are atomic.
    for (auto pass = 0; pass < 2; ++pass)
    {
        auto count = std::size_t{};
        auto previous = LiberaRibbonPoint{};
        auto travelled = 0.0;
        for (auto edge = std::size_t{1}; edge < pointCount; ++edge)
        {
            const auto& a = points[edge - 1];
            const auto& b = points[edge];
            auto edgeLength = distance(a, b);
            auto n = static_cast<std::size_t>(segments(edgeLength, total, sampling));
            for (auto j = edge == 1 ? std::size_t{} : std::size_t{1}; j <= n; ++j)
            {
                auto t = static_cast<double>(j) / static_cast<double>(n);
                auto pathT = edge == 1 && j == 0 ? 0.0 :
                    edge == pointCount - 1 && j == n ? 1.0 : (travelled + edgeLength * t) / total;
                auto factor = (std::max)(0.0, evaluate(profile, pathT));
                if (wave)
                {
                    constexpr auto twoPi = 6.283185307179586476925286766559;
                    const auto cycles = std::fmod(wave->distanceCycles * pathT -
                        temporalCycles + wave->phaseCycles, 1.0);
                    factor *= (std::max)(0.0, 1.0 + wave->amplitude * liberafx::math::deterministic::sin(twoPi * cycles));
                }
                auto x = lerp(a.x, b.x, t);
                auto y = lerp(a.y, b.y, t);
                auto z = lerp(a.z, b.z, t);
                auto width = lerp(a.width, b.width, t) * factor;
                auto r = lerp(a.r, b.r, t);
                auto g = lerp(a.g, b.g, t);
                auto blue = lerp(a.b, b.b, t);
                auto alpha = lerp(a.a, b.a, t);
                if (!validFloat(x) || !validFloat(y) || !validFloat(z) || !validFloat(width) ||
                    !validFloat(r) || !validFloat(g) || !validFloat(blue) || !validFloat(alpha))
                {
                    diagnostic = RibbonProfileDiagnostic::Sample;
                    return Result::ArithmeticOverflow;
                }
                auto point = LiberaRibbonPoint{static_cast<float>(x), static_cast<float>(y),
                    static_cast<float>(z), static_cast<float>(width), static_cast<float>(r),
                    static_cast<float>(g), static_cast<float>(blue), static_cast<float>(alpha)};
                if (count && distance(previous, point) <= 1e-6)
                {
                    diagnostic = RibbonProfileDiagnostic::CollapsedPosition;
                    return Result::InvalidArgument;
                }
                if (pass) output[count] = point;
                previous = point;
                ++count;
            }
            travelled += edgeLength;
        }
        if (pass == 0 && outputCapacity < required)
        {
            written = required;
            return Result::InsufficientWork;
        }
    }
    written = required;
    return Result::Ok;
}

Result prepareRibbonProfile(const LiberaRibbonPoint* points, std::size_t pointCount,
    RibbonProfile profile, RibbonProfileSampling sampling, LiberaRibbonPoint* output,
    std::size_t outputCapacity, std::size_t& written, RibbonProfileDiagnostic& diagnostic) noexcept
{
    return prepareRibbonProfileImpl(points, pointCount, profile, sampling, output,
        outputCapacity, written, diagnostic, nullptr);
}

Result prepareRibbonProfile(const LiberaRibbonPoint* points, std::size_t pointCount,
    RibbonProfile profile, RibbonProfileSampling sampling, RibbonWidthWave wave,
    LiberaRibbonPoint* output, std::size_t outputCapacity,
    std::size_t& written, RibbonProfileDiagnostic& diagnostic) noexcept
{
    return prepareRibbonProfileImpl(points, pointCount, profile, sampling, output,
        outputCapacity, written, diagnostic, &wave);
}

}
