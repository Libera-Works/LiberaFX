// Constraint domain (#108, #193; docs/design/constraint-domain.md). ConstraintCore: XPBD distance links between points
// named by stable id, the links given by Topology (setLinks), pins through InvMass, Constraint Shapes inside the
// iterations, and links that break past a stretch ratio. Substeps re-predict positions from the free-motion velocity;
// each substep runs Jacobi iterations on the owner side with an accumulated Lagrange multiplier per link end: every
// point computes its own correction from the previous iteration's positions, so the result does not depend on the
// order of the points. ConstraintSolver runs the Constraints of a CPU particle system (positions written back).
#include "../Particles/LbCpuParticlesInternal.h"
#include "LbConstraintFormulas.generated.h"
#include "LbConstraintShapes.h"
#include "../Renderer/Ribbon/LbRibbonTopologyInternal.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "../Math/LbDeterministicMath.h"
#include <limits>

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
        (s.breakStretch == 0 || s.breakStretch > 1) && std::isfinite(s.tetherLength) && s.tetherLength > 0;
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
        if (!take(kind) || (kind & 3) > 2 || kind > 14 || (kind & 7) == 4) return false;
        shape.shape = static_cast<collide_node_detail::CollideShape>(kind & 3);
        shape.inside = (kind & 4) != 0;
        for (auto* lane : {&shape.center.x, &shape.center.y, &shape.center.z, &shape.size.x, &shape.size.y, &shape.size.z})
            if (!take(*lane) || !std::isfinite(*lane)) return false;
        shape.matrix = (kind & 8) != 0;
        if (shape.matrix)
            for (auto& row : shape.rows)
                if (!take(row)) return false;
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
    born.reserve(points);
    first.reserve(points + 1);
    other.reserve(links * 2);
    link.reserve(links * 2);
    lambda.reserve(links * 2);
    if (recordBreaks) breaks.reserve(kLbMaxEventPoints);
    shapes.reserve(kLbMaxConstraintShapes);
}

