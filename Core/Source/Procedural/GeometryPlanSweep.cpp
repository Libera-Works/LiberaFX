#include "GeometryPlanInternal.h"
#include "../Math/LbDeterministicMath.h"

// Sweep: a cross-section along a path. The path is a curve set, like a spline Point Set, so its rings stand at equal
// distances and in frames that do not roll. docs/design/geometry-plan.md has the rules.
namespace liberafx::geometry_plan {

static constexpr auto kLbSweepTurn = 2 * 3.14159265358979323846;
static constexpr auto kLbSweepOnAxis = 1.e-5; // a point of a profile that is nearer to the axis (metres, or part of the radius) is on it
static constexpr std::uint32_t kLbSweepTurnKnots = 8; // a turn; GeometryPlanSweepTests.cpp has how far that is from a circle

static auto inRange(const float* values, std::uint32_t count, float minimum, float maximum) -> bool
{
    return std::all_of(values, values + count, [=](float value) { return value >= minimum && value <= maximum; }); // not NaN
}

// The path is the profile, and turns round +Y.
static auto revolves(const SweepRule& rule) -> bool
{
    return rule.section >= SweepSection::Revolve;
}

static auto hasLength(const SweepRule& rule) -> bool
{
    switch (rule.path)
    {
    case SweepPath::Line: return rule.length > 0;
    case SweepPath::Circle: return rule.pathRadius[0] > 0;
    case SweepPath::Given: return true;
    case SweepPath::Flat: return rule.pathRadius[0] != rule.pathRadius[1];
    default:
        return rule.length > 0 || rule.pathRadius[0] != rule.pathRadius[1] || (rule.pathRadius[0] > 0 && rule.turns != 0);
    }
}

auto validSweep(const SweepRule& rule) -> bool
{
    const auto fixedPart = (rule.animated & 2u) == 0;
    const auto given = rule.path == SweepPath::Given;
    const auto outside = given ? 1u : 0u;
    const auto flat = rule.path == SweepPath::Flat;
    const auto turned = rule.path != SweepPath::Circle && rule.path != SweepPath::Helix;
    return rule.path <= SweepPath::Flat && (revolves(rule) ? turned : !flat) && rule.slot < (given ? kLbMaxGeometryPointSets : 1) && rule.closed <= outside * rule.strips &&
        rule.corners <= outside * point_set::kLbMaxCurveKnots && rule.moving <= outside &&
        rule.columns <= (given && rule.moving == 0 ? point_set::kLbMaxUserColumns : 0) && rule.strips >= 1 && rule.strips <= (given && rule.moving == 0 ? point_set::kLbMaxStrips : 1) &&
        rule.section <= SweepSection::RevolveInside &&
        rule.segments >= 1 && rule.segments <= kLbMaxSweepSegments && rule.sides <= kLbMaxSweepSides &&
        rule.sides >= (rule.section == SweepSection::Strip ? 1u : 3u) &&
        rule.capped <= 1 && rule.tile <= 1 && rule.animated <= 3 &&
        inRange(&rule.length, 1, 0, 10000) && inRange(rule.pathRadius, 2, 0, 10000) && inRange(&rule.turns, 1, -64, 64) &&
        rule.sweepDegrees > 0 && rule.sweepDegrees <= 360 && rule.tileLength > 0 && rule.tileLength <= 10000 &&
        inRange(rule.values, 4, -model::kLbMaximumCoordinate, model::kLbMaximumCoordinate) &&
        inRange(rule.radiusCurve, kLbSweepCurveSamples, flat ? -10000.0f : 0.0f, 10000) &&
        inRange(rule.twistCurve, kLbSweepCurveSamples, -10000, 10000) &&
        ((rule.animated & 1u) != 0 || flat || rule.values[0] >= 0) &&
        (!fixedPart || (rule.values[2] >= 0 && rule.values[3] <= 1 && rule.values[2] < rule.values[3])) && hasLength(rule);
}

static auto closedPath(const SweepRule& rule) -> bool
{
    return rule.path == SweepPath::Circle || rule.closed != 0;
}

static auto fullRound(const SweepRule& rule) -> bool
{
    return rule.section != SweepSection::Strip && rule.sweepDegrees == 360;
}

// How many sides the last ring is turned against the first one when the two are the same points; -1: the ends are open.
static auto meetingShift(const SweepRule& rule) -> std::int32_t
{
    constexpr auto last = kLbSweepCurveSamples - 1;
    if (!closedPath(rule) || (rule.animated & 2u) != 0 || rule.values[2] != 0 || rule.values[3] != 1 ||
        rule.radiusCurve[0] != rule.radiusCurve[last])
    {
        return -1;
    }
    const auto turn = double{rule.twistCurve[last]} - rule.twistCurve[0];
    if ((rule.animated & 1u) != 0 && turn != 0)
    {
        return -1;
    }
    const auto sides = static_cast<std::int64_t>(rule.sides);
    const auto steps = turn * rule.values[1] * (fullRound(rule) ? static_cast<double>(sides) : 1.0) / 360;
    const auto whole = std::nearbyint(steps);
    if (std::abs(steps - whole) > 1.e-4)
    {
        return -1;
    }
    return fullRound(rule) ? static_cast<std::int32_t>(((static_cast<std::int64_t>(whole) % sides) + sides) % sides) : 0;
}

static auto hasCaps(const SweepRule& rule) -> bool
{
    return rule.capped != 0 && rule.path != SweepPath::Flat && fullRound(rule) && meetingShift(rule) < 0;
}

static auto columnsOf(const SweepRule& rule) -> std::uint32_t
{
    return fullRound(rule) ? rule.sides : rule.sides + 1;
}

// A curve of the set has knots or is empty, which makes nothing.
static auto filled(const point_set::PointSet& path, std::uint32_t strip) -> bool
{
    const auto* strips = path.strips();
    return strips == nullptr || strips->first[strip] != strips->first[strip + 1];
}

// The knots between the ends of a curve that have a ring of their own, in their order: run(corner). A moving curve has a list
// of them, so that no ring jumps while it bends.
template <typename Run>
static void eachCorner(const SweepRule& rule, const point_set::PointSet& path, std::uint32_t strip, const GivenPoints& given, const Run& run)
{
    auto corner = point_set::CurveCorner{};
    if (rule.moving != 0)
    {
        for (const auto knot : given.corners)
        {
            if (path.curveCorner(strip, knot, corner))
            {
                run(corner);
            }
        }
        return;
    }
    for (auto knot = 1u; knot < path.curveKnots(strip); ++knot)
    {
        if (path.curveCorner(strip, knot, corner) && corner.sharp())
        {
            run(corner);
        }
    }
}

static auto cornersOf(const point_set::PointSet& path, std::uint32_t strip) -> std::uint32_t
{
    auto count = 0u;
    eachCorner({}, path, strip, {}, [&](const point_set::CurveCorner&) { ++count; });
    return count;
}

Result describeCurves(const point_set::PointSet& set, SweepRule& rule) noexcept
{
    if (!set.curve())
    {
        return Result::InvalidArgument;
    }
    rule.strips = 1;
    rule.closed = set.curveClosed() ? 1 : 0;
    rule.corners = cornersOf(set, 0);
    rule.columns = 0;
    if (rule.moving == 0 && set.curveParts() != nullptr)
    {
        for (const auto& column : set.curveParts()->columns)
        {
            rule.columns = std::max(rule.columns, column.column + 1);
        }
    }
    if (rule.moving == 0 && set.strips() != nullptr)
    {
        rule.strips = rule.closed = rule.corners = 0;
        for (auto strip = 0u; strip < set.stripCount(); ++strip)
        {
            rule.strips += filled(set, strip) ? 1 : 0;
            rule.closed += filled(set, strip) && set.curveClosed(strip) ? 1 : 0;
            rule.corners += cornersOf(set, strip);
        }
    }
    return Result::Ok;
}

// The rule of one curve out of several.
static auto oneOf(const SweepRule& rule, bool closed, std::uint32_t corners) -> SweepRule
{
    auto out = rule;
    out.strips = 1;
    out.closed = closed ? 1 : 0;
    out.corners = corners;
    return out;
}

// The parts between the rings of one curve.
static auto partsOf(const SweepRule& rule) -> std::uint32_t
{
    return rule.segments + rule.corners;
}

// The rings stand on the whole path, and Start and End cut them: they may change, and a corner stays where it is.
static auto cutsRings(const SweepRule& rule) -> bool
{
    return rule.corners != 0 && (rule.animated & 2u) != 0;
}

auto sweepMovingRings(const Step& step) -> std::uint32_t
{
    const auto& rule = step.sweep;
    const auto ownLengths = rule.tile != 0 && (step.varies & 12u) != 0; // each curve shows another part of its texture
    return cutsRings(rule) || ownLengths || (rule.corners != 0 && rule.moving != 0) ? (rule.segments + 1) * rule.strips + rule.corners : 0;
}

static auto curveCounts(const SweepRule& rule) -> model::MeshCounts
{
    const auto u = std::uint64_t{rule.sides}, v = std::uint64_t{partsOf(rule)};
    const auto caps = hasCaps(rule) ? 2u : 0u;
    auto out = model::MeshCounts{};
    out.vertices = (u + 1) * (v + 1) + caps * (u + 2);
    out.triangles = 2 * u * v + caps * u;
    out.edges = 3 * u * v + u + v + caps * (2 * u + 1);
    out.boundary = 2 * (u + v) + caps * (u + 2);
    out.places = columnsOf(rule) * (meetingShift(rule) < 0 ? v + 1 : v) + caps;
    return out;
}

auto sweepCounts(const SweepRule& rule) -> model::MeshCounts
{
    if (rule.strips == 1)
    {
        return curveCounts(rule);
    }
    const auto open = curveCounts(oneOf(rule, false, 0)), closed = curveCounts(oneOf(rule, true, 0));
    const auto longer = curveCounts(oneOf(rule, false, 1)); // each corner adds as much
    const auto sum = [&](std::uint64_t model::MeshCounts::* member)
    {
        return open.*member * (rule.strips - rule.closed) + closed.*member * rule.closed + (longer.*member - open.*member) * rule.corners;
    };
    auto out = model::MeshCounts{};
    out.vertices = sum(&model::MeshCounts::vertices);
    out.triangles = sum(&model::MeshCounts::triangles);
    out.edges = sum(&model::MeshCounts::edges);
    out.boundary = sum(&model::MeshCounts::boundary);
    out.places = sum(&model::MeshCounts::places);
    return out;
}

// Calls run(rule of the curve, its strip, its first vertex) for each curve of the path that has knots. No memory is taken.
template <typename Run>
static void eachCurve(const SweepRule& rule, const point_set::PointSet& path, const CurveValues& own, const Run& run)
{
    auto first = 0u, number = 0u;
    for (auto strip = 0u, left = rule.strips; strip < path.stripCount() && left != 0; ++strip)
    {
        if (!filled(path, strip))
        {
            continue;
        }
        auto one = rule.strips == 1 ? rule : oneOf(rule, path.curveClosed(strip), cornersOf(path, strip));
        for (auto value = 0u; own.rows != nullptr && value < 4; ++value)
        {
            one.values[value] = has(own.varies, value) ? own.rows[std::size_t{own.rowOf[number]} * 16 + value] : one.values[value];
        }
        ++number;
        run(one, strip, first);
        first += static_cast<std::uint32_t>(curveCounts(one).vertices);
        --left;
    }
}

// Calls run(number, place on the curve, how far it is between the first and the last ring, corner or null) for each ring of a
// curve. Between two corners the rings stand at equal distances, more of them on a longer part. No memory is taken.
template <typename Run>
static void eachRing(const SweepRule& one, bool cut, const point_set::PointSet& path, std::uint32_t strip, const GivenPoints& given,
    const Run& run)
{
    const auto start = std::clamp(double{one.values[2]}, 0.0, 1.0);
    const auto end = std::max(start, std::clamp(double{one.values[3]}, 0.0, 1.0));
    const auto parts = partsOf(one);
    auto closing = point_set::CurveCorner{};
    const auto meets = start == 0 && end == 1 && path.curveClosed(strip) && path.curveCorner(strip, 0, closing) && closing.sharp();
    const auto* ends = meets ? &closing : nullptr;
    if (one.corners == 0 && !cut)
    {
        for (auto y = 0u; y <= parts; ++y)
        {
            const auto last = y == parts;
            run(y, last ? end : start + (end - start) * y / parts, static_cast<double>(y) / parts, y == 0 || last ? ends : nullptr);
        }
        return;
    }
    const auto low = cut ? 0.0 : start, high = cut ? 1.0 : end;
    const auto inside = [&](double u) { return u > low && u < high; };
    auto spans = 1u;
    eachCorner(one, path, strip, given, [&](const point_set::CurveCorner& corner) { spans += inside(corner.u) ? 1 : 0; });
    // Every part between two corners has one segment, and the others are dealt out by length.
    const auto others = static_cast<double>(parts - spans);
    auto from = low;
    auto y = 0u, dealt = 0u;
    const auto ring = [&](double u, const point_set::CurveCorner* corner)
    {
        const auto place = std::clamp(u, start, end);
        run(y++, place, high > low ? (u - low) / (high - low) : 0.0, corner == ends || (u > start && u < end) ? corner : nullptr);
    };
    const auto span = [&](double to, const point_set::CurveCorner* corner)
    {
        const auto all = high > low ? static_cast<std::uint32_t>(others * ((to - low) / (high - low)) + .5) : corner == ends ? parts - spans : 0;
        const auto count = 1 + all - dealt;
        for (auto i = 1u; i < count; ++i)
        {
            ring(from + (to - from) * i / count, nullptr);
        }
        ring(to, corner);
        dealt = all;
        from = to;
    };
    ring(low, ends);
    eachCorner(one, path, strip, given, [&](const point_set::CurveCorner& corner)
    {
        if (inside(corner.u))
        {
            span(corner.u, &corner);
        }
    });
    span(high, ends);
}

void holdCorners(const SweepRule& rule, GivenPoints& given)
{
    const auto knots = given.curve->curveKnots();
    if (rule.corners == 0 || knots == given.knots)
    {
        return;
    }
    given.knots = knots;
    given.corners.clear();
    auto corner = point_set::CurveCorner{};
    for (auto knot = 1u; knot < knots && given.corners.size() < rule.corners; ++knot)
    {
        if (given.curve->curveCorner(0, knot, corner) && corner.sharp())
        {
            given.corners.push_back(knot);
        }
    }
}

static auto segmentsOfPath(const SweepRule& rule) -> std::uint32_t
{
    const auto turns = rule.path == SweepPath::Circle ? 1.0f : rule.turns;
    return rule.path != SweepPath::Circle && rule.path != SweepPath::Helix ? 1 :
        std::max(1u, static_cast<std::uint32_t>(std::ceil(std::abs(turns) * kLbSweepTurnKnots)));
}

auto sweepPathBytes(const SweepRule& rule) -> std::uint64_t
{
    if (rule.path == SweepPath::Given && rule.moving == 0)
    {
        return sizeof(point_set::PointSet) + 64; // the Point Set owns its curve
    }
    const auto segments = std::uint64_t{segmentsOfPath(rule)};
    // Four controls, the table of steps, its length; a knot's columns, rolls and scale.
    return segments * (12 * sizeof(double) + (point_set::kLbCurveSteps + 1) * 4 * sizeof(float) + sizeof(double) + 12) +
        (segments + 1) * (20 * sizeof(float) + 5 * sizeof(double)) + 1024;
}

static auto knotsOf(const SweepRule& rule) -> std::vector<point_set::CurveKnot>
{
    const auto segments = segmentsOfPath(rule);
    auto still = point_set::CurveKnot{};
    std::fill_n(still.scale, 3, 1.0f);
    auto knots = std::vector<point_set::CurveKnot>(rule.path == SweepPath::Circle ? segments : segments + 1, still);
    if (rule.path == SweepPath::Line || rule.path == SweepPath::Given)
    {
        const auto length = rule.path == SweepPath::Line ? rule.length : 1.0f; // a moving curve: until the first evaluate
        knots[0].leave[1] = length / 3;
        knots[1].arrive[1] = -length / 3;
        knots[1].position[1] = length;
        knots[0].up[2] = knots[1].up[2] = 1; // a Strip faces +Z, as the Plane shape does
        return knots;
    }
    if (rule.path == SweepPath::Flat)
    {
        const auto from = rule.pathRadius[0], third = (rule.pathRadius[1] - from) / 3;
        knots[0].position[0] = from;
        knots[1].position[0] = rule.pathRadius[1];
        knots[0].leave[0] = third;
        knots[1].arrive[0] = -third;
        knots[0].up[1] = knots[1].up[1] = 1;
        return knots;
    }
    const auto circle = rule.path == SweepPath::Circle;
    const auto turns = circle ? 1.0 : double{rule.turns}, height = circle ? 0.0 : double{rule.length};
    const auto from = double{rule.pathRadius[0]}, grow = circle ? 0.0 : rule.pathRadius[1] - from;
    const auto step = kLbSweepTurn * turns / segments;
    // The handles that bring the middle of a segment onto the circle: 4/3 tan(step / 4) instead of step / 3.
    const auto quarter = step / 4;
    const auto round = std::abs(step) > 1.e-9 ?
        math::deterministic::sin(quarter) / math::deterministic::cos(quarter) / quarter : 1.0;
    for (auto i = std::size_t{}; i < knots.size(); ++i)
    {
        auto& knot = knots[i];
        const auto part = static_cast<double>(i) / segments, radius = from + grow * part;
        const auto c = math::deterministic::cos(step * static_cast<double>(i)), s = math::deterministic::sin(step * static_cast<double>(i));
        const double position[3]{radius * c, height * part, radius * s};
        const double handle[3]{(grow / segments * c - radius * step * s) * round / 3, height / segments / 3,
            (grow / segments * s + radius * step * c) * round / 3};
        for (auto axis = 0u; axis < 3; ++axis)
        {
            knot.position[axis] = static_cast<float>(position[axis]);
            knot.leave[axis] = static_cast<float>(handle[axis]);
            knot.arrive[axis] = static_cast<float>(-handle[axis]);
        }
        knot.up[1] = 1;
    }
    return knots;
}

// Adds the skin of one curve. The numbers of its vertices, welds and normal groups follow those of the curves before it.
// `along`: for each ring how far it is between the first and the last one. `poles`: 1 for a ring that is one point for good.
static void addCurve(const SweepRule& rule, double vPerPart, const std::vector<double>& along, const std::vector<std::uint8_t>& poles,
    std::vector<Uv>& uvs, model::Topology* out)
{
    const auto parts = partsOf(rule);
    const auto firstVertex = out->vertexCount, firstWeld = out->weldCount, firstGroup = out->normalGroupCount;
    const auto columns = columnsOf(rule), row = rule.sides + 1;
    const auto shift = meetingShift(rule);
    // The first place of each ring. A pole has one place, with one normal; the numbers have no gaps.
    auto places = 0u;
    auto firstPlace = std::vector<std::uint32_t>{};
    firstPlace.reserve(parts + 1);
    for (auto y = 0u; y <= parts; ++y)
    {
        const auto meets = shift >= 0 && y == parts;
        firstPlace.push_back(meets ? 0 : places);
        places += meets ? 0 : poles[y] != 0 ? 1 : columns;
    }
    const auto place = [&](std::uint32_t x, std::uint32_t y)
    {
        const auto meets = shift >= 0 && y == parts;
        return firstPlace[y] + (poles[meets ? 0 : y] != 0 ? 0 : (x + (meets ? static_cast<std::uint32_t>(shift) : 0)) % columns);
    };
    const auto add = [&](std::uint32_t weld, std::uint32_t normalGroup, float u, float v)
    {
        out->welds.push_back(weld);
        out->normalGroups.push_back(normalGroup);
        uvs.push_back({u, v});
        return out->vertexCount++;
    };
    const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, bool reverse)
    {
        out->indices.push_back(a);
        out->indices.push_back(reverse ? c : b);
        out->indices.push_back(reverse ? b : c);
    };
    for (auto y = 0u; y <= parts; ++y)
    {
        const auto v = static_cast<float>(rule.corners == 0 ? vPerPart * y / parts : vPerPart * along[y]);
        for (auto x = 0u; x <= rule.sides; ++x)
        {
            add(firstWeld + place(x, y), firstGroup + place(x, y), static_cast<float>(x) / rule.sides, v);
        }
    }
    // The outside of a Round and a Revolve, the upper side of a flat one, the normal side of a Strip.
    const auto inside = rule.section == SweepSection::RevolveInside;
    const auto outwards = rule.path == SweepPath::Flat && rule.pathRadius[0] < rule.pathRadius[1];
    const auto reverse = rule.section != SweepSection::Strip && inside == outwards;
    for (auto y = 0u; y < parts; ++y)
    {
        for (auto x = 0u; x < rule.sides; ++x)
        {
            const auto a = firstVertex + y * row + x, c = a + row;
            triangle(a, a + 1, c + 1, reverse);
            triangle(a, c + 1, c, reverse);
        }
    }
    out->weldCount = firstWeld + places;
    out->normalGroupCount = firstGroup + places;
    for (auto end = 0u; end < (hasCaps(rule) ? 2u : 0u); ++end)
    {
        const auto center = add(out->weldCount++, out->normalGroupCount++, .5f, .5f);
        for (auto x = 0u; x <= rule.sides; ++x)
        {
            const auto angle = kLbSweepTurn * x / rule.sides;
            add(firstWeld + place(x, end == 0 ? 0 : parts), out->normalGroupCount + x % rule.sides,
                static_cast<float>(.5 + .5 * math::deterministic::cos(angle)),
                static_cast<float>(.5 + .5 * math::deterministic::sin(angle)));
        }
        out->normalGroupCount += rule.sides;
        for (auto x = 0u; x < rule.sides; ++x)
        {
            triangle(center, center + 1 + x, center + 2 + x, (end != 0) != inside);
        }
    }
}

