// Constraint domain (#108, #193; docs/design/constraint-domain.md). ConstraintCore: XPBD distance links between points
// named by stable id, the links given by Topology (setLinks), pins through InvMass, Constraint Shapes inside the
// iterations, and links that break past a stretch ratio. Substeps re-predict positions from the free-motion velocity;
// each substep runs Jacobi iterations on the owner side with an accumulated Lagrange multiplier per link end: every
// point computes its own correction from the previous iteration's positions, so the result does not depend on the
// order of the points. ConstraintSolver binds the core to a CPU particle system (positions written back).
#include "../Particles/LbCpuParticlesInternal.h"
#include "../Renderer/Ribbon/LbRibbonTopologyInternal.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "../Math/LbDeterministicMath.h"

namespace liberafx::cpu_particle_detail {
namespace constraint_solver_detail {
inline auto whole(double value, double minimum, double maximum) noexcept -> bool
{
    return std::isfinite(value) && std::floor(value) == value && value >= minimum && value <= maximum;
}

inline auto finiteSettings(const ConstraintSettings& s) noexcept -> bool
{
    return std::isfinite(s.collideRadius) && s.collideRadius >= 0 && s.collideFriction >= 0 && s.collideFriction <= 1 && s.iterations >= 1 && s.iterations <= 32 && s.substeps >= 1 && s.substeps <= 8 &&
        std::isfinite(s.compliance) && s.compliance >= 0 && std::isfinite(s.bendCompliance) && s.bendCompliance >= 0 &&
        std::isfinite(s.damping) && s.damping >= 0 && s.damping <= 1 && std::isfinite(s.breakStretch) &&
        (s.breakStretch == 0 || s.breakStretch > 1);
}

// A point this near to a shape's surface (metres) rests on it, so friction holds it.
inline constexpr double kLbContactSkin = 1e-4;

// True when `x` is surely further than `radius` from a Sphere or Box it is kept out of: no need for the contact, which costs
// a square root and divisions. The margin is far above rounding, so the result is the contact's.
inline bool farFrom(const ConstraintShape& shape, double radius, const double (&x)[3]) noexcept
{
    if (shape.inside || shape.shape == collide_node_detail::CollideShape::Plane) return false;
    const double d[3] = {std::abs(x[0] - shape.center.x), std::abs(x[1] - shape.center.y), std::abs(x[2] - shape.center.z)};
    const auto reach = [radius](double size) { return (std::max(size, 0.0) + radius) * 1.000001 + 1e-9; };
    if (shape.shape == collide_node_detail::CollideShape::Box)
        return d[0] > reach(shape.size.x) || d[1] > reach(shape.size.y) || d[2] > reach(shape.size.z);
    const auto sphere = reach(shape.size.x);
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > sphere * sphere;
}

// Pushes `x` out of every shape, in their order (the last one wins where two disagree).
inline void pushOut(const std::vector<ConstraintShape>& shapes, double radius, double (&x)[3]) noexcept
{
    for (const auto& shape : shapes)
    {
        if (farFrom(shape, radius, x)) continue;
        const auto contact = collide_node_detail::collideContact<double>(shape.shape, shape.inside, {x[0], x[1], x[2]}, shape.center, shape.size);
        if (!(contact.distance < radius)) continue;
        const auto push = radius - contact.distance;
        x[0] += contact.normal.x * push;
        x[1] += contact.normal.y * push;
        x[2] += contact.normal.z * push;
    }
}

// Takes `share` of the sliding part of the motion start -> x from a point that rests on a shape (the last one it touches).
inline void rub(const std::vector<ConstraintShape>& shapes, double radius, double share, const double (&start)[3], double (&x)[3]) noexcept
{
    auto touching = false;
    auto normal = collide_node_detail::CollideVector3<double>{};
    for (const auto& shape : shapes)
    {
        const auto contact = collide_node_detail::collideContact<double>(shape.shape, shape.inside, {x[0], x[1], x[2]}, shape.center, shape.size);
        if (!(contact.distance < radius + kLbContactSkin)) continue;
        touching = true;
        normal = contact.normal;
    }
    if (!touching) return;
    const double n[3] = {normal.x, normal.y, normal.z};
    const auto along = (x[0] - start[0]) * n[0] + (x[1] - start[1]) * n[1] + (x[2] - start[2]) * n[2];
    for (auto axis = 0u; axis < 3; ++axis) x[axis] -= ((x[axis] - start[axis]) - n[axis] * along) * share;
    pushOut(shapes, radius, x);
}
}

bool readConstraintShapes(const std::uint8_t*& cursor, std::size_t& left, std::vector<ConstraintShape>& shapes)
{
    const auto take = [&](auto& value) noexcept {
        if (left < sizeof(value)) return false;
        std::memcpy(&value, cursor, sizeof(value));
        cursor += sizeof(value);
        left -= sizeof(value);
        return true;
    };
    auto count = std::uint32_t{};
    if (!take(count) || count > kLbMaxConstraintShapes) return false;
    shapes.resize(count);
    for (auto& shape : shapes)
    {
        auto kind = std::uint32_t{};
        if (!take(kind) || (kind & 3) > 2 || kind > 6 || kind == 4) return false;
        shape.shape = static_cast<collide_node_detail::CollideShape>(kind & 3);
        shape.inside = (kind & 4) != 0;
        for (auto* lane : {&shape.center.x, &shape.center.y, &shape.center.z, &shape.size.x, &shape.size.y, &shape.size.z})
            if (!take(*lane) || !std::isfinite(*lane)) return false;
    }
    return true;
}

void ConstraintCore::reserve(std::size_t points, std::size_t links)
{
    links = std::min(links, kMaxLinks);
    incoming.reserve(links);
    state.reserve(links);
    merged.reserve(links);
    ids.reserve(points);
    for (auto axis = 0u; axis < 3; ++axis)
    {
        start[axis].reserve(points);
        end[axis].reserve(points);
        read[axis].reserve(points);
        write[axis].reserve(points);
        velocity[axis].reserve(points);
        substepStart[axis].reserve(points);
    }
    weight.reserve(points);
    restScale.reserve(points);
    tension.reserve(points);
    bound.reserve(points);
    first.reserve(points + 1);
    other.reserve(links * 2);
    link.reserve(links * 2);
    lambda.reserve(links * 2);
    if (recordBreaks) breaks.reserve(kLbMaxEventPoints);
    shapes.reserve(kLbMaxConstraintShapes);
}

void ConstraintCore::setLinks(const std::array<std::uint64_t, 2>* pairs, std::size_t pairCount, bool bend) noexcept
{
    for (auto index = std::size_t{}; index < pairCount; ++index)
    {
        const auto a = pairs[index][0], b = pairs[index][1];
        if (a == b) continue;
        if (incoming.size() >= incoming.capacity())
        {
            ignored += pairCount - index;
            return;
        }
        incoming.push_back({std::min(a, b), std::max(a, b), static_cast<std::uint8_t>(bend ? 1 : 0)});
    }
}

auto ConstraintCore::resize(std::size_t points) noexcept -> bool
{
    if (points > ids.capacity()) return false;
    count = points;
    ids.resize(points);
    for (auto axis = 0u; axis < 3; ++axis)
    {
        start[axis].resize(points);
        end[axis].resize(points);
        read[axis].resize(points);
        write[axis].resize(points);
        velocity[axis].resize(points);
        substepStart[axis].resize(points);
    }
    weight.resize(points);
    restScale.assign(points, 1.0);
    tension.resize(points);
    bound.resize(points);
    first.resize(points + 1);
    return true;
}

void ConstraintCore::step(double dt) noexcept
{
    breaks.clear();
    droppedBreaks = 0;
    // The id -> point map (ids are unique among the points).
    std::sort(ids.begin(), ids.end());
    const auto find = [&](std::uint64_t id) noexcept -> std::int64_t {
        const auto found = std::lower_bound(ids.begin(), ids.end(), std::pair<std::uint64_t, std::uint32_t>{id, 0});
        return found != ids.end() && found->first == id ? static_cast<std::int64_t>(found->second) : -1;
    };
    // This step's links, sorted; one link a pair (a Stretch link wins over a Bend link of the same pair).
    std::sort(incoming.begin(), incoming.end(), [](const ConstraintLink& x, const ConstraintLink& y) {
        return x.key() != y.key() ? x.key() < y.key() : x.bend < y.bend;
    });
    incoming.erase(std::unique(incoming.begin(), incoming.end(),
        [](const ConstraintLink& x, const ConstraintLink& y) { return x.key() == y.key(); }), incoming.end());
    // Merge with the carried state: a link the topology gives keeps its rest length (or waits to capture one); a link
    // it no longer gives is forgotten unless broken; a link with an end that is gone is dropped.
    merged.clear();
    const auto alive = [&](std::uint64_t a, std::uint64_t b) { return find(a) >= 0 && find(b) >= 0; };
    const auto keep = [&](const ConstraintLinkState& item) noexcept {
        if (merged.size() < merged.capacity()) merged.push_back(item);
        else ++ignored;
    };
    auto old = state.begin();
    for (const auto& next : incoming)
    {
        while (old != state.end() && std::pair{old->a, old->b} < next.key())
        {
            if (old->broken && alive(old->a, old->b)) keep(*old);
            ++old;
        }
        auto item = ConstraintLinkState{next.a, next.b, kUncaptured, next.bend, 0};
        if (old != state.end() && std::pair{old->a, old->b} == next.key())
        {
            item.rest = old->rest;
            item.broken = old->broken;
            ++old;
        }
        if (alive(next.a, next.b)) keep(item);
    }
    for (; old != state.end(); ++old)
        if (old->broken && alive(old->a, old->b)) keep(*old);
    std::swap(state, merged);
    // Capture rest lengths from the free-motion positions, then count each point's live links (kMaxLinksPerPoint;
    // the links past it are left out, in id-pair order, and counted).
    std::fill(first.begin(), first.end(), 0u);
    for (auto& item : state)
    {
        if (item.broken) continue;
        const auto a = static_cast<std::size_t>(find(item.a)), b = static_cast<std::size_t>(find(item.b));
        if (item.rest < 0)
        {
            const auto x = end[0][a] - end[0][b], y = end[1][a] - end[1][b], z = end[2][a] - end[2][b];
            const auto captured = std::sqrt(x * x + y * y + z * z);
            if (!std::isfinite(captured)) continue;
            item.rest = captured;
        }
        if (first[a + 1] >= kMaxLinksPerPoint || first[b + 1] >= kMaxLinksPerPoint)
        {
            item.rest = -item.rest - 2; // left out this step (decoded below)
            ++ignored;
            continue;
        }
        ++first[a + 1];
        ++first[b + 1];
    }
    for (auto p = std::size_t{}; p < count; ++p) first[p + 1] += first[p];
    const auto entries = static_cast<std::size_t>(first[count]);
    other.resize(entries);
    link.resize(entries);
    lambda.resize(entries);
    // Fill with a cursor per point (write[0] as scratch; the iterations overwrite it).
    auto maxDegree = 1u;
    for (auto p = std::size_t{}; p < count; ++p)
    {
        write[0][p] = first[p];
        bound[p] = first[p + 1] != first[p] ? 1 : 0;
        maxDegree = std::max(maxDegree, first[p + 1] - first[p]);
        tension[p] = 0;
    }
    for (auto index = std::size_t{}; index < state.size(); ++index)
    {
        auto& item = state[index];
        if (item.broken || item.rest == kUncaptured) continue;
        if (item.rest < kUncaptured)
        {
            item.rest = -(item.rest + 2);
            continue;
        }
        const auto a = static_cast<std::size_t>(find(item.a)), b = static_cast<std::size_t>(find(item.b));
        const auto ca = static_cast<std::size_t>(write[0][a]), cb = static_cast<std::size_t>(write[0][b]);
        other[ca] = static_cast<std::uint32_t>(b);
        link[ca] = static_cast<std::uint32_t>(index);
        other[cb] = static_cast<std::uint32_t>(a);
        link[cb] = static_cast<std::uint32_t>(index);
        write[0][a] += 1;
        write[0][b] += 1;
    }
    for (auto p = std::size_t{}; p < count; ++p)
        for (auto axis = 0u; axis < 3; ++axis)
        {
            read[axis][p] = end[axis][p];
            velocity[axis][p] = 0;
        }
    if (!(dt > 0) || !std::isfinite(dt) || !constraint_solver_detail::finiteSettings(settings)) return;
    const auto substeps = settings.substeps, iterations = settings.iterations;
    const auto h = dt / substeps;
    const auto stretchAlpha = settings.compliance / (h * h);
    const auto bendAlpha = settings.bendCompliance / (h * h);
    // Jacobi over-relaxation: every link end scales its multiplier step by 1.5 / (the most links a point has this
    // step), the same for every point. It changes only how fast a step converges, not what it converges to.
    const auto relaxation = 1.5 / maxDegree;
    const auto collide = !shapes.empty();
    // A step takes the Friction share of the sliding at any Substeps and Iterations: this share once a substep.
    const auto friction = collide ? 1 - liberafx::math::deterministic::pow(1 - settings.collideFriction, 1.0 / substeps) : 0;
    // Substep 0 starts at the step start x0 and predicts x0 + v h with the free-motion velocity v = (x_end - x0) / dt.
    for (auto p = std::size_t{}; p < count; ++p)
    {
        auto finite = true;
        for (auto axis = 0u; axis < 3; ++axis) finite = finite && std::isfinite(start[axis][p]);
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto x0 = finite ? start[axis][p] : end[axis][p];
            substepStart[axis][p] = x0;
            read[axis][p] = x0 + (end[axis][p] - x0) / substeps;
        }
    }
    for (auto substep = 0u; substep < substeps; ++substep)
    {
        std::fill(lambda.begin(), lambda.end(), 0.0);
        for (auto iteration = 0u; iteration < iterations; ++iteration)
        {
            for (auto p = std::size_t{}; p < count; ++p)
            {
                const double xi[3] = {read[0][p], read[1][p], read[2][p]};
                const auto wi = weight[p];
                double sum[3] = {};
                for (auto entry = static_cast<std::size_t>(first[p]); entry < first[p + 1]; ++entry)
                {
                    auto& item = state[link[entry]];
                    if (item.broken) continue;
                    const auto j = static_cast<std::size_t>(other[entry]);
                    const double d[3] = {xi[0] - read[0][j], xi[1] - read[1][j], xi[2] - read[2][j]};
                    const auto length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    const auto rest = item.rest * .5 * (restScale[p] + restScale[j]);
                    // Both ends read the same positions, so both see the break in the same pass.
                    if (settings.breakStretch > 0 && length > rest * settings.breakStretch)
                    {
                        item.broken = 1;
                        ++broke;
                        if (recordBreaks) recordBreak(item, rest);
                        continue;
                    }
                    if (!(length > 0)) continue;
                    // XPBD: dlambda = (-C - alpha~ lambda) / (w_i + w_j + alpha~), dx_i = w_i dlambda grad C_i. Both
                    // ends compute the same dlambda, so each keeps its own copy of the link's lambda.
                    const auto alpha = item.bend ? bendAlpha : stretchAlpha;
                    const auto denominator = wi + weight[j] + alpha;
                    if (!(denominator > 0)) continue;
                    auto& multiplier = lambda[entry];
                    const auto delta = relaxation * (-(length - rest) - alpha * multiplier) / denominator;
                    if (!std::isfinite(delta)) continue;
                    multiplier += delta;
                    for (auto axis = 0u; axis < 3; ++axis) sum[axis] += wi * delta * d[axis] / length;
                }
                auto finite = true;
                double next[3];
                for (auto axis = 0u; axis < 3; ++axis)
                {
                    next[axis] = xi[axis] + sum[axis];
                    finite = finite && std::isfinite(next[axis]);
                }
                // The shapes hold every linked point that can move, inside the same pass (pins never move).
                if (finite && collide && wi > 0 && bound[p])
                {
                    constraint_solver_detail::pushOut(shapes, settings.collideRadius, next);
                    if (friction > 0 && iteration + 1 == iterations)
                        constraint_solver_detail::rub(shapes, settings.collideRadius, friction,
                            {substepStart[0][p], substepStart[1][p], substepStart[2][p]}, next);
                    finite = std::isfinite(next[0]) && std::isfinite(next[1]) && std::isfinite(next[2]);
                }
                // A non-finite correction is dropped for this pass.
                for (auto axis = 0u; axis < 3; ++axis) write[axis][p] = finite ? next[axis] : xi[axis];
            }
            std::swap(read, write);
        }
        if (substep + 1 == substeps) break;
        // The next substep: velocity from this substep's motion, then predict again.
        for (auto p = std::size_t{}; p < count; ++p)
            for (auto axis = 0u; axis < 3; ++axis)
            {
                const auto solved = read[axis][p];
                const auto predicted = solved + (solved - substepStart[axis][p]);
                substepStart[axis][p] = solved;
                if (std::isfinite(predicted)) read[axis][p] = predicted;
            }
    }
    std::sort_heap(breaks.begin(), breaks.end(), [](const ConstraintBreak& x, const ConstraintBreak& y) noexcept { return x.key() < y.key(); });
    // Velocity of the last substep: v = (x - x_substep_start) / h * (1 - damping); Tension: the largest stretch.
    const auto kept = 1 - settings.damping;
    for (auto p = std::size_t{}; p < count; ++p)
    {
        for (auto axis = 0u; axis < 3; ++axis) velocity[axis][p] = (read[axis][p] - substepStart[axis][p]) / h * kept;
        for (auto entry = static_cast<std::size_t>(first[p]); entry < first[p + 1]; ++entry)
        {
            const auto& item = state[link[entry]];
            if (item.broken || !(item.rest > 0)) continue;
            const auto j = static_cast<std::size_t>(other[entry]);
            const auto x = read[0][p] - read[0][j], y = read[1][p] - read[1][j], z = read[2][p] - read[2][j];
            const auto stretch = std::abs(std::sqrt(x * x + y * y + z * z) / (item.rest * .5 * (restScale[p] + restScale[j])) - 1);
            if (std::isfinite(stretch)) tension[p] = std::max(tension[p], stretch);
        }
    }
}

