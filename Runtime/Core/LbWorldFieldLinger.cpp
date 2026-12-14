#include "LbWorldField.h"
#include "liberafx/math/LbDeterministicMath.h"
#include "LbWorldFieldInternal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

// The world's shared wind grid (world-layers.md §4.6 "lingering wind").
namespace liberafx::world_field
{
using detail::lingerLookup;
using detail::sampleAttractors;

std::uint32_t LingerGrid::intern(const std::vector<std::string> &tags)
{
    for (std::size_t i = 0; i < tagSets_.size(); ++i)
        if (tagSets_[i] == tags) return static_cast<std::uint32_t>(i);
    tagSets_.push_back(tags);
    return static_cast<std::uint32_t>(tagSets_.size() - 1);
}

void LingerGrid::step(double dt)
{
    if (!(dt > 0) || cells_.empty()) return;
    // Spread to the six neighbours (explicit diffusion, at most 1/6 per step), then fade.
    const auto k = std::min(1.0 / 6.0, dt * 0.5);
    auto next = std::unordered_map<Key, Cell, KeyHash>{};
    next.reserve(cells_.size() * 2);
    for (const auto &[key, cell] : cells_)
    {
        const auto fade = cell.held ? 1.0 : liberafx::math::deterministic::exp(-dt / cell.tau);
        auto add = [&](const Key &target, double share) {
            auto &into = next[target];
            for (auto axis = 0; axis < 3; ++axis) into.v[axis] += cell.v[axis] * share * fade;
            into.tau = std::max(into.tau, cell.tau);
        };
        add(key, 1.0 - 6.0 * k);
        const std::int32_t offsets[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        if (k > 0)
            for (const auto &o : offsets) add(Key{key.tags, key.x + o[0], key.y + o[1], key.z + o[2]}, k);
    }
    for (auto it = next.begin(); it != next.end();)
    {
        const auto &v = it->second.v;
        it = v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 1e-8 ? next.erase(it) : std::next(it);
    }
    cells_ = std::move(next);
}

void LingerGrid::deposit(const Attractor &attractor, const std::vector<std::string> &tags, double dt)
{
    if (!(dt > 0) || !(attractor.linger > 0)) return;
    const auto alpha = 1.0 - liberafx::math::deterministic::exp(-dt / 0.1);
    const auto tagIndex = intern(tags);
    double reach[3];
    for (auto k = 0; k < 3; ++k)
    {
        reach[k] = attractor.radius;
        if (attractor.shape == PublishShape::Box)
            for (auto axis = 0; axis < 3; ++axis) reach[k] += std::abs(attractor.axes[axis][k]) * attractor.extent[axis];
        else if (attractor.shape == PublishShape::Capsule)
            reach[k] += std::abs(attractor.axes[1][k]) * attractor.extent[1];
    }
    std::int64_t lo[3], hi[3];
    auto cells = 1.0;
    for (auto k = 0; k < 3; ++k)
    {
        lo[k] = static_cast<std::int64_t>(std::floor((attractor.position[k] - reach[k]) / cell_));
        hi[k] = static_cast<std::int64_t>(std::floor((attractor.position[k] + reach[k]) / cell_));
        cells *= static_cast<double>(hi[k] - lo[k] + 1);
    }
    if (!(cells <= static_cast<double>(kMaxDeposit))) return; // too fine for this grid: the Field does not linger
    const auto single = std::vector<Attractor>{attractor};
    for (auto z = lo[2]; z <= hi[2]; ++z)
        for (auto y = lo[1]; y <= hi[1]; ++y)
            for (auto x = lo[0]; x <= hi[0]; ++x)
            {
                const double p[3] = {(static_cast<double>(x) + 0.5) * cell_, (static_cast<double>(y) + 0.5) * cell_,
                                     (static_cast<double>(z) + 0.5) * cell_};
                auto sample = Sample{};
                double direction[3]{}, force[3]{}, nearest[3]{};
                sampleAttractors(single, Combine::Add, p, sample, direction, force, nearest);
                if (sample.count == 0) continue;
                auto &cell = cells_[Key{tagIndex, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), static_cast<std::int32_t>(z)}];
                for (auto k = 0; k < 3; ++k) cell.v[k] += (force[k] - cell.v[k]) * alpha;
                cell.tau = std::max(cell.tau, attractor.linger);
                cell.held = true;
            }
}

void LingerGrid::block(QueryMode mode, const std::vector<std::string> &query, Binding &binding) const
{
    auto matched = std::vector<char>(tagSets_.size(), 0);
    auto any = false;
    for (std::size_t i = 0; i < tagSets_.size(); ++i)
        any |= (matched[i] = queryMatches(mode, query, tagSets_[i]) ? 1 : 0) != 0;
    if (!any) return;
    std::int64_t lo[3] = {INT64_MAX, INT64_MAX, INT64_MAX}, hi[3] = {INT64_MIN, INT64_MIN, INT64_MIN};
    for (const auto &[key, cell] : cells_)
    {
        if (!matched[key.tags]) continue;
        const std::int64_t c[3] = {key.x, key.y, key.z};
        for (auto k = 0; k < 3; ++k)
        {
            lo[k] = std::min(lo[k], c[k]);
            hi[k] = std::max(hi[k], c[k]);
        }
    }
    if (lo[0] > hi[0]) return;
    // One empty cell around the cells so the lookup fades out at the edges.
    auto total = std::int64_t{1};
    for (auto k = 0; k < 3; ++k)
    {
        lo[k] -= 1;
        binding.lingerDims[k] = std::min<std::int64_t>(hi[k] + 1 - lo[k] + 1, 64);
        total *= binding.lingerDims[k];
        binding.lingerOrigin[k] = static_cast<double>(lo[k]) * cell_;
    }
    if (total > static_cast<std::int64_t>(kMaxBlock)) binding.lingerDims[2] = std::max<std::int64_t>(1, kMaxBlock / (binding.lingerDims[0] * binding.lingerDims[1]));
    if (hi[0] + 2 - lo[0] > 64 || hi[1] + 2 - lo[1] > 64 || hi[2] + 2 - lo[2] > binding.lingerDims[2]) binding.truncated = true;
    binding.lingerCell = cell_;
    binding.linger.assign(static_cast<std::size_t>(binding.lingerDims[0] * binding.lingerDims[1] * binding.lingerDims[2]) * 3, 0.0f);
    for (const auto &[key, cell] : cells_)
    {
        if (!matched[key.tags]) continue;
        const std::int64_t c[3] = {key.x - lo[0], key.y - lo[1], key.z - lo[2]};
        if (c[0] >= binding.lingerDims[0] || c[1] >= binding.lingerDims[1] || c[2] >= binding.lingerDims[2]) continue;
        const auto index = static_cast<std::size_t>((c[2] * binding.lingerDims[1] + c[1]) * binding.lingerDims[0] + c[0]) * 3;
        for (auto k = 0; k < 3; ++k) binding.linger[index + k] += static_cast<float>(cell.v[k]);
    }
}

void LingerGrid::sample(QueryMode mode, const std::vector<std::string> &query, const double p[3], double out[3]) const
{
    auto binding = Binding{};
    block(mode, query, binding);
    lingerLookup(binding, p, out);
}

} // namespace liberafx::world_field