auto sweepRepeats(const SweepRule& rule, const point_set::PointSet& path) -> double
{
    const auto start = std::clamp(double{rule.values[2]}, 0.0, 1.0), end = std::clamp(double{rule.values[3]}, 0.0, 1.0);
    return std::max(end - start, 0.0) * path.area() / rule.tileLength;
}

static auto curveAt(const float (&samples)[kLbSweepCurveSamples], double part) -> double
{
    const auto x = part * (kLbSweepCurveSamples - 1);
    const auto i = std::min(static_cast<std::uint32_t>(x), kLbSweepCurveSamples - 2);
    return samples[i] + (double{samples[i + 1]} - samples[i]) * (x - i);
}

// This point of a profile is on the axis whatever the radius is. `scale`: the radius curve there.
static auto onAxis(const SweepRule& rule, const double (&position)[3], double scale) -> bool
{
    const auto narrow = rule.path != SweepPath::Line && std::abs(position[0]) < kLbSweepOnAxis && std::abs(position[2]) < kLbSweepOnAxis;
    return narrow || (rule.path != SweepPath::Flat && scale < kLbSweepOnAxis);
}

// A point of the profile of a Revolve before it turns.
struct Profile {
    double x = 0, y = 0, z = 0;
};

static auto profileOf(const SweepRule& rule, const double (&position)[3], double radius, double scale) -> Profile
{
    const auto wide = radius * scale;
    const auto off = onAxis(rule, position, scale) ? 0.0 : 1.0;
    return rule.path == SweepPath::Line ? Profile{wide * off, position[1], 0} :
        rule.path == SweepPath::Flat ? Profile{position[0] * off, wide, 0} :
        Profile{position[0] * wide * off, position[1], position[2] * wide * off};
}