void ConstraintCore::brokenLinks(std::vector<std::uint64_t>& pairs) const
{
    pairs.clear();
    if (broke == 0) return;
    for (const auto& item : state)
        if (item.broken)
        {
            pairs.push_back(item.a);
            pairs.push_back(item.b);
        }
}

// `breaks` is a heap with the highest pair on top while the step runs (step sorts it at the end).
void ConstraintCore::recordBreak(const ConstraintLinkState& item, double rest) noexcept
{
    const auto before = [](const ConstraintBreak& x, const ConstraintBreak& y) noexcept { return x.key() < y.key(); };
    auto broken = ConstraintBreak{item.a, item.b};
    if (breaks.size() >= kLbMaxEventPoints)
    {
        ++droppedBreaks;
        if (!(broken.key() < breaks.front().key())) return;
        std::pop_heap(breaks.begin(), breaks.end(), before);
        breaks.pop_back();
    }
    const auto point = [&](std::uint64_t id) noexcept { // ids is sorted, and both ends are in it
        return std::lower_bound(ids.begin(), ids.end(), std::pair<std::uint64_t, std::uint32_t>{id, 0})->second;
    };
    broken.pointA = point(item.a);
    broken.pointB = point(item.b);
    auto length = 0.0;
    for (auto axis = 0u; axis < 3; ++axis)
    {
        const auto from = read[axis][broken.pointA], to = read[axis][broken.pointB];
        broken.middle[axis] = .5 * (from + to);
        broken.direction[axis] = to - from;
        length += (to - from) * (to - from);
    }
    length = std::sqrt(length);
    for (auto& lane : broken.direction) lane /= length; // above its rest length, so above 0
    broken.rest = rest;
    broken.stretch = rest > 0 ? length / rest - 1 : 0;
    breaks.push_back(broken);
    std::push_heap(breaks.begin(), breaks.end(), before);
}

