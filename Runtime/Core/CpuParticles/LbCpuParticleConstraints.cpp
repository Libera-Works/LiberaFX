// Constraint Solver for CPU particles (#108, docs/design/constraints.md): XPBD distance links between
// particles named by spawn id (Chain / Grid patterns, optional Bend links), pins through InvMass, and links
// that break past a stretch ratio. Substeps re-predict positions from the Update velocity; each substep runs
// Jacobi iterations on the owner side with an accumulated Lagrange multiplier per link: every particle computes
// its own correction from the previous iteration's positions, so the result does not depend on particle order.
#include "LbCpuParticlesInternal.h"

namespace liberafx::cpu_particle_detail {
namespace constraint_solver_detail {
// Spawn index of link `link`'s partner for spawn index k, or -1 when the pattern has no such link.
// Chain (size = particles per strand): 0 k-1, 1 k+1, 4 k-2, 5 k+2, all inside k's strand.
// Grid (size = row width): 0 k-1, 1 k+1, 4 k-2, 5 k+2 inside k's row; 2 k-w, 3 k+w, 6 k-2w, 7 k+2w.
inline auto partnerIndex(const ConstraintSolver& solver, std::uint64_t k, std::uint32_t link) noexcept -> std::int64_t
{
    const auto grid = solver.pattern == 1;
    if (link >= 4 && !solver.bend) return -1;
    const auto acrossRows = link == 2 || link == 3 || link == 6 || link == 7;
    if (acrossRows && !grid) return -1;
    const auto size = static_cast<std::int64_t>(solver.size);
    const auto step = acrossRows ? size : 1;
    const auto reach = link >= 4 ? 2 : 1;
    const auto offset = (link % 2 == 0 ? -1 : 1) * reach * step;
    const auto partner = static_cast<std::int64_t>(k) + offset;
    if (partner < 0) return -1;
    // Along a strand or row the partner stays in k's group; strands and rows never join.
    if (!acrossRows && partner / size != static_cast<std::int64_t>(k) / size) return -1;
    return partner;
}

inline auto whole(double value, double minimum, double maximum) noexcept -> bool
{
    return std::isfinite(value) && std::floor(value) == value && value >= minimum && value <= maximum;
}
}

void ConstraintSolver::reserve(std::size_t capacity)
{
    order.resize(capacity);
    ids.resize(capacity);
    partners.resize(capacity * links);
    for (auto axis = 0u; axis < 3; ++axis)
    {
        read[axis].resize(capacity);
        write[axis].resize(capacity);
    }
    weight.resize(capacity);
    bound.resize(capacity);
    lambda.resize(capacity * links);
    for (auto axis = 0u; axis < 3; ++axis) start[axis].resize(capacity);
}

auto ConstraintSolver::bind(ParticleStorage& storage, std::uint32_t customCount) noexcept -> Result
{
    if (customCount < channels || storage.customDefaults.size() != customCount) return Result::InvalidBinary;
    base = customCount - channels;
    storage.customDefaults[base + 3] = 1;
    for (auto link = 0u; link < links; ++link) storage.customDefaults[base + 4 + link] = kUncaptured;
    requested = false;
    return Result::Ok;
}

auto ConstraintSolver::configure(const double* inputs) noexcept -> Result
{
    using constraint_solver_detail::whole;
    // Three four-lane records: layout, solve, response.
    const auto valid = whole(inputs[0], 0, 1) && whole(inputs[1], 2, 1000000) && whole(inputs[2], 0, 1) &&
        whole(inputs[3], base, base) && whole(inputs[4], 1, 32) && whole(inputs[5], 1, 8) &&
        std::isfinite(inputs[6]) && inputs[6] >= 0 && std::isfinite(inputs[7]) && inputs[7] >= 0 &&
        std::isfinite(inputs[8]) && inputs[8] >= 0 && inputs[8] <= 1 &&
        std::isfinite(inputs[9]) && (inputs[9] == 0 || inputs[9] > 1);
    if (!valid) return Result::InvalidArgument;
    pattern = static_cast<std::uint32_t>(inputs[0]);
    size = static_cast<std::uint32_t>(inputs[1]);
    bend = inputs[2] != 0;
    iterations = static_cast<std::uint32_t>(inputs[4]);
    substeps = static_cast<std::uint32_t>(inputs[5]);
    compliance = inputs[6];
    bendCompliance = inputs[7];
    damping = inputs[8];
    breakStretch = inputs[9];
    requested = true;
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

auto ConstraintSolver::solve(ParticleStorage& storage, std::size_t capacity, double dt, std::uint64_t nextId,
    std::uint64_t firstNew) noexcept -> Result
{
    requested = false;
    auto& position = storage.position;
    auto& custom = storage.custom;
    // The id -> slot map of this step: active slots, then their ids sorted (ids are unique in a system).
    auto count = std::size_t{};
    for (auto slot = std::size_t{}; slot < capacity; ++slot)
    {
        if (storage.active[slot]) order[count++] = static_cast<std::uint32_t>(slot);
    }
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto slot = order[index];
        ids[index] = {storage.id[slot], static_cast<std::uint32_t>(index)};
        // A particle born in this step starts the step where Spawn placed it.
        if (storage.id[slot] >= firstNew)
            for (auto axis = 0u; axis < 3; ++axis) custom[base + axis][slot] = position[axis][slot];
        const auto mass = custom[base + 3][slot];
        weight[index] = std::isfinite(mass) && mass > 0 ? mass : 0;
        for (auto axis = 0u; axis < 3; ++axis) read[axis][index] = position[axis][slot];
    }
    std::sort(ids.begin(), ids.begin() + static_cast<std::ptrdiff_t>(count));
    const auto find = [&](std::uint64_t id) noexcept -> std::int32_t {
        const auto end = ids.begin() + static_cast<std::ptrdiff_t>(count);
        const auto found = std::lower_bound(ids.begin(), end, std::pair<std::uint64_t, std::uint32_t>{id, 0});
        return found != end && found->first == id ? static_cast<std::int32_t>(found->second) : -1;
    };
    const auto distance = [&](std::size_t a, std::size_t b) noexcept {
        const auto x = read[0][a] - read[0][b], y = read[1][a] - read[1][b], z = read[2][a] - read[2][b];
        return std::sqrt(x * x + y * y + z * z);
    };
    // Bind each link: a partner not born yet waits, a dead one unbinds the link for good, and the rest
    // length is captured the first step both ends are alive (both ends compute the same value).
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto slot = order[index];
        const auto spawnIndex = storage.id[slot] - 1;
        bound[index] = 0;
        for (auto link = 0u; link < links; ++link)
        {
            auto& partner = partners[index * links + link];
            partner = -1;
            auto& rest = custom[base + 4 + link][slot];
            if (rest < kUncaptured - 0.5) continue; // broken
            const auto partnerSpawn = constraint_solver_detail::partnerIndex(*this, spawnIndex, link);
            if (partnerSpawn < 0) continue;
            const auto partnerId = static_cast<std::uint64_t>(partnerSpawn) + 1;
            if (partnerId >= nextId) continue; // not born yet
            const auto other = find(partnerId);
            if (other < 0)
            {
                rest = kBroken; // died: the link never binds another particle
                continue;
            }
            if (rest < 0)
            {
                const auto captured = distance(index, static_cast<std::size_t>(other));
                if (!std::isfinite(captured)) continue;
                rest = captured;
            }
            partner = other;
            bound[index] = 1;
        }
    }
    if (!(dt > 0) || !std::isfinite(dt)) return Result::Ok;
    const auto h = dt / substeps;
    const auto stretchAlpha = compliance / (h * h);
    const auto bendAlpha = bendCompliance / (h * h);
    // Jacobi over-relaxation (as the GPU kernel's Relaxation 1.5): both ends of a link scale its multiplier step
    // by 1.5 / (links a particle has in the pattern), the same for every particle. It changes only how fast a
    // step converges, not what it converges to (the XPBD fixed point C + alpha~ * lambda = 0).
    const auto relaxation = 1.5 / ((pattern == 1 ? 4.0 : 2.0) * (bend ? 2.0 : 1.0));
    // Substep 0 starts at the step-start position x0 and predicts x0 + v h with the Update velocity
    // v = (x_update - x0) / dt (the Update path, cut into substeps).
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto slot = order[index];
        auto finite = true;
        for (auto axis = 0u; axis < 3; ++axis) finite = finite && std::isfinite(custom[base + axis][slot]);
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto x0 = finite ? custom[base + axis][slot] : read[axis][index];
            start[axis][index] = x0;
            read[axis][index] = x0 + (read[axis][index] - x0) / substeps;
        }
    }
    for (auto substep = 0u; substep < substeps; ++substep)
    {
        std::fill(lambda.begin(), lambda.begin() + static_cast<std::ptrdiff_t>(count * links), 0.0);
        for (auto iteration = 0u; iteration < iterations; ++iteration)
        {
            for (auto index = std::size_t{}; index < count; ++index)
            {
                const auto slot = order[index];
                const double xi[3] = {read[0][index], read[1][index], read[2][index]};
                const auto wi = weight[index];
                double sum[3] = {};
                for (auto link = 0u; link < links; ++link)
                {
                    auto& partner = partners[index * links + link];
                    if (partner < 0) continue;
                    const auto other = static_cast<std::size_t>(partner);
                    auto& rest = custom[base + 4 + link][slot];
                    const double d[3] = {xi[0] - read[0][other], xi[1] - read[1][other], xi[2] - read[2][other]};
                    const auto length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    // Both ends read the same positions, so both break a symmetric link in the same pass.
                    if (breakStretch > 0 && length > rest * breakStretch)
                    {
                        rest = kBroken;
                        partner = -1;
                        continue;
                    }
                    if (!(length > 0)) continue;
                    // XPBD: dlambda = (-C - alpha~ lambda) / (w_i + w_j + alpha~), dx_i = w_i dlambda grad C_i.
                    // Both ends compute the same dlambda (same positions, weights and lambda), so each keeps
                    // its own copy of the link's lambda; a pinned end still updates it.
                    const auto alpha = link >= 4 ? bendAlpha : stretchAlpha;
                    const auto denominator = wi + weight[other] + alpha;
                    if (!(denominator > 0)) continue;
                    auto& multiplier = lambda[index * links + link];
                    const auto step = relaxation * (-(length - rest) - alpha * multiplier) / denominator;
                    if (!std::isfinite(step)) continue;
                    multiplier += step;
                    for (auto axis = 0u; axis < 3; ++axis) sum[axis] += wi * step * d[axis] / length;
                }
                auto finite = true;
                double next[3];
                for (auto axis = 0u; axis < 3; ++axis)
                {
                    next[axis] = xi[axis] + sum[axis];
                    finite = finite && std::isfinite(next[axis]);
                }
                // A non-finite correction is dropped for this pass.
                for (auto axis = 0u; axis < 3; ++axis) write[axis][index] = finite ? next[axis] : xi[axis];
            }
            std::swap(read, write);
        }
        if (substep + 1 == substeps) break;
        // The next substep: velocity from this substep's motion, then predict again.
        for (auto index = std::size_t{}; index < count; ++index)
            for (auto axis = 0u; axis < 3; ++axis)
            {
                const auto solved = read[axis][index];
                const auto predicted = solved + (solved - start[axis][index]);
                start[axis][index] = solved;
                if (std::isfinite(predicted)) read[axis][index] = predicted;
            }
    }
    // Every particle with a bound link takes the solved position (a non-finite one keeps the Update position)
    // and the last substep's velocity: v = (x - x_substep_start) / h * (1 - damping), as on GPU.
    const auto keep = 1 - damping;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        if (!bound[index]) continue;
        const auto slot = order[index];
        const auto finite = std::isfinite(read[0][index]) && std::isfinite(read[1][index]) && std::isfinite(read[2][index]);
        if (finite)
            for (auto axis = 0u; axis < 3; ++axis) position[axis][slot] = read[axis][index];
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto velocity = finite ? (read[axis][index] - start[axis][index]) / h * keep
                                         : (position[axis][slot] - custom[base + axis][slot]) / dt * keep;
            if (std::isfinite(velocity)) storage.velocity[axis][slot] = velocity;
        }
    }
    return Result::Ok;
}
}