// The ring of a Revolve is one point, whatever changes while playing.
static auto poleAt(const SweepRule& rule, const point_set::PointSet& path, std::uint32_t strip, double part, const point_set::CurveCorner* corner) -> bool
{
    if (!revolves(rule) || rule.moving != 0 || (rule.animated & 2u) != 0)
    {
        return false;
    }
    auto location = point_set::Location{};
    auto frame = point_set::CurveFrame{};
    if (corner == nullptr)
    {
        path.curveLocation(0, part, location, strip);
    }
    path.curveFrame(corner != nullptr ? corner->arrive : location, frame);
    return onAxis(rule, frame.position, curveAt(rule.radiusCurve, part));
}

// The part of a curve set that each curve with knots belongs to, in the order of eachCurve.
static auto partsOfCurves(const SweepRule& rule, const point_set::PointSet& path) -> std::vector<std::uint32_t>
{
    auto out = std::vector<std::uint32_t>{};
    const auto& first = path.curveParts()->first;
    eachCurve(rule, path, {}, [&](const SweepRule&, std::uint32_t strip, std::uint32_t)
    {
        out.push_back(static_cast<std::uint32_t>(std::upper_bound(first.begin(), first.end(), strip) - first.begin()) - 1);
    });
    return out;
}

// The user columns of the vertices. A column that is a place in the part has that of the path at the ring.
static void addColumns(const SweepRule& rule, const GivenPoints& given, const point_set::PointSet& path, const std::vector<std::uint32_t>& parts,
    Mesh& mesh)
{
    const auto vertices = mesh.topology->vertexCount;
    mesh.columns.user.resize(rule.columns);
    for (const auto& column : path.curveParts()->columns)
    {
        auto values = std::vector<Rgba>(vertices);
        auto part = parts.begin();
        eachCurve(rule, path, {}, [&](const SweepRule& one, std::uint32_t strip, std::uint32_t first)
        {
            const auto row = rule.sides + 1;
            const auto caps = first + (partsOf(one) + 1) * row;
            const auto write = [&](std::uint32_t from, std::uint32_t count, const Rgba& value) { std::fill_n(values.begin() + from, count, value); };
            eachRing(one, cutsRings(rule), path, strip, given, [&](std::uint32_t y, double place, double, const point_set::CurveCorner* corner)
            {
                auto location = point_set::Location{};
                auto frame = point_set::CurveFrame{};
                if (corner == nullptr)
                {
                    path.curveLocation(0, place, location, strip);
                }
                path.curveFrame(corner != nullptr ? corner->arrive : location, frame);
                const auto value = column.at(*part, frame.position[0], frame.position[1]);
                write(first + y * row, row, value);
                if (hasCaps(one) && (y == 0 || y == partsOf(one)))
                {
                    write(caps + (y == 0 ? 0 : row + 1), row + 1, value);
                }
            });
            ++part;
        });
        mesh.columns.user[column.column] = std::make_shared<const std::vector<Rgba>>(std::move(values));
    }
}