bool makeBreakEvent(const ConstraintBreak& broken, const double* color, std::uint32_t seed, float endA, float endB, EventPoint& out) noexcept
{
    out = {};
    out.kind = kLbEventBroken;
    out.ends[0] = endA;
    out.ends[1] = endB;
    // The particle event's point, with the link in the particle's place (age / life is replaced by the stretch).
    const double size[2] = {broken.rest, 0};
    const auto finite = gpu_point_set::particleVertex(broken.middle, broken.direction, 0, 1,
        particleSeed(particleSeed(seed, broken.a), broken.b), size, color, out.vertex);
    out.vertex.uv[0] = static_cast<float>(broken.stretch);
    return finite && std::isfinite(out.vertex.uv[0]);
}

void ConstraintSolver::reserve(std::size_t capacity)
{
    order.resize(capacity);
    core.reserve(capacity, capacity * 8);
}

auto ConstraintSolver::bind(ParticleStorage& storage, std::uint32_t customCount) noexcept -> Result
{
    if (customCount < channels + (scaled ? 1 : 0) || storage.customDefaults.size() != customCount) return Result::InvalidBinary;
    base = customCount - channels;
    storage.customDefaults[base + 3] = 1;
    storage.customDefaults[base + 4] = 0;
    if (scaled) storage.customDefaults[base - 1] = 1;
    requested = false;
    return Result::Ok;
}

