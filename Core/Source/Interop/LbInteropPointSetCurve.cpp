#include "LbInteropInternal.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "../PointSets/LbPointRule.h"
#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <new>
#include <vector>

using namespace liberafx::interop_detail;

// #105: the editor's curve viewer draws what Core evaluates (LbPointSetCurve.cpp).
LiberaResult LIBERA_INTEROP_CALL libera_point_set_curve_preview(
    const float* knots, uint32_t count, uint32_t type, uint32_t closed, float* samples, uint32_t capacity, uint32_t* floats)
{
    using namespace liberafx::point_set;
    if (!knots || !floats || count < 2 || count > kLbMaxCurveKnots || type > 1) return LIBERA_INVALID_ARGUMENT;
    constexpr auto sampleFloats = 14u;
    const auto segments = closed ? count : count - 1;
    const auto needed = static_cast<std::uint64_t>(segments) * (kLbCurveSteps + 1) * sampleFloats;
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
            for (auto j = 0u; j <= kLbCurveSteps; ++j)
            {
                CurveFrame frame;
                if (const auto result = set.curveFrame(Location{0, Domain::Primitive, s, static_cast<float>(j) / kLbCurveSteps, 0}, frame);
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

LiberaResult LIBERA_INTEROP_CALL libera_point_set_curve_handles(float* knots, uint32_t count, uint32_t closed)
{
    using namespace liberafx::point_set;
    if (!knots || count < 2 || count > kLbMaxCurveKnots || closed > 1) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto parsed = std::vector<CurveKnot>(count);
        static_assert(sizeof(CurveKnot) == sizeof(float) * 16);
        std::memcpy(parsed.data(), knots, sizeof(CurveKnot) * count);
        const auto result = smoothHandles(parsed.data(), count, closed != 0);
        if (result == liberafx::Result::Ok) std::memcpy(knots, parsed.data(), sizeof(CurveKnot) * count);
        return toLiberaResult(result);
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

// #106: the editor's Point Set viewer shows the colours and the Normals (#491) that a Point Attributes rule gives (LbPointRule.cpp).
LiberaResult LIBERA_INTEROP_CALL libera_point_set_attributes_preview(
    const uint8_t* rule, uint32_t ruleBytes, const float* vertices, uint32_t count, float* colors, float* normals)
{
    if (!rule || ruleBytes == 0 || (count && (!vertices || !colors))) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto loaded = liberafx::point_rule::load(rule, ruleBytes);
        if (!loaded) return LIBERA_INVALID_BINARY;
        return liberafx::point_rule::run(*loaded, vertices, count, colors, nullptr, normals) ? LIBERA_OK : LIBERA_INVALID_BINARY;
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

static_assert(static_cast<std::uint32_t>(liberafx::geometry_plan::FillProblem::NotCurves) == LIBERA_FILL_NOT_CURVES &&
    static_cast<std::uint32_t>(liberafx::geometry_plan::FillProblem::NoSurface) == LIBERA_FILL_NO_SURFACE, "the same numbers in C");

LiberaResult LIBERA_INTEROP_CALL libera_point_set_fill_preview(
    const float* knots, uint32_t count, const uint32_t* stripKnots, const uint8_t* stripFlags, uint32_t strips,
    uint32_t type, uint32_t everyInnerLine, float precision, float distance, uint32_t* outResult)
{
    using namespace liberafx;
    if (!knots || !stripKnots || !stripFlags || !outResult || type > 1 || strips == 0 || strips > point_set::kLbMaxStrips || count > point_set::kLbMaxCurveKnots)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    try
    {
        auto closed = std::vector<std::uint8_t>{};
        auto parts = point_set::CurveParts{};
        auto own = std::uint64_t{};
        for (auto strip = 0u; strip < strips; ++strip)
        {
            own += stripKnots[strip];
            closed.push_back(stripFlags[strip] & LIBERA_FILL_STRIP_CLOSED);
            if ((stripFlags[strip] & LIBERA_FILL_STRIP_PART) != 0)
            {
                parts.first.push_back(strip);
            }
        }
        if (own != count)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        auto parsed = std::vector<point_set::CurveKnot>(count);
        std::memcpy(parsed.data(), knots, parsed.size() * sizeof(point_set::CurveKnot));
        auto lines = point_set::PointSet{};
        auto made = lines.configureCurves(parsed.data(), stripKnots, closed.data(), strips, static_cast<point_set::CurveType>(type));
        if (made == Result::Ok && !parts.first.empty())
        {
            parts.first.push_back(strips);
            made = lines.setCurveParts(std::move(parts));
        }
        if (made != Result::Ok)
        {
            return toLiberaResult(made);
        }
        auto rule = geometry_plan::MeshRule{};
        rule.fill = 1;
        rule.everyInnerLine = everyInnerLine != 0 ? 1 : 0;
        rule.precision = precision;
        rule.distance = distance;
        auto mesh = std::shared_ptr<const point_set::PointSet>{};
        auto notes = geometry_plan::FillNotes{};
        const auto status = geometry_plan::fillCurves(lines, rule, mesh, notes);
        if (status != Result::Ok && notes.problem == geometry_plan::FillProblem::None)
        {
            return toLiberaResult(status);
        }
        const std::uint32_t result[]{static_cast<std::uint32_t>(notes.problem), notes.openLines, notes.hiddenLines,
            mesh ? mesh->count(point_set::Domain::Point) : 0, mesh ? mesh->count(point_set::Domain::Primitive) : 0};
        std::copy(std::begin(result), std::end(result), outResult);
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
}
