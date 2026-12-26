#include "LbWorldField.h"
#include "../Math/LbDeterministicMath.h"
#include "LbWorldFieldInternal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>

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

namespace world_field_linger_detail
{
constexpr std::int64_t kLbSignOffset = std::int64_t{1} << 31;
constexpr std::int64_t kLbMaxBlockAxis = 64;
std::uint64_t pack(std::int64_t high, std::int64_t low) noexcept
{
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(high)) << 32) | static_cast<std::uint32_t>(low);
}
std::int64_t floorDiv(std::int64_t value, std::int64_t by) noexcept
{
    return value >= 0 ? value / by : -((by - 1 - value) / by);
}
} // namespace world_field_linger_detail
using namespace world_field_linger_detail;

LingerGrid::Key LingerGrid::Key::of(std::uint32_t tags, std::int64_t z, std::int64_t y, std::int64_t row) noexcept
{
    return {pack(tags, z + kLbSignOffset), pack(y + kLbSignOffset, row + kLbSignOffset)};
}
std::int64_t LingerGrid::Key::z() const noexcept { return static_cast<std::int64_t>(high & 0xffffffffu) - kLbSignOffset; }
std::int64_t LingerGrid::Key::y() const noexcept { return static_cast<std::int64_t>(low >> 32) - kLbSignOffset; }
std::int64_t LingerGrid::Key::row() const noexcept { return static_cast<std::int64_t>(low & 0xffffffffu) - kLbSignOffset; }

void LingerGrid::clear() noexcept
{
    rows_.clear();
    cells_ = 0;
}

void LingerGrid::add(const LingerGrid &other, const std::array<double, 3> &offset)
{
    std::int64_t shift[3];
    for (auto k = 0; k < 3; ++k) shift[k] = static_cast<std::int64_t>(std::floor(offset[k] / cell_ + 0.5));
    auto all = rows_;
    for (const auto &from : other.rows_)
    {
        const auto tags = intern(other.tagSets_[from.key.tags()]);
        for (auto cell = 0; cell < kRowCells; ++cell)
        {
            if (!(from.tau[cell] > 0)) continue;
            const auto x = from.key.row() * kRowCells + cell + shift[0], along = floorDiv(x, kRowCells);
            const auto key = Key::of(tags, from.key.z() + shift[2], from.key.y() + shift[1], along);
            if (all.empty() || !(all.back().key == key))
            {
                all.push_back(Row{});
                all.back().key = key;
            }
            const auto slot = static_cast<std::size_t>(x - along * kRowCells);
            for (auto k = 0; k < 3; ++k) all.back().v[k][slot] += from.v[k][cell];
            all.back().tau[slot] = std::max(all.back().tau[slot], from.tau[cell]);
            if ((from.held >> cell) & 1u) all.back().held |= 1u << slot;
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const Row &a, const Row &b) { return a.key < b.key; });
    next_.clear();
    cells_ = 0;
    for (const auto &row : all)
    {
        if (next_.empty() || !(next_.back().key == row.key))
            next_.push_back(row);
        else
        {
            auto &out = next_.back();
            for (auto cell = 0; cell < kRowCells; ++cell)
            {
                for (auto k = 0; k < 3; ++k) out.v[k][cell] += row.v[k][cell];
                out.tau[cell] = std::max(out.tau[cell], row.tau[cell]);
            }
            out.held |= row.held;
        }
    }
    for (const auto &row : next_) cells_ += static_cast<std::size_t>(std::count_if(row.tau, row.tau + kRowCells, [](double tau) { return tau > 0; }));
    rows_.swap(next_);
}