auto ConstraintSolver::configure(const double* inputs) noexcept -> Result
{
    auto request = ConstraintRequest{};
    const auto status = read(inputs, request);
    if (status == Result::Ok) apply(request);
    return status;
}

void ConstraintSolver::apply(const ConstraintRequest& request) noexcept
{
    core.settings = request.settings;
    stretchSource = request.stretchSource;
    bendSource = request.bendSource;
    stretchCount = request.stretchCount;
    bendCount = request.bendCount;
    requested = true;
}

auto ConstraintSolver::read(const double* inputs, ConstraintRequest& out) const noexcept -> Result
{
    using constraint_solver_detail::whole;
    // Four four-lane records: layout, solve, response, collide.
    const auto sources = whole(inputs[0], 0, 0xFFFFFFFE) && (inputs[1] == -1 || whole(inputs[1], 0, 0xFFFFFFFE)) &&
        whole(inputs[2], 1, 64 + 256 * 64);
    if (!sources || !whole(inputs[3], base, base) || !whole(inputs[4], 1, 32) || !whole(inputs[5], 1, 8))
        return Result::InvalidArgument;
    const auto counts = static_cast<std::uint32_t>(inputs[2]);
    if (counts % 256 == 0 || counts % 256 > 64 || (inputs[1] < 0) != (counts / 256 == 0)) return Result::InvalidArgument;
    auto settings = ConstraintSettings{};
    settings.iterations = static_cast<std::uint32_t>(inputs[4]);
    settings.substeps = static_cast<std::uint32_t>(inputs[5]);
    settings.compliance = inputs[6];
    settings.bendCompliance = inputs[7];
    settings.damping = inputs[8];
    settings.breakStretch = inputs[9];
    settings.collideRadius = inputs[12];
    settings.collideFriction = inputs[13];
    if (!constraint_solver_detail::finiteSettings(settings)) return Result::InvalidArgument;
    out.settings = settings;
    out.stretchSource = static_cast<std::uint32_t>(inputs[0]);
    out.bendSource = inputs[1] < 0 ? kNoSource : static_cast<std::uint32_t>(inputs[1]);
    out.stretchCount = counts % 256;
    out.bendCount = counts / 256;
    return Result::Ok;
}

