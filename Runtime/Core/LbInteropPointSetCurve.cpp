#include "LbInteropInternal.h"
#include "liberafx/LbPointSet.h"
#include <cstring>
#include <new>
#include <vector>

using namespace liberafx::interop_detail;

// #105: the editor's curve viewer draws what Core evaluates (LbPointSetCurve.cpp).
LiberaResult LIBERA_INTEROP_CALL libera_point_set_curve_preview(
    const float* knots, uint32_t count, uint32_t type, uint32_t closed, float* samples, uint32_t capacity, uint32_t* floats)
{
    using namespace liberafx::point_set;
    if (!knots || !floats || count < 2 || count > kMaxCurveKnots || type > 1) return LIBERA_INVALID_ARGUMENT;
    constexpr auto sampleFloats = 14u;
    const auto segments = closed ? count : count - 1;
    const auto needed = static_cast<std::uint64_t>(segments) * (kCurveSteps + 1) * sampleFloats;
    if (needed > UINT32_MAX) return LIBERA_INVALID_ARGUMENT;
    *floats = static_cast<uint32_t>(needed);
    if (!samples || capacity < needed) return LIBERA_INSUFFICIENT_WORK;
    try
    {
        auto parsed = std::vector<CurveKnot>(count);
        for (auto k = 0u; k < count; ++k) std::memcpy(&parsed[k], knots + std::size_t{k} * 16, sizeof(float) * 16);
        PointSet set;
        if (const auto result = set.configureCurve(parsed.data(), count, static_cast<CurveType>(type), closed != 0); result != liberafx::Result::Ok)
            return toLiberaResult(result);
        auto* out = samples;
        for (auto s = 0u; s < segments; ++s)
            for (auto j = 0u; j <= kCurveSteps; ++j)
            {
                CurveFrame frame;
                if (const auto result = set.curveFrame(Location{0, Domain::Primitive, s, static_cast<float>(j) / kCurveSteps, 0}, frame);
                    result != liberafx::Result::Ok)
                    return toLiberaResult(result);
                for (const auto* lanes : {frame.position, frame.normal, frame.tangent, frame.binormal})
                    for (auto lane = 0u; lane < 3; ++lane) *out++ = static_cast<float>(lanes[lane]);
                *out++ = static_cast<float>(frame.length);
                *out++ = static_cast<float>(frame.curveU);
            }
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}