// The row of each curve (Step::varies): what its part has in these columns. A place in the part is that of the first knot.
static void addCurveRows(const Step& step, const point_set::PointSet& path, const std::vector<std::uint32_t>& parts, Mesh& mesh)
{
    auto numbers = RowNumbers{mesh};
    auto part = parts.begin();
    eachCurve(step.sweep, path, {}, [&](const SweepRule&, std::uint32_t strip, std::uint32_t)
    {
        double knot[12]{};
        path.curveControls(strip, 0, knot);
        auto row = std::vector<Rgba>{};
        for (auto number = 0u; number < point_set::kLbMaxUserColumns; ++number)
        {
            if (!has(step.rowColumns, number))
            {
                continue;
            }
            row.push_back({});
            for (const auto& column : path.curveParts()->columns)
            {
                row.back() = column.column == number ? column.at(*part, knot[0], knot[1]) : row.back();
            }
        }
        numbers.add(row);
        ++part;
    });
    mesh.rows.shrink_to_fit();
}

auto buildSweep(const Step& step, const GivenPoints& given, std::uint32_t number, std::uint32_t firstRing, Mesh& mesh) -> Result
{
    const auto& rule = step.sweep;
    auto path = std::shared_ptr<const point_set::PointSet>{given.curve};
    if (!path)
    {
        const auto knots = knotsOf(rule);
        auto made = std::make_shared<point_set::PointSet>();
        const auto status = made->configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()),
            point_set::CurveType::Bezier, rule.path == SweepPath::Circle);
        if (status != Result::Ok)
        {
            return status;
        }
        path = std::move(made);
    }
    auto uvs = std::vector<Uv>{};
    const auto moves = sweepMovingRings(step) != 0;
    const auto changes = moves || (rule.tile != 0 && (rule.moving != 0 || (rule.animated & 2u) != 0));
    const auto counts = sweepCounts(rule);
    auto topology = std::make_shared<model::Topology>();
    topology->indices.reserve(counts.triangles * 3);
    topology->welds.reserve(counts.vertices);
    topology->normalGroups.reserve(counts.vertices);
    uvs.reserve(counts.vertices);
    auto along = std::vector<double>{};
    auto poles = std::vector<std::uint8_t>{};
    const auto repeat = rule.tile == 0 || changes ? 1.0 : sweepRepeats(rule, *path);
    eachCurve(rule, *path, {}, [&](const SweepRule& one, std::uint32_t strip, std::uint32_t)
    {
        // The repeats are those of all curves together: each has its share, so that a repeat is as long on every curve.
        const auto shares = rule.tile != 0 && rule.strips != 1;
        const auto share = !shares ? 1.0 : path->area() > 0 ? path->curveLength(strip) / path->area() : 0.0;
        along.clear();
        poles.clear();
        eachRing(one, cutsRings(rule), *path, strip, given, [&](std::uint32_t, double place, double part, const point_set::CurveCorner* corner)
        {
            along.push_back(part);
            poles.push_back(poleAt(rule, *path, strip, place, corner) ? 1 : 0);
        });
        addCurve(one, moves ? 1.0 : repeat * share, along, poles, uvs, topology.get());
    });
    mesh.topology = std::move(topology);
    if (changes)
    {
        auto repeats = std::vector<std::uint8_t>(uvs.size()); // not the caps, which come last in each curve
        auto rings = std::vector<Uv>(moves ? uvs.size() : 0);
        eachCurve(rule, *path, {}, [&](const SweepRule& one, std::uint32_t, std::uint32_t first)
        {
            const auto count = (partsOf(one) + 1) * (rule.sides + 1);
            std::fill_n(repeats.begin() + first, count, static_cast<std::uint8_t>(number + 1));
            for (auto i = 0u; moves && i < count; ++i)
            {
                rings[first + i] = {static_cast<float>(firstRing + i / (rule.sides + 1)), 1.0f};
            }
            firstRing += partsOf(one) + 1;
        });
        mesh.rings = moves ? std::make_shared<const std::vector<Uv>>(std::move(rings)) : nullptr;
        mesh.repeats = std::make_shared<const std::vector<std::uint8_t>>(std::move(repeats));
    }
    mesh.uvs = std::make_shared<const std::vector<Uv>>(std::move(uvs));
    if (rule.columns != 0)
    {
        addColumns(rule, given, *path, partsOfCurves(rule, *path), mesh);
    }
    if (step.varies != 0 && path->curveParts() != nullptr)
    {
        addCurveRows(step, *path, partsOfCurves(rule, *path), mesh);
    }
    mesh.path = std::move(path);
    return Result::Ok;
}