void ConstraintSolver::begin(ParticleStorage& storage, std::size_t capacity) noexcept
{
    requested = false;
    for (auto slot = std::size_t{}; slot < capacity; ++slot)
    {
        if (!storage.active[slot]) continue;
        for (auto axis = 0u; axis < 3; ++axis) storage.custom[base + axis][slot] = storage.position[axis][slot];
    }
}

auto ConstraintSolver::solve(ParticleStorage& storage, std::size_t capacity, double dt, std::uint64_t firstNew,
    const PointSetLibrary* library) noexcept -> Result
{
    requested = false;
    auto& position = storage.position;
    auto& custom = storage.custom;
    // The topology's links as of the end of the previous advance (constraint-domain.md §2).
    core.clearLinks();
    const auto add = [&](std::uint32_t source, std::uint32_t sets, bool bend) noexcept {
        for (auto set = std::size_t{source}; library && set < std::size_t{source} + sets && set < library->sources.size(); ++set)
        {
            if (!library->sources[set]->topology) continue;
            const auto& links = library->sources[set]->topology->links;
            core.setLinks(links.data(), links.size(), bend);
        }
    };
    add(stretchSource, stretchCount, false);
    core.shapes.clear();
    if (library && stretchSource < library->sources.size())
        core.shapes = library->sources[stretchSource]->solverShapes; // reserved: no allocation
    if (bendSource != kNoSource) add(bendSource, bendCount, true);
    auto count = std::size_t{};
    for (auto slot = std::size_t{}; slot < capacity; ++slot)
        if (storage.active[slot]) order[count++] = static_cast<std::uint32_t>(slot);
    if (!core.resize(count)) return Result::InsufficientWork;
    for (auto p = std::size_t{}; p < count; ++p)
    {
        const auto slot = order[p];
        core.ids[p] = {storage.id[slot], static_cast<std::uint32_t>(p)};
        // A particle born in this step starts the step where Spawn placed it.
        if (storage.id[slot] >= firstNew)
            for (auto axis = 0u; axis < 3; ++axis) custom[base + axis][slot] = position[axis][slot];
        const auto mass = custom[base + 3][slot];
        core.weight[p] = std::isfinite(mass) && mass > 0 ? mass : 0;
        if (scaled) core.restScale[p] = ConstraintCore::restScaleOf(custom[base - 1][slot]);
        for (auto axis = 0u; axis < 3; ++axis)
        {
            core.start[axis][p] = custom[base + axis][slot];
            core.end[axis][p] = position[axis][slot];
        }
    }
    core.step(dt);
    if (!(dt > 0) || !std::isfinite(dt)) return Result::Ok;
    // Every particle with a bound link takes the solved position (a non-finite one keeps the Update position) and
    // the last substep's velocity, as on GPU. Tension is written for every particle (0 without links).
    const auto keep = 1 - core.settings.damping;
    for (auto p = std::size_t{}; p < count; ++p)
    {
        const auto slot = order[p];
        custom[base + 4][slot] = core.tension[p];
        if (!core.bound[p]) continue;
        const auto finite = std::isfinite(core.read[0][p]) && std::isfinite(core.read[1][p]) && std::isfinite(core.read[2][p]);
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto velocity = finite ? core.velocity[axis][p] : (position[axis][slot] - custom[base + axis][slot]) / dt * keep;
            if (finite) position[axis][slot] = core.read[axis][p];
            if (std::isfinite(velocity)) storage.velocity[axis][slot] = velocity;
        }
    }
    return Result::Ok;
}