void ConstraintCore::setLinks(const std::array<std::uint64_t, 2>* pairs, std::size_t pairCount, ConstraintLinkKind kind) noexcept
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
        incoming.push_back({std::min(a, b), std::max(a, b), kind});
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
    born.assign(points, 0);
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
    // This step's links, sorted; one link a pair (of the same pair a Stretch link wins over a Bend link, and that one over a Tether).
    std::sort(incoming.begin(), incoming.end(), [](const ConstraintLink& x, const ConstraintLink& y) {
        return x.key() != y.key() ? x.key() < y.key() : x.kind < y.kind;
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
        auto item = ConstraintLinkState{next.a, next.b, kUncaptured, next.kind, 0};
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
    // Capture rest lengths (the distance where the points stand before the solve), then count each point's live links (kMaxLinksPerPoint;
    // the links past it are left out, in id-pair order, and counted).
    // A tether counts only for the points that it can pull: the root of a thousand tethers, which does not move, has room for them.
    const auto holds = [&](const ConstraintLinkState& item, std::size_t p) noexcept {
        return item.kind != ConstraintLinkKind::Tether || weight[p] > 0;
    };
    std::fill(first.begin(), first.end(), 0u);
    for (auto& item : state)
    {
        if (item.broken) continue;
        const auto a = static_cast<std::size_t>(find(item.a)), b = static_cast<std::size_t>(find(item.b));
        // A point born in this step has a speed but has not moved with it: a solve would take the speed away. Its links
        // hold from its first motion, the next step; their rest length is the distance after this step (measureBorn).
        if (born[a] || born[b]) continue;
        if (item.rest < 0)
        {
            const auto x = end[0][a] - end[0][b], y = end[1][a] - end[1][b], z = end[2][a] - end[2][b];
            const auto captured = std::sqrt(x * x + y * y + z * z);
            if (!std::isfinite(captured)) continue;
            item.rest = captured;
        }
        if ((holds(item, a) && first[a + 1] >= kMaxLinksPerPoint) || (holds(item, b) && first[b + 1] >= kMaxLinksPerPoint))
        {
            item.rest = -item.rest - 2; // left out this step (decoded below)
            ++ignored;
            continue;
        }
        if (holds(item, a)) ++first[a + 1];
        if (holds(item, b)) ++first[b + 1];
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
        const auto enter = [&](std::size_t p, std::size_t partner) noexcept {
            if (!holds(item, p)) return;
            const auto at = static_cast<std::size_t>(write[0][p]);
            other[at] = static_cast<std::uint32_t>(partner);
            link[at] = static_cast<std::uint32_t>(index);
            write[0][p] += 1;
        };
        enter(a, b);
        enter(b, a);
    }
    for (auto p = std::size_t{}; p < count; ++p)
        for (auto axis = 0u; axis < 3; ++axis)
        {
            read[axis][p] = end[axis][p];
            velocity[axis][p] = 0;
        }
    if (!(dt > 0) || !std::isfinite(dt) || !constraint_solver_detail::finiteSettings(settings))
    {
        measureBorn();
        return;
    }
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
    // Where the shapes are at the end of a substep (and were at its start): one with a Matrix goes from its last place to
    // the new one in even parts, so what it hits gets the shape's own speed.
    auto posed = std::array<constraint_shapes_detail::PosedShape, kLbMaxConstraintShapes>{};
    const auto shapeCount = std::min(shapes.size(), posed.size());
    for (auto index = std::size_t{}; index < shapeCount; ++index) constraint_shapes_detail::pose(shapes[index], 0, posed[index]);
    for (auto substep = 0u; substep < substeps; ++substep)
    {
        for (auto index = std::size_t{}; index < shapeCount; ++index)
            if (shapes[index].matrix) constraint_shapes_detail::pose(shapes[index], (substep + 1.0) / substeps, posed[index]);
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
                    auto& multiplier = lambda[entry];
                    const auto move = [&](const auto& linkStep) noexcept {
                        multiplier += linkStep.w;
                        sum[0] += linkStep.x;
                        sum[1] += linkStep.y;
                        sum[2] += linkStep.z;
                    };
                    if (item.kind == ConstraintLinkKind::Tether)
                    {
                        move(constraint_formula::LiberaConstraintTetherStep<double>(
                            {d[0], d[1], d[2]}, length, rest * settings.tetherLength, wi, weight[j], relaxation, multiplier));
                        continue;
                    }
                    // Both ends read the same positions, so both see the break in the same pass.
                    if (settings.breakStretch > 0 && length > rest * settings.breakStretch)
                    {
                        item.broken = 1;
                        ++broke;
                        if (recordBreaks) recordBreak(item, rest);
                        continue;
                    }
                    // XPBD: dlambda = (-C - alpha~ lambda) / (w_i + w_j + alpha~), dx_i = w_i dlambda grad C_i. Both
                    // ends compute the same dlambda, so each keeps its own copy of the link's lambda.
                    const auto alpha = item.kind == ConstraintLinkKind::Bend ? bendAlpha : stretchAlpha;
                    move(constraint_formula::LiberaConstraintLinkStep<double>(
                        {d[0], d[1], d[2]}, length, rest, wi, weight[j], alpha, relaxation, multiplier));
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
                    constraint_shapes_detail::pushOut(posed.data(), shapeCount, settings.collideRadius, next);
                    if (friction > 0 && iteration + 1 == iterations)
                        constraint_shapes_detail::rub(posed.data(), shapeCount, settings.collideRadius, friction,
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
            if (item.broken || !(item.rest > 0) || item.kind == ConstraintLinkKind::Tether) continue;
            const auto j = static_cast<std::size_t>(other[entry]);
            const auto x = read[0][p] - read[0][j], y = read[1][p] - read[1][j], z = read[2][p] - read[2][j];
            const auto stretch = std::abs(std::sqrt(x * x + y * y + z * z) / (item.rest * .5 * (restScale[p] + restScale[j])) - 1);
            if (std::isfinite(stretch)) tension[p] = std::max(tension[p], stretch);
        }
    }
    measureBorn();
}

void ConstraintCore::measureBorn() noexcept
{
    if (std::find(born.begin(), born.end(), 1) == born.end()) return;
    const auto point = [&](std::uint64_t id) noexcept { // ids is sorted, and both ends are in it
        return std::lower_bound(ids.begin(), ids.end(), std::pair<std::uint64_t, std::uint32_t>{id, 0})->second;
    };
    for (auto& item : state)
    {
        if (item.broken || item.rest != kUncaptured) continue;
        const auto a = point(item.a), b = point(item.b);
        if (!born[a] && !born[b]) continue;
        const auto x = read[0][a] - read[0][b], y = read[1][a] - read[1][b], z = read[2][a] - read[2][b];
        const auto captured = std::sqrt(x * x + y * y + z * z);
        if (std::isfinite(captured)) item.rest = captured;
    }
}

void ConstraintCore::brokenLinks(std::vector<std::uint64_t>& pairs) const
{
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

bool ConstraintSolver::read(const std::uint8_t* cursor, std::size_t left)
{
    const auto take = [&](auto& value) noexcept {
        if (left < sizeof(value)) return false;
        std::memcpy(&value, cursor, sizeof(value));
        cursor += sizeof(value);
        left -= sizeof(value);
        return true;
    };
    constexpr auto kLbMostSets = std::uint32_t{64}; // merged branches of one ◆ (CpuParticleCompilation.MaximumConstraintBranches)
    constexpr auto kLbLeastCardBytes = std::size_t{96}; // 8 u32, 7 f64, and the counts of its topologies and shapes
    auto flag = std::uint8_t{};
    auto count = std::uint32_t{};
    if (!take(flag) || flag > 1 || !take(count) || count == 0 || count > left / kLbLeastCardBytes) return false;
    scaled = flag == 1;
    cards.resize(count);
    for (auto& card : cards)
    {
        auto& s = card.core.settings;
        auto sets = std::uint32_t{};
        if (!take(card.stretchSource) || !take(card.stretchCount) || !take(card.bendSource) || !take(card.bendCount) ||
            !take(card.tetherSource) || !take(card.tetherCount) ||
            !take(s.iterations) || !take(s.substeps) || !take(s.compliance) || !take(s.bendCompliance) || !take(s.damping) ||
            !take(s.breakStretch) || !take(s.collideRadius) || !take(s.collideFriction) || !take(s.tetherLength) || !take(sets) || sets > left / 4) return false;
        card.topologies.resize(sets);
        for (auto& set : card.topologies)
            if (!take(set)) return false;
        if (card.stretchCount == 0 || card.stretchCount > kLbMostSets || card.bendCount > kLbMostSets ||
            (card.bendCount == 0) != (card.bendSource == ParticleConstraint::kNoSource) || card.tetherCount > kLbMostSets ||
            (card.tetherCount == 0) != (card.tetherSource == ParticleConstraint::kNoSource) ||
            !constraint_solver_detail::finiteSettings(s) || !readConstraintShapes(cursor, left, card.core.shapes)) return false;
    }
    return left == 0;
}

void ConstraintSolver::reserve(std::size_t capacity)
{
    order.resize(capacity);
    for (auto& card : cards) card.core.reserve(capacity, capacity * 8);
}

auto ConstraintSolver::bind(ParticleStorage& storage, std::uint32_t customCount, const Id& system, PointSetLibrary* library) noexcept -> Result
{
    if (customCount < channels + (scaled ? 1 : 0) || storage.customDefaults.size() != customCount) return Result::InvalidBinary;
    base = customCount - channels;
    storage.customDefaults[base + 3] = 1;
    storage.customDefaults[base + 4] = 0;
    if (scaled) storage.customDefaults[base - 1] = 1;
    if (!library) return Result::Ok; // a system without its world (a test): no links; CpuParticleWorld refuses such a package
    const auto links = [&](std::uint32_t first, std::uint32_t sets) noexcept {
        return sets == 0 || (first < library->sources.size() && sets <= library->sources.size() - first);
    };
    for (const auto& card : cards)
    {
        if (!links(card.stretchSource, card.stretchCount) || !links(card.bendSource, card.bendCount) ||
            !links(card.tetherSource, card.tetherCount)) return Result::InvalidBinary;
        for (const auto set : card.topologies)
        {
            if (!links(set, 1)) return Result::InvalidBinary;
            auto& source = *library->sources[set];
            if (!source.topology || source.topologyKind != 0 || source.system != system) return Result::InvalidBinary;
            source.linksOnly = true;
        }
    }
    return Result::Ok;
}

auto ConstraintSolver::begin(ParticleStorage& storage, std::size_t capacity) noexcept -> Result
{
    const auto joins = !cards.front().topologies.empty();
    try
    {
        startInput.clear();
        startSlots.clear();
        for (auto slot = std::size_t{}; slot < capacity; ++slot)
        {
            if (!storage.active[slot]) continue;
            for (auto axis = 0u; axis < 3; ++axis) storage.custom[base + axis][slot] = storage.position[axis][slot];
            if (!joins) continue;
            startInput.push_back(storage.snapshot(static_cast<std::uint32_t>(slot)));
            startSlots.push_back(static_cast<std::uint32_t>(slot));
        }
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    return Result::Ok;
}

auto ConstraintSolver::run(ParticleStorage& storage, std::size_t capacity, double time, double dt, std::uint64_t firstNew,
    PointSetLibrary* library) noexcept -> Result
{
    for (auto card = std::size_t{}; card < cards.size(); ++card)
    {
        if (library && !cards[card].topologies.empty())
            if (const auto linked = library->playsOn(linkTopologies(card, storage, capacity, time, firstNew, *library)); linked != Result::Ok) return linked;
        if (const auto solved = solve(card, storage, capacity, dt, firstNew, library); solved != Result::Ok) return solved;
    }
    return Result::Ok;
}

auto ConstraintSolver::linkTopologies(std::size_t card, const ParticleStorage& storage, std::size_t capacity, double time,
    std::uint64_t firstNew, PointSetLibrary& library) noexcept -> Result
{
    try
    {
        linkInput.clear();
        linkSlots.clear();
        auto start = std::size_t{};
        for (auto slot = std::size_t{}; slot < capacity; ++slot)
        {
            if (!storage.active[slot]) continue;
            linkSlots.push_back(static_cast<std::uint32_t>(slot));
            if (card == 0 && storage.id[slot] < firstNew)
            {
                while (start < startSlots.size() && startSlots[start] < slot) ++start; // one that Update ended
                if (start < startSlots.size() && startSlots[start] == slot)
                {
                    linkInput.push_back(startInput[start++]);
                    continue;
                }
            }
            linkInput.push_back(storage.snapshot(static_cast<std::uint32_t>(slot)));
        }
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    for (const auto set : cards[card].topologies)
    {
        auto& source = *library.sources[set];
        // More particles than the rule takes: it keeps the first ones, as the topologies after the Constraints do.
        const auto count = std::min(linkInput.size(), std::size_t{source.topologyMax});
        if (const auto joined = library.updateSurface(source); joined != Result::Ok) return joined;
        if (source.joinsGroups) // #524
        {
            try { source.groups.assign(count, 0.0f); }
            catch (const std::bad_alloc&) { return Result::InsufficientWork; }
            if (source.joinSlot < storage.custom.size())
                for (auto index = std::size_t{}; index < count; ++index) source.groups[index] = storage.custom[source.joinSlot][linkSlots[index]];
            if (const auto given = libera_ribbon_topology_set_groups(source.topology, source.groups.data(), static_cast<std::uint32_t>(count));
                given != LIBERA_OK) return static_cast<Result>(given);
        }
        if (libera_ribbon_topology_reads_timing(source.topology) != 0) // #98
        {
            try { source.timing.resize(count); }
            catch (const std::bad_alloc&) { return Result::InsufficientWork; }
            for (auto index = std::size_t{}; index < count; ++index)
                source.timing[index] = {storage.age[linkSlots[index]], storage.life[linkSlots[index]]};
            if (const auto given = libera_ribbon_topology_set_timing(source.topology,
                    reinterpret_cast<const LiberaCpuParticleTiming*>(source.timing.data()), static_cast<std::uint32_t>(count)); given != LIBERA_OK)
                return static_cast<Result>(given);
        }
        const auto status = libera_ribbon_topology_update(source.topology, time,
            reinterpret_cast<const LiberaCpuParticleSnapshot*>(linkInput.data()), static_cast<std::uint32_t>(count));
        if (status != LIBERA_OK) return status == LIBERA_INSUFFICIENT_WORK ? Result::InsufficientWork : static_cast<Result>(status);
    }
    return Result::Ok;
}

auto ConstraintSolver::solve(std::size_t card, ParticleStorage& storage, std::size_t capacity, double dt, std::uint64_t firstNew,
    const PointSetLibrary* library) noexcept -> Result
{
    auto& constraint = cards[card];
    auto& core = constraint.core;
    auto& position = storage.position;
    auto& custom = storage.custom;
    core.clearLinks();
    const auto add = [&](std::uint32_t source, std::uint32_t sets, ConstraintLinkKind kind) noexcept {
        for (auto set = std::size_t{source}; library && set < std::size_t{source} + sets && set < library->sources.size(); ++set)
        {
            if (!library->sources[set]->topology) continue;
            const auto& links = library->sources[set]->topology->links;
            core.setLinks(links.data(), links.size(), kind);
        }
    };
    add(constraint.stretchSource, constraint.stretchCount, ConstraintLinkKind::Stretch);
    add(constraint.bendSource, constraint.bendCount, ConstraintLinkKind::Bend);
    add(constraint.tetherSource, constraint.tetherCount, ConstraintLinkKind::Tether);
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
        {
            core.born[p] = 1;
            for (auto axis = 0u; card == 0 && axis < 3; ++axis) custom[base + axis][slot] = position[axis][slot];
        }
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
    // Every particle with a bound link takes the solved position (a non-finite one keeps the position it came with) and
    // the last substep's velocity, as on GPU. Tension is the largest of all Constraints, 0 without links.
    const auto keep = 1 - core.settings.damping;
    // A particle keeps floats: a number beyond them is none (#581).
    const auto kept = [](double value) noexcept { return std::abs(value) <= std::numeric_limits<float>::max(); };
    for (auto p = std::size_t{}; p < count; ++p)
    {
        const auto slot = order[p];
        auto& tension = custom[base + 4][slot];
        tension = card == 0 ? core.tension[p] : std::max<double>(tension, core.tension[p]);
        if (!core.bound[p]) continue;
        const auto finite = kept(core.read[0][p]) && kept(core.read[1][p]) && kept(core.read[2][p]);
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto velocity = finite ? core.velocity[axis][p] : (position[axis][slot] - custom[base + axis][slot]) / dt * keep;
            if (finite) position[axis][slot] = core.read[axis][p];
            if (kept(velocity)) storage.velocity[axis][slot] = velocity;
        }
    }
    return Result::Ok;
}

void ConstraintSolver::brokenLinks(std::uint32_t constraints, std::vector<std::uint64_t>& pairs) const
{
    pairs.clear();
    for (auto card = std::size_t{}; card < cards.size(); ++card)
    {
        if ((constraints >> std::min<std::size_t>(card, 31) & 1u) == 0) continue;
        cards[card].core.brokenLinks(pairs);
    }
}
}
