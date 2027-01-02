// #193 Constrain Points (docs/design/constraint-domain.md §4): the Constraint domain on a Point Set. The Constraint owns
// a position and a velocity a point (keyed by the point's index in its source set, or by who the point is for Shared
// Points), moves free points by Gravity and the Force of a Field, solves the links its ◆ topologies give with
// ConstraintCore (the same solver the CPU particle Constraint Solver uses), and publishes the constrained set in the
// source's place: Topology, Draw and the other readers see the constrained points.
#include "../Particles/LbCpuParticlesInternal.h"
#include "../Renderer/Ribbon/LbRibbonTopologyInternal.h"
#include "../Vm/LbValueNoteTexts.h"
#include <limits>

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

// The id of a place whose Shared Point is gone: no link names it (keys count up from 1).
constexpr auto kGone = std::uint64_t{1} << 63;
}

// u32 stretch source, u32 stretch count, u32 bend source (UINT32_MAX none), u32 bend count, the same two of the tethers,
// u32 iterations, u32 substeps,
// f64 compliance, bend compliance, damping, break stretch, 3 f64 gravity, f64 collide radius, friction and tether length, the shapes
// (readConstraintShapes), then i32 InvMass, RestScale and Tension user columns (-1 none); with `fields` also i32 the Field's
// row and f64 its strength.
auto ConstrainedPoints::read(const std::uint8_t*& cursor, std::size_t& left, bool fields) -> bool
{
    using constrained_points_detail::readValue;
    auto& s = core.settings;
    auto ok = readValue(cursor, left, stretchSource) && readValue(cursor, left, stretchCount) && readValue(cursor, left, bendSource) &&
        readValue(cursor, left, bendCount) && readValue(cursor, left, tetherSource) && readValue(cursor, left, tetherCount) &&
        readValue(cursor, left, s.iterations) && readValue(cursor, left, s.substeps) &&
        readValue(cursor, left, s.compliance) && readValue(cursor, left, s.bendCompliance) && readValue(cursor, left, s.damping) &&
        readValue(cursor, left, s.breakStretch);
    for (auto axis = 0u; ok && axis < 3; ++axis) ok = readValue(cursor, left, gravity[axis]) && std::isfinite(gravity[axis]);
    ok = ok && readValue(cursor, left, s.collideRadius) && std::isfinite(s.collideRadius) && s.collideRadius >= 0 &&
        readValue(cursor, left, s.collideFriction) && s.collideFriction >= 0 && s.collideFriction <= 1 &&
        readValue(cursor, left, s.tetherLength) && std::isfinite(s.tetherLength) && s.tetherLength > 0 && readConstraintShapes(cursor, left, core.shapes);
    ok = ok && readValue(cursor, left, invMassColumn) && readValue(cursor, left, restScaleColumn) && readValue(cursor, left, tensionColumn);
    if (fields) ok = ok && readValue(cursor, left, field) && field >= 0 && readValue(cursor, left, fieldStrength) && std::isfinite(fieldStrength);
    return ok && stretchCount >= 1 && stretchCount <= 64 && bendCount <= 64 && (bendCount == 0) == (bendSource == UINT32_MAX) &&
        tetherCount <= 64 && (tetherCount == 0) == (tetherSource == UINT32_MAX) &&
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
    keys.clear();
    core.restart();
    brokenLinks.clear();
    lastTime = 0;
    started = false;
}

void ConstrainedPoints::follow(const point_set::Chains& chains, std::uint32_t count)
{
    // The zero of the set moved (the effect did): the points stay where they are in the world.
    double moved[3];
    for (auto axis = 0u; axis < 3; ++axis) moved[axis] = keys.empty() ? 0 : origin[axis] - chains.origin[axis];
    std::copy_n(chains.origin, 3, origin);
    if (moved[0] != 0 || moved[1] != 0 || moved[2] != 0)
        for (auto value = std::size_t{}; value < position.size(); ++value) position[value] += moved[value % 3];
    present.assign(count, 0);
    for (const auto point : chains.points) present[point] = 1;
    if (keys == chains.keys) return;
    oldKeys.clear();
    for (auto point = std::uint32_t{}; point < keys.size(); ++point)
        if (keys[point] != 0) oldKeys.emplace_back(keys[point], point);
    std::sort(oldKeys.begin(), oldKeys.end());
    oldPosition.swap(position);
    oldVelocity.swap(velocity);
    position.assign(std::size_t{count} * 3, 0.0);
    velocity.assign(std::size_t{count} * 3, 0.0);
    keys.assign(count, 0);
    for (auto point = 0u; point < count; ++point)
    {
        const auto key = chains.keys[point];
        if (key == 0) continue;
        const auto found = std::lower_bound(oldKeys.begin(), oldKeys.end(), std::pair{key, std::uint32_t{0}});
        if (found == oldKeys.end() || found->first != key) continue;
        std::copy_n(&oldPosition[std::size_t{found->second} * 3], 3, &position[std::size_t{point} * 3]);
        std::copy_n(&oldVelocity[std::size_t{found->second} * 3], 3, &velocity[std::size_t{point} * 3]);
        keys[point] = key;
    }
}