// The solver's settings on the batch path (#151). Here and not beside the other commands, whose loops get slower code with
// this in them.
// The Constraint Solver's settings from one particle: checked here, kept for the caller (the last particle's count).
auto System::readConstraint(const BatchWork& work, const BatchCommand& command, std::uint32_t slot, std::size_t lane,
    BatchEvents* blockEvents) const noexcept -> Result
{
    const auto& plan = *work.plan;
    double records[16];
    for (auto input = 0u; input < 4; ++input)
        for (auto word = 0u; word < 4; ++word)
            records[input * 4 + word] = work.column(plan.inputs[command.firstInput + input] + word)[lane];
    auto request = ConstraintRequest{};
    const auto status = constraints->read(records, request);
    // A Spawn block's births send theirs before their first Update's, block by block: keep the slot order.
    if (status == Result::Ok && blockEvents && (blockEvents->constraintSlot == UINT32_MAX || slot >= blockEvents->constraintSlot))
    {
        blockEvents->constraint = request;
        blockEvents->constraintSlot = slot;
    }
    return status;
}

// Whether the settings of particles[0, size) (lanes from `first`) are all valid. They are the same for every particle as a
// rule, so only a value that differs from the one before is read again.
auto System::checkConstraints(const BatchWork& work, const BatchCommand& command, const std::uint32_t* particles,
    std::size_t size, std::size_t first) const noexcept -> bool
{
    const auto& plan = *work.plan;
    const auto same = [&](std::size_t p) noexcept {
        for (auto input = 0u; input < 4; ++input)
            for (auto word = 0u; word < 4; ++word)
            {
                const auto* column = work.column(plan.inputs[command.firstInput + input] + word) + first;
                if (std::memcmp(column + p, column + p - 1, sizeof(float)) != 0) return false;
            }
        return true;
    };
    for (auto p = std::size_t{}; p < size; ++p)
        if ((p == 0 || !same(p)) && readConstraint(work, command, particles[p], first + p, nullptr) != Result::Ok) return false;
    return true;
}
}