void runRingV(const SweepRule& rule, const point_set::PointSet& path, const GivenPoints& given, const CurveValues& own, double* out)
{
    eachCurve(rule, path, own, [&](const SweepRule& one, std::uint32_t strip, std::uint32_t)
    {
        const auto start = std::clamp(double{one.values[2]}, 0.0, 1.0), end = std::clamp(double{one.values[3]}, 0.0, 1.0);
        const auto scale = rule.tile != 0 ? path.curveLength(strip) / rule.tileLength : end > start ? 1 / (end - start) : 0.0;
        eachRing(one, cutsRings(rule), path, strip, given, [&](std::uint32_t, double place, double, const point_set::CurveCorner*)
        {
            *out++ = (place - start) * scale;
        });
    });
}

// A point of the section that arrives at a corner, on the plane halfway between the two directions, where the sections of both
// sides meet. That is longer by 1 / cos of half the angle, across the corner only; more than twice as long stays at twice.
struct Mitre {
    model::Vec3 across, half; // towards the inside of the bend: in the section, and in the plane halfway
    float longer = 1;
    auto of(model::Vec3 point) const -> model::Vec3
    {
        const auto part = model::dot(point, across);
        return point + half * (part * longer) - across * part;
    }
};

static auto vectorOf(const double (&value)[3]) -> model::Vec3
{
    return {static_cast<float>(value[0]), static_cast<float>(value[1]), static_cast<float>(value[2])};
}

