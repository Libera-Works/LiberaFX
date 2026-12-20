// #193 Constrain Points (docs/design/constraint-domain.md §4): the Constraint domain on a Point Set. The Constraint owns
// a position and a velocity a point (keyed by the point's index in its source set), moves free points by Gravity, solves
// the links its ◆ topologies give with ConstraintCore (the same solver the CPU particle Constraint Solver uses), and
// publishes the constrained set in the source's place: Topology, Draw and the other readers see the constrained points.
#include "LbCpuParticlesInternal.h"
#include "../LbRibbonTopologyInternal.h"

namespace liberafx::cpu_particle_detail {
namespace constrained_points_detail {
template <class T> auto readValue(const std::uint8_t*& cursor, std::size_t& left, T& value) noexcept -> bool
{
    if (left < sizeof(T)) return false;
    std::memcpy(&value, cursor, sizeof(T));
    cursor += sizeof(T);
    left -= sizeof(T);
    return true;
}

// Lane 0 of user column `column` at `point`, or `fallback` when the set has no such column or the value is not finite.
inline auto userValue(const point_set::PointSet& set, std::int32_t column, std::uint32_t point, double fallback) noexcept -> double
{
    const auto* columns = set.userColumns();
    if (column < 0 || !columns || static_cast<std::size_t>(column) >= columns->size()) return fallback;
    const auto& values = (*columns)[static_cast<std::size_t>(column)];
    if (values.size() < (std::size_t{point} + 1) * 4) return fallback;
    const auto value = static_cast<double>(values[std::size_t{point} * 4]);
    return std::isfinite(value) ? value : fallback;
}
}

// u32 stretch source, u32 stretch count, u32 bend source (UINT32_MAX none), u32 bend count, u32 iterations, u32 substeps,
// f64 compliance, bend compliance, damping, break stretch, 3 f64 gravity, f64 collide radius and friction, the shapes
// (readConstraintShapes), then i32 InvMass, RestScale and Tension user columns (-1 none).
auto ConstrainedPoints::read(const std::uint8_t*& cursor, std::size_t& left) -> bool
{
    using constrained_points_detail::readValue;
    auto& s = core.settings;
    auto ok = readValue(cursor, left, stretchSource) && readValue(cursor, left, stretchCount) && readValue(cursor, left, bendSource) &&
        readValue(cursor, left, bendCount) && readValue(cursor, left, s.iterations) && readValue(cursor, left, s.substeps) &&
        readValue(cursor, left, s.compliance) && readValue(cursor, left, s.bendCompliance) && readValue(cursor, left, s.damping) &&
        readValue(cursor, left, s.breakStretch);
    for (auto axis = 0u; ok && axis < 3; ++axis) ok = readValue(cursor, left, gravity[axis]) && std::isfinite(gravity[axis]);
    ok = ok && readValue(cursor, left, s.collideRadius) && std::isfinite(s.collideRadius) && s.collideRadius >= 0 &&
        readValue(cursor, left, s.collideFriction) && s.collideFriction >= 0 && s.collideFriction <= 1 && readConstraintShapes(cursor, left, core.shapes);
    ok = ok && readValue(cursor, left, invMassColumn) && readValue(cursor, left, restScaleColumn) && readValue(cursor, left, tensionColumn);
    return ok && stretchCount >= 1 && stretchCount <= 64 && bendCount <= 64 && (bendCount == 0) == (bendSource == UINT32_MAX) &&
        s.iterations >= 1 && s.iterations <= 32 && s.substeps >= 1 && s.substeps <= 8 && std::isfinite(s.compliance) &&
        s.compliance >= 0 && std::isfinite(s.bendCompliance) && s.bendCompliance >= 0 && std::isfinite(s.damping) &&
        s.damping >= 0 && s.damping <= 1 && std::isfinite(s.breakStretch) && (s.breakStretch == 0 || s.breakStretch > 1) &&
        invMassColumn >= -1 && restScaleColumn >= -1 && tensionColumn >= -1;
}

void ConstrainedPoints::hold(PointSetSource& source) noexcept
{
    if (!output || source.set == output) return;
    input = std::move(source.set);
    source.set = output;
}

void ConstrainedPoints::restart(PointSetSource& source) noexcept
{
    if (output && source.set == output) source.set = input;
    input.reset();
    output.reset();
    position.clear();
    velocity.clear();
    core.restart();
    brokenLinks.clear();
    lastTime = 0;
    started = false;
}

auto ConstrainedPoints::step(PointSetSource& source, const PointSetLibrary& library, double time) noexcept -> Result
{
    using constrained_points_detail::userValue;
    brokenLinks.clear();
    core.droppedBreaks = 0; // a step may end before the links are solved
    // A set the library rebuilt (or the first one) becomes the input; otherwise the source still holds our output.
    if (source.set && source.set != output) input = source.set;
    if (!input) return Result::Ok;
    const auto count = input->count(point_set::Domain::Point);
    const auto known = position.size() / 3;
    try
    {
        if (core.ids.capacity() < count) core.reserve(count, std::size_t{count} * 8);
        position.resize(std::size_t{count} * 3);
        velocity.resize(std::size_t{count} * 3);
        scratch.resize(std::size_t{count} * 3);
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    if (!core.resize(count)) return Result::InsufficientWork;
    auto dt = started ? time - lastTime : 0.0;
    if (!std::isfinite(dt) || dt < 0) dt = 0;
    for (auto point = 0u; point < count; ++point)
    {
        double at[4]{};
        if (input->read(point_set::Location{0, point_set::Domain::Point, point, 0, 0}, 0, at) != Result::Ok) return Result::InvalidBinary;
        auto* x = &position[std::size_t{point} * 3];
        auto* v = &velocity[std::size_t{point} * 3];
        const auto mass = userValue(*input, invMassColumn, point, 1);
        const auto weight = mass > 0 ? mass : 0;
        // A point seen for the first time starts at its source position, at rest; a pin follows its source.
        if (!started || point >= known || weight == 0)
            for (auto axis = 0u; axis < 3; ++axis)
            {
                x[axis] = at[axis];
                v[axis] = 0;
            }
        core.ids[point] = {(std::uint64_t{input->strip(point)} << 32) | (point + 1), point};
        core.weight[point] = weight;
        core.restScale[point] = ConstraintCore::restScaleOf(userValue(*input, restScaleColumn, point, 1));
        for (auto axis = 0u; axis < 3; ++axis)
        {
            if (weight > 0) v[axis] += gravity[axis] * dt;
            core.start[axis][point] = x[axis];
            core.end[axis][point] = x[axis] + v[axis] * dt;
        }
    }
    core.clearLinks();
    const auto add = [&](std::uint32_t first, std::uint32_t sets, bool bend) noexcept {
        for (auto set = std::size_t{first}; set < std::size_t{first} + sets && set < library.sources.size(); ++set)
            if (const auto* topology = library.sources[set]->topology)
                core.setLinks(topology->links.data(), topology->links.size(), bend);
    };
    add(stretchSource, stretchCount, false);
    if (bendCount != 0) add(bendSource, bendCount, true);
    core.step(dt);
    // Broken links: PointA and PointB are the points' indices in the set (Point Set Sample's Index).
    constexpr auto kColorAttribute = static_cast<std::uint32_t>(point_set::Attribute::Color);
    for (const auto& broken : core.breaks)
    {
        double a[4]{}, b[4]{};
        if (input->read(point_set::Location{0, point_set::Domain::Point, broken.pointA, 0, 0}, kColorAttribute, a) != Result::Ok ||
            input->read(point_set::Location{0, point_set::Domain::Point, broken.pointB, 0, 0}, kColorAttribute, b) != Result::Ok) return Result::InvalidBinary;
        for (auto lane = 0u; lane < 4; ++lane) a[lane] = .5 * (a[lane] + b[lane]);
        auto event = EventPoint{};
        if (makeBreakEvent(broken, a, 0, static_cast<float>(broken.pointA), static_cast<float>(broken.pointB), event)) brokenLinks.push_back(event);
    }
    for (auto point = 0u; point < count; ++point)
    {
        auto* x = &position[std::size_t{point} * 3];
        auto* v = &velocity[std::size_t{point} * 3];
        const auto solved = dt > 0 && core.bound[point] && std::isfinite(core.read[0][point]) &&
            std::isfinite(core.read[1][point]) && std::isfinite(core.read[2][point]);
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto next = solved ? core.read[axis][point] : core.end[axis][point];
            if (solved && std::isfinite(core.velocity[axis][point])) v[axis] = core.velocity[axis][point];
            if (std::isfinite(next)) x[axis] = next;
            scratch[std::size_t{point} * 3 + axis] = static_cast<float>(x[axis]);
        }
    }
    try
    {
        auto built = std::make_shared<point_set::PointSet>(*input);
        if (const auto status = built->reposition(scratch.data(), count); status != Result::Ok) return status;
        if (tensionColumn >= 0 && built->userColumns() && static_cast<std::size_t>(tensionColumn) < built->userColumns()->size() &&
            (*built->userColumns())[static_cast<std::size_t>(tensionColumn)].size() == std::size_t{count} * 4)
        {
            auto columns = *built->userColumns();
            for (auto point = 0u; point < count; ++point)
                columns[static_cast<std::size_t>(tensionColumn)][std::size_t{point} * 4] = static_cast<float>(core.tension[point]);
            if (const auto status = built->setUserColumns(std::move(columns)); status != Result::Ok) return status;
        }
        if (source.weighted)
            if (const auto status = built->weight(source.weighting); status != Result::Ok) return status;
        output = std::move(built);
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    source.set = output;
    lastTime = time;
    started = true;
    return Result::Ok;
}

auto PointSetLibrary::constrain(double time) noexcept -> Result
{
    for (auto& source : sources)
        if (source->constrained)
        {
            if (const auto status = source->constrained->step(*source, *this, time); status != Result::Ok) return status;
            droppedEvents += source->constrained->core.droppedBreaks;
        }
    // Broken links of this step: readers see them in the next advance, like a death.
    for (auto& source : sources)
        if (source->brokenOf != UINT32_MAX)
            if (const auto status = captureEvents(*source, sources[source->brokenOf]->constrained->brokenLinks); status != Result::Ok) return status;
    ++revision; // the constrained sets' geometry changed (GPU readers pack them again)
    return Result::Ok;
}
}