void LingerGrid::step(double dt)
{
    if (!(dt > 0) || rows_.empty()) return;
    // Spread to the six neighbours (explicit diffusion, at most 1/6 per step), then fade.
    const auto k = std::min(1.0 / 6.0, dt * 0.5);
    const auto keep = 1.0 - 6.0 * k;
    shares_.resize(rows_.size());
    auto lastTau = -1.0, lastFade = 1.0;
    for (std::size_t index = 0; index < rows_.size(); ++index)
    {
        const auto &row = rows_[index];
        double fade[kRowCells];
        for (auto x = 0; x < kRowCells; ++x)
        {
            fade[x] = 1.0;
            if (!(row.tau[x] > 0) || ((row.held >> x) & 1u) != 0) continue;
            if (row.tau[x] != lastTau)
            {
                lastTau = row.tau[x];
                lastFade = liberafx::math::deterministic::exp(-dt / lastTau);
            }
            fade[x] = lastFade;
        }
        auto &share = shares_[index];
        for (auto axis = 0; axis < 3; ++axis)
            for (auto x = 0; x < kRowCells; ++x)
            {
                share.keep[axis][x] = row.v[axis][x] * keep * fade[x];
                share.give[axis][x] = row.v[axis][x] * k * fade[x];
            }
    }
    // Every row next to a row may hold wind now. The rows are sorted, so the seven lists "each row, moved by one step
    // of a direction" are sorted too, and one walk over all seven meets each output row once with its sources.
    // The order of the directions is the order the shares are added in: the cell itself, -x, +x, -y, +y, -z, +z.
    const std::int64_t moves[7][3] = {{0, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}}; // z, y, row
    std::size_t at[7]{};
    Key heads[7];
    const auto count = rows_.size();
    const auto head = [&](int move) {
        const auto &key = rows_[at[move]].key;
        return Key::of(key.tags(), key.z() + moves[move][0], key.y() + moves[move][1], key.row() + moves[move][2]);
    };
    for (auto move = 0; move < 7; ++move) heads[move] = head(move);
    next_.clear();
    cells_ = 0;
    for (;;)
    {
        auto first = -1;
        for (auto move = 0; move < 7; ++move)
            if (at[move] < count && (first < 0 || heads[move] < heads[first])) first = move;
        if (first < 0) break;
        const auto key = heads[first];
        const Share *from[7]{};
        const Row *source[7]{};
        for (auto move = 0; move < 7; ++move)
            if (at[move] < count && heads[move] == key)
            {
                from[move] = &shares_[at[move]];
                source[move] = &rows_[at[move]];
                if (++at[move] < count) heads[move] = head(move);
            }
        next_.emplace_back();
        auto &out = next_.back();
        out.key = key;
        out.held = 0;
        for (auto axis = 0; axis < 3; ++axis)
        {
            auto *v = out.v[axis];
            for (auto x = 0; x < kRowCells; ++x) v[x] = from[0] ? from[0]->keep[axis][x] : 0.0;
            if (from[1]) v[0] += from[1]->give[axis][kRowCells - 1];
            if (from[0])
            {
                const auto *give = from[0]->give[axis];
                for (auto x = 1; x < kRowCells; ++x) v[x] += give[x - 1];
                for (auto x = 0; x + 1 < kRowCells; ++x) v[x] += give[x + 1];
            }
            if (from[2]) v[kRowCells - 1] += from[2]->give[axis][0];
            for (auto move = 3; move < 7; ++move)
                if (from[move])
                    for (auto x = 0; x < kRowCells; ++x) v[x] += from[move]->give[axis][x];
        }
        auto *tau = out.tau;
        for (auto x = 0; x < kRowCells; ++x) tau[x] = source[0] ? source[0]->tau[x] : 0.0;
        if (source[0])
            for (auto x = 0; x < kRowCells; ++x)
            {
                if (x > 0) tau[x] = std::max(tau[x], source[0]->tau[x - 1]);
                if (x + 1 < kRowCells) tau[x] = std::max(tau[x], source[0]->tau[x + 1]);
            }
        if (source[1]) tau[0] = std::max(tau[0], source[1]->tau[kRowCells - 1]);
        if (source[2]) tau[kRowCells - 1] = std::max(tau[kRowCells - 1], source[2]->tau[0]);
        for (auto move = 3; move < 7; ++move)
            if (source[move])
                for (auto x = 0; x < kRowCells; ++x) tau[x] = std::max(tau[x], source[move]->tau[x]);
        auto live = std::size_t{};
        for (auto x = 0; x < kRowCells; ++x)
        {
            const double v[3] = {out.v[0][x], out.v[1][x], out.v[2][x]};
            if (tau[x] > 0 && !(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 1e-8))
            {
                ++live;
                continue;
            }
            for (auto axis = 0; axis < 3; ++axis) out.v[axis][x] = 0;
            tau[x] = 0;
        }
        if (live == 0) next_.pop_back();
        cells_ += live;
    }
    rows_.swap(next_);
}

// The row of a key a deposit writes; deposits visit their keys in order, so a new row goes to the end of added_.
LingerGrid::Row &LingerGrid::rowAt(const Key &key)
{
    const auto found = std::lower_bound(rows_.begin(), rows_.end(), key, [](const Row &row, const Key &value) { return row.key < value; });
    if (found != rows_.end() && found->key == key) return *found;
    if (added_.empty() || !(added_.back().key == key))
    {
        added_.emplace_back();
        auto &row = added_.back();
        row = Row{};
        row.key = key;
    }
    return added_.back();
}

void LingerGrid::mergeAdded()
{
    if (added_.empty()) return;
    next_.clear();
    next_.reserve(rows_.size() + added_.size());
    std::merge(rows_.begin(), rows_.end(), added_.begin(), added_.end(), std::back_inserter(next_),
               [](const Row &a, const Row &b) { return a.key < b.key; });
    rows_.swap(next_);
    added_.clear();
}