static auto mitreOf(const point_set::CurveFrame& arrive, const point_set::CurveFrame& leave) -> Mitre
{
    const auto from = vectorOf(arrive.tangent), to = vectorOf(leave.tangent);
    const auto cosine = model::dot(from, to);
    const auto side = to - from * cosine, half = to - from;
    const auto sine = std::sqrt(model::dot(side, side));
    if (sine < 1.e-6)
    {
        return {}; // straight on, or straight back
    }
    return {side * (1 / sine), half * (1 / std::sqrt(model::dot(half, half))), static_cast<float>(std::min(1 / std::sqrt((1.0 + cosine) / 2), 2.0))};
}

void runSweep(const SweepRule& rule, const point_set::PointSet& path, const GivenPoints& given, const CurveValues& own, std::vector<model::Vec3>& out)
{
    auto drawn = false; // of the curve that `ring` is called for, as the next two
    auto radius = 0.0, turn = 0.0;
    // A point of the section: how far it is along the binormal and the normal before the twist.
    double across[kLbMaxSweepSides + 1], up[kLbMaxSweepSides + 1];
    for (auto x = 0u; x <= rule.sides; ++x)
    {
        const auto angle = kLbSweepTurn * rule.sweepDegrees / 360 * (fullRound(rule) ? x % rule.sides : x) / rule.sides;
        const auto round = rule.section != SweepSection::Strip;
        across[x] = round ? math::deterministic::cos(angle) : 2.0 * x / rule.sides - 1;
        up[x] = round ? math::deterministic::sin(angle) : 0.0;
    }
    const auto row = rule.sides + 1;
    const auto ring = [&](std::uint32_t strip, std::uint32_t first, std::uint32_t caps, bool last, std::uint32_t y, double part,
        const point_set::CurveCorner* corner)
    {
        auto location = point_set::Location{};
        auto frame = point_set::CurveFrame{};
        auto mitre = Mitre{};
        if (corner != nullptr)
        {
            auto leave = point_set::CurveFrame{};
            path.curveFrame(corner->arrive, frame);
            path.curveFrame(corner->leave, leave);
            mitre = revolves(rule) ? Mitre{} : mitreOf(frame, leave);
        }
        else
        {
            path.curveLocation(0, part, location, strip); // a curve set and a finite part: neither can fail
            path.curveFrame(location, frame);
        }
        const auto wide = radius * curveAt(rule.radiusCurve, part);
        const auto twist = kLbSweepTurn / 360 * turn * curveAt(rule.twistCurve, part);
        const auto c = math::deterministic::cos(twist), s = math::deterministic::sin(twist);
        const auto profile = profileOf(rule, frame.position, radius, curveAt(rule.radiusCurve, part));
        const auto at = [&](double b, double n)
        {
            auto point = model::Vec3{};
            if (revolves(rule))
            {
                const auto x = drawn ? profile.x : 0.0, z = drawn ? profile.z : 0.0;
                return model::Vec3{static_cast<float>(x * b - z * n), static_cast<float>(profile.y), static_cast<float>(x * n + z * b)};
            }
            for (auto axis = 0u; corner != nullptr && axis < 3; ++axis)
            {
                point[axis] = static_cast<float>(frame.binormal[axis] * frame.scale[1] * b + frame.normal[axis] * frame.scale[0] * n);
            }
            if (corner != nullptr)
            {
                return mitre.of(point) + vectorOf(frame.position);
            }
            for (auto axis = 0u; axis < 3; ++axis)
            {
                point[axis] = static_cast<float>(frame.position[axis] +
                    frame.binormal[axis] * frame.scale[1] * b + frame.normal[axis] * frame.scale[0] * n);
            }
            return point;
        };
        for (auto x = 0u; x <= rule.sides; ++x)
        {
            const auto size = revolves(rule) ? 1.0 : wide;
            out[first + y * row + x] = at(size * (across[x] * c - up[x] * s), size * (across[x] * s + up[x] * c));
        }
        if (caps != 0 && (y == 0 || last))
        {
            const auto cap = caps + (y == 0 ? 0 : row + 1);
            out[cap] = at(0, 0);
            std::copy_n(out.begin() + first + y * row, row, out.begin() + cap + 1);
        }
    };
    eachCurve(rule, path, own, [&](const SweepRule& one, std::uint32_t strip, std::uint32_t first)
    {
        drawn = std::clamp(one.values[3], 0.0f, 1.0f) > std::clamp(one.values[2], 0.0f, 1.0f);
        radius = !drawn ? 0.0 : rule.path == SweepPath::Flat ? double{one.values[0]} : std::max(double{one.values[0]}, 0.0);
        turn = one.values[1];
        const auto parts = partsOf(one), caps = hasCaps(one) ? first + (parts + 1) * row : 0;
        eachRing(one, cutsRings(rule), path, strip, given, [&](std::uint32_t y, double part, double, const point_set::CurveCorner* corner)
        {
            ring(strip, first, caps, y == parts, y, part, corner);
        });
    });
}

}