void ConstrainedPoints::readBrokenLinks(std::vector<std::uint64_t>& pairs)
{
    pairs.clear();
    core.brokenLinks(pairs);
    const auto* chains = output ? output->chains() : nullptr;
    if (!chains || pairs.empty()) return;
    places.clear();
    places.reserve(chains->points.size());
    for (auto place = std::size_t{}; place < chains->points.size(); ++place)
        places.emplace_back(chains->keys[chains->points[place]], (std::uint64_t{chains->strips[place]} << 32) | (place + 1));
    std::sort(places.begin(), places.end());
    // Both ends of a kept link exist (ConstraintCore drops the others).
    for (auto& id : pairs)
    {
        const auto found = std::lower_bound(places.begin(), places.end(), std::pair{id, std::uint64_t{0}});
        id = found != places.end() && found->first == id ? found->second : 0;
    }
}

auto ConstrainedPoints::step(PointSetSource& source, const PointSetLibrary& library, double time) noexcept -> Result
{
    using constrained_points_detail::kGone;
    using constrained_points_detail::userValue;
    brokenLinks.clear();
    core.droppedBreaks = 0; // a step may end before the links are solved
    // A set the library rebuilt (or the first one) becomes the input; otherwise the source still holds our output.
    if (source.set && source.set != output) input = source.set;
    if (!input) return Result::Ok;
    const auto count = input->count(point_set::Domain::Point);
    const auto* chains = input->chains();
    const auto known = position.size() / 3;
    try
    {
        if (core.ids.capacity() < count) core.reserve(count, std::size_t{count} * 8);
        if (chains) follow(*chains, count);
        position.resize(std::size_t{count} * 3);
        velocity.resize(std::size_t{count} * 3);
        scratch.resize(std::size_t{count} * 3);
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    if (!core.resize(count)) return Result::InsufficientWork;
    auto dt = started ? time - lastTime : 0.0;
    if (!std::isfinite(dt) || dt < 0) dt = 0;
    auto view = world_field::View{};
    if (field >= 0 && library.fieldBindings)
    {
        view.bindings = library.fieldBindings;
        // The Owner Matrix places the points of the effect; Shared Points are in the world already.
        view.world = source.external == 3 ? library.fieldWorld : world_field::multiply(library.fieldWorld, library.placement);
        if (!world_field::invert(view.world, view.inverse)) view.bindings = nullptr; // a placement with no size
    }
    for (auto point = 0u; point < count; ++point)
    {
        double at[4]{};
        if (input->read(point_set::Location{0, point_set::Domain::Point, point, 0, 0}, 0, at) != Result::Ok) return Result::InvalidBinary;
        auto* x = &position[std::size_t{point} * 3];
        auto* v = &velocity[std::size_t{point} * 3];
        const auto mass = userValue(*input, invMassColumn, point, 1);
        const auto weight = mass > 0 ? mass : 0;
        // A point seen for the first time starts at its source position, at rest; a pin follows its source. One of Shared
        // Points that is gone stays where it was, with no links (its id is nobody's).
        const auto gone = chains && !present[point];
        const auto fresh = !started || (chains ? keys[point] == 0 : point >= known);
        if (chains) keys[point] = chains->keys[point];
        const auto still = fresh || gone || weight == 0;
        if (still)
            for (auto axis = 0u; axis < 3; ++axis)
            {
                if (fresh || !gone) x[axis] = at[axis];
                v[axis] = 0;
            }
        core.ids[point] = {chains ? (gone ? kGone | point : keys[point]) : (std::uint64_t{input->strip(point)} << 32) | (point + 1), point};
        core.weight[point] = gone ? 0 : weight;
        core.restScale[point] = ConstraintCore::restScaleOf(userValue(*input, restScaleColumn, point, 1));
        double force[3] = {};
        if (!still && view.bindings)
        {
            const auto sample = world_field::sample(view, static_cast<std::size_t>(field), x, world_field::NeedForce);
            if (sample.overBudget && !toldCrowded && library.messages) // #581
            {
                toldCrowded = true;
                try { library.messages->add(value_notes::kLbCrowdedField.text); }
                catch (const std::bad_alloc&) {}
            }
            for (auto axis = 0u; axis < 3; ++axis) force[axis] = std::isfinite(sample.force[axis]) ? sample.force[axis] * fieldStrength : 0;
        }
        for (auto axis = 0u; axis < 3; ++axis)
        {
            if (!still) v[axis] += (gravity[axis] + force[axis]) * dt;
            core.start[axis][point] = x[axis];
            core.end[axis][point] = x[axis] + v[axis] * dt;
        }
    }
    core.clearLinks();
    // The links are between places in the set as it was when its topologies were built: the last output's.
    const auto* linked = output ? output->chains() : nullptr;
    const auto add = [&](std::uint32_t first, std::uint32_t sets, ConstraintLinkKind kind) noexcept {
        for (auto set = std::size_t{first}; set < std::size_t{first} + sets && set < library.sources.size(); ++set)
            if (const auto* topology = library.sources[set]->topology)
            {
                if (!linked)
                {
                    core.setLinks(topology->links.data(), topology->links.size(), kind);
                    continue;
                }
                const auto key = [&](std::uint64_t id) {
                    const auto place = static_cast<std::size_t>(id & 0xffffffffu) - 1;
                    return place < linked->points.size() ? linked->keys[linked->points[place]] : 0;
                };
                keyedLinks.clear();
                for (const auto& pair : topology->links) keyedLinks.push_back({key(pair[0]), key(pair[1])});
                core.setLinks(keyedLinks.data(), keyedLinks.size(), kind);
            }
    };
    try
    {
        add(stretchSource, stretchCount, ConstraintLinkKind::Stretch);
        if (bendCount != 0) add(bendSource, bendCount, ConstraintLinkKind::Bend);
        if (tetherCount != 0) add(tetherSource, tetherCount, ConstraintLinkKind::Tether);
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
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
            // Farther away than a float can say: the point stays where it was (#581).
            if (std::abs(next) <= std::numeric_limits<float>::max()) x[axis] = next;
            scratch[std::size_t{point} * 3 + axis] = static_cast<float>(x[axis]);
        }
    }
    // #479 a point that was merged into another goes where that one goes, as far from it as it was.
    for (auto point = 0u; point < count; ++point)
    {
        const auto first = input->mergedInto(point);
        if (first == point) continue;
        double at[4]{}, to[4]{};
        if (input->read(point_set::Location{0, point_set::Domain::Point, point, 0, 0}, 0, at) != Result::Ok ||
            input->read(point_set::Location{0, point_set::Domain::Point, first, 0, 0}, 0, to) != Result::Ok) return Result::InvalidBinary;
        for (auto axis = 0u; axis < 3; ++axis)
            scratch[std::size_t{point} * 3 + axis] = static_cast<float>(scratch[std::size_t{first} * 3 + axis] + (at[axis] - to[axis]));
    }
    lastTime = time;
    started = true;
    // What cannot be built leaves the readers the points of the step before.
    if (output) source.set = output;
    try
    {
        const auto pulls = tensionColumn >= 0 && input->hasUserColumn(static_cast<std::uint32_t>(tensionColumn));
        auto built = spare.take();
        if (const auto status = built->configureMoved(*input, scratch.data(), count, pulls); status != Result::Ok) return status;
        if (pulls)
        {
            tension = (*input->userColumns())[static_cast<std::size_t>(tensionColumn)];
            for (auto point = 0u; point < count; ++point) tension[std::size_t{point} * 4] = static_cast<float>(core.tension[point]);
            if (const auto status = built->writeUserColumn(static_cast<std::uint32_t>(tensionColumn), tension.data()); status != Result::Ok) return status;
        }
        // The points that were merged stay so, wherever they went; only the weights are gone.
        if (source.picks())
            if (const auto status = source.weighted ? built->weight(source.weighting) : built->weighMerged(); status != Result::Ok) return status;
        output = std::move(built);
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    source.set = output;
    return Result::Ok;
}

void PointSetLibrary::moveShapes(Instance& root, double time) noexcept
{
    const auto first = shapeTime < 0 || time < shapeTime;
    const auto next = time > shapeTime;
    shapeTime = time;
    for (auto* shapes : movingShapes)
        for (auto& shape : *shapes)
        {
            if (!shape.matrix) continue;
            auto matrix = world_field::kLbIdentity;
            auto valid = true;
            for (auto row = 0u; row < 4 && valid; ++row)
            {
                auto values = std::array<double, 4>{};
                auto width = std::uint8_t{};
                valid = root.valueComponents(shape.rows[row].data(), values.data(), width) == Result::Ok && width == 4;
                for (auto column = 0u; valid && column < 4; ++column)
                {
                    valid = std::isfinite(values[column]);
                    matrix[row * 4 + column] = values[column];
                }
            }
            // A matrix that cannot be read leaves the shape where it is.
            if (next) shape.from = shape.to;
            if (valid) shape.to = matrix;
            if (first) shape.from = shape.to;
        }
}

void PointSetLibrary::addMovingShapes(std::vector<ConstraintShape>& shapes)
{
    if (std::any_of(shapes.begin(), shapes.end(), [](const ConstraintShape& shape) { return shape.matrix; })) movingShapes.push_back(&shapes);
}

auto PointSetLibrary::constrain(double time) noexcept -> Result
{
    for (auto& source : sources)
        if (source->constrained)
        {
            if (const auto status = playsOn(source->constrained->step(*source, *this, time)); status != Result::Ok) return status;
            droppedEvents += source->constrained->core.droppedBreaks;
        }
    // Broken links of this step: readers see them in the next advance, like a death.
    for (auto& source : sources)
        if (source->brokenOf != UINT32_MAX)
            if (const auto status = playsOn(captureEvents(*source, sources[source->brokenOf]->constrained->brokenLinks)); status != Result::Ok) return status;
    ++revision; // the constrained sets' geometry changed (GPU readers pack them again)
    return Result::Ok;
}
}