bool LingerGrid::deposit(const Attractor &attractor, const std::vector<std::string> &tags, double dt)
{
    if (!(dt > 0) || !(attractor.linger > 0)) return true;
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
    if (!(cells <= static_cast<double>(kMaxDeposit))) return false; // too large for this grid: the Field does not linger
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
                const auto along = floorDiv(x, kRowCells);
                auto &row = rowAt(Key::of(tagIndex, z, y, along));
                const auto slot = static_cast<std::size_t>(x - along * kRowCells);
                if (!(row.tau[slot] > 0)) ++cells_;
                for (auto k = 0; k < 3; ++k) row.v[k][slot] += (force[k] - row.v[k][slot]) * alpha;
                row.tau[slot] = std::max(row.tau[slot], attractor.linger);
                row.held |= 1u << slot;
            }
    mergeAdded();
    return true;
}

void LingerGrid::block(QueryMode mode, const std::vector<std::string> &query, const double at[3], Binding &binding) const
{
    auto few = std::array<char, 64>{}; // an effect world has a few sets of tags: no memory for them
    auto many = std::vector<char>(tagSets_.size() > few.size() ? tagSets_.size() : 0, 0);
    auto *matched = many.empty() ? few.data() : many.data();
    auto any = false;
    for (std::size_t i = 0; i < tagSets_.size(); ++i)
        any |= (matched[i] = queryMatches(mode, query, tagSets_[i]) ? 1 : 0) != 0;
    if (!any) return;
    std::int64_t lo[3] = {INT64_MAX, INT64_MAX, INT64_MAX}, hi[3] = {INT64_MIN, INT64_MIN, INT64_MIN};
    for (const auto &row : rows_)
    {
        if (!matched[row.key.tags()]) continue;
        auto from = 0, to = kRowCells - 1; // a row holds at least one cell
        while (!(row.tau[from] > 0)) ++from;
        while (!(row.tau[to] > 0)) --to;
        const auto start = row.key.row() * kRowCells;
        const std::int64_t low[3] = {start + from, row.key.y(), row.key.z()}, high[3] = {start + to, low[1], low[2]};
        for (auto k = 0; k < 3; ++k)
        {
            lo[k] = std::min(lo[k], low[k]);
            hi[k] = std::max(hi[k], high[k]);
        }
    }
    if (lo[0] > hi[0]) return;
    // One empty cell around the cells so the lookup fades out at the edges. Long axes share one limit, so that the block
    // reaches as far to every side (40 cells when all three are long).
    std::int64_t size[3]{};
    for (auto k = 0; k < 3; ++k) size[k] = hi[k] - lo[k] + 3;
    const auto cells = [&](std::int64_t limit) { return std::min(size[0], limit) * std::min(size[1], limit) * std::min(size[2], limit); };
    auto limit = kLbMaxBlockAxis;
    while (cells(limit) > static_cast<std::int64_t>(kMaxBlock)) --limit;
    for (auto k = 0; k < 3; ++k)
    {
        lo[k] -= 1;
        binding.lingerDims[k] = std::min(size[k], limit);
        if (const auto left = size[k] - binding.lingerDims[k]; left > 0)
        {
            // #406: more wind than the block holds. It lies around the reader, but not past the wind.
            const auto offset = std::floor(at[k] / cell_) - static_cast<double>(lo[k] + binding.lingerDims[k] / 2);
            if (offset > 0) lo[k] += offset < static_cast<double>(left) ? static_cast<std::int64_t>(offset) : left;
            binding.truncated = true;
        }
        binding.lingerOrigin[k] = static_cast<double>(lo[k]) * cell_;
    }
    binding.lingerCell = cell_;
    binding.linger.assign(static_cast<std::size_t>(binding.lingerDims[0] * binding.lingerDims[1] * binding.lingerDims[2]) * 3, 0.0f);
    for (const auto &row : rows_)
    {
        if (!matched[row.key.tags()]) continue;
        const auto start = row.key.row() * kRowCells - lo[0], y = row.key.y() - lo[1], z = row.key.z() - lo[2];
        if (y < 0 || z < 0 || y >= binding.lingerDims[1] || z >= binding.lingerDims[2]) continue;
        auto *out = binding.linger.data() + (z * binding.lingerDims[1] + y) * binding.lingerDims[0] * 3;
        for (std::int64_t x = 0; x < kRowCells; ++x)
        {
            if (!(row.tau[x] > 0) || start + x < 0 || start + x >= binding.lingerDims[0]) continue;
            for (auto k = 0; k < 3; ++k) out[(start + x) * 3 + k] += static_cast<float>(row.v[k][x]);
        }
    }
}

void LingerGrid::sample(QueryMode mode, const std::vector<std::string> &query, const double p[3], double out[3]) const
{
    auto binding = Binding{};
    block(mode, query, p, binding);
    lingerLookup(binding, p, out);
}

} // namespace liberafx::world_field
