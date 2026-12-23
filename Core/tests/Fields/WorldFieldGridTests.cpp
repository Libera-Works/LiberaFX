#include "../../Source/Fields/LbWorldField.h"
#include "../../Source/Fields/LbWorldFieldInternal.h"
#include "../../Source/Math/LbDeterministicMath.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// #298: the two grids a World Field steps once a frame, against plain versions written here without any speed-up: the
// lingering wind (LbWorldFieldLinger.cpp) and the Simulation Field's velocity (LbWorldFieldSimulation.cpp). Every value
// must have the same bits.
namespace wf = liberafx::world_field;

namespace
{
const auto kWind = std::vector<std::string>{"Libera.Wind"};
const auto kFire = std::vector<std::string>{"Libera.Fire"};

bool sameBits(const std::vector<float> &a, const std::vector<float> &b)
{
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

// The lingering wind cell by cell: (tag set, z, y, x) -> push, fade time and whether it was written last frame.
struct PlainWind final
{
    struct Cell final
    {
        double v[3]{}, tau = 0;
        bool held = false;
    };
    using Key = std::array<int, 4>;
    std::map<Key, Cell> cells;

    void step(double dt)
    {
        const auto k = std::min(1.0 / 6.0, dt * 0.5);
        auto next = std::map<Key, Cell>{};
        // The order the shares of a cell are added in: its own, then from -x, +x, -y, +y, -z, +z.
        const int from[7][3] = {{0, 0, 0}, {0, 0, -1}, {0, 0, 1}, {0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}};
        for (const auto &entry : cells)
            for (const auto &move : from)
            {
                const auto key = Key{entry.first[0], entry.first[1] - move[0], entry.first[2] - move[1], entry.first[3] - move[2]};
                if (next.count(key) != 0) continue;
                auto &into = next[key];
                for (auto index = 0; index < 7; ++index)
                {
                    const auto found = cells.find(Key{key[0], key[1] + from[index][0], key[2] + from[index][1], key[3] + from[index][2]});
                    if (found == cells.end()) continue;
                    const auto &cell = found->second;
                    const auto fade = cell.held ? 1.0 : liberafx::math::deterministic::exp(-dt / cell.tau);
                    const auto share = index == 0 ? 1.0 - 6.0 * k : k;
                    for (auto axis = 0; axis < 3; ++axis) into.v[axis] += cell.v[axis] * share * fade;
                    into.tau = std::max(into.tau, cell.tau);
                }
            }
        for (auto it = next.begin(); it != next.end();)
        {
            const auto &v = it->second.v;
            it = v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 1e-8 ? next.erase(it) : std::next(it);
        }
        cells = std::move(next);
    }

    void deposit(const wf::Definition &field, int tags, const wf::Matrix &world, double time, double dt)
    {
        auto alone = wf::Frame{};
        alone.addAttractor(1, field, world, time);
        const auto alpha = 1.0 - liberafx::math::deterministic::exp(-dt / 0.1);
        for (auto z = -40; z < 40; ++z)
            for (auto y = -10; y < 10; ++y)
                for (auto x = -50; x < 50; ++x)
                {
                    const double p[3] = {x + 0.5, y + 0.5, z + 0.5};
                    const auto sample = alone.query(wf::QueryMode::Any, field.publishTags, wf::Combine::Add, p);
                    if (sample.count == 0) continue;
                    auto &cell = cells[Key{tags, z, y, x}];
                    for (auto k = 0; k < 3; ++k) cell.v[k] += (sample.force[k] - cell.v[k]) * alpha;
                    cell.tau = std::max(cell.tau, field.linger);
                    cell.held = true;
                }
    }

    // The block a reader of these tag sets gets, in the layout of LingerGrid::block.
    void compare(const wf::LingerGrid &grid, const std::vector<std::string> &query, const std::vector<int> &tags) const
    {
        for (const auto x : {-1000.0, -12.5, 0.0, 9.25, 1000.0}) compare(grid, query, tags, x);
    }
    void compare(const wf::LingerGrid &grid, const std::vector<std::string> &query, const std::vector<int> &tags, double at) const
    {
        auto binding = wf::Binding{};
        const double reader[3] = {at, 0, 0};
        grid.block(wf::QueryMode::Any, query, reader, binding);
        int lo[3] = {1000, 1000, 1000}, hi[3] = {-1000, -1000, -1000};
        for (const auto &[key, cell] : cells)
            if (std::count(tags.begin(), tags.end(), key[0]) != 0)
                for (auto k = 0; k < 3; ++k)
                {
                    lo[k] = std::min(lo[k], key[3 - k]);
                    hi[k] = std::max(hi[k], key[3 - k]);
                }
        if (lo[0] > hi[0])
        {
            LIBERAFX_CHECK(binding.linger.empty());
            return;
        }
        const std::int64_t dims[3] = {std::min(hi[0] - lo[0] + 3, 64), std::min(hi[1] - lo[1] + 3, 64), std::min(hi[2] - lo[2] + 3, 64)};
        LIBERAFX_CHECK(dims[0] * dims[1] * dims[2] <= static_cast<std::int64_t>(wf::LingerGrid::kMaxBlock));
        // Only x is ever longer than the block here: the reader in its middle, as far as there is wind.
        const auto from = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::floor(at)) - dims[0] / 2, lo[0] - 1, hi[0] + 2 - dims[0]);
        const std::int64_t origin[3] = {from, lo[1] - 1, lo[2] - 1};
        auto expected = std::vector<float>(static_cast<std::size_t>(dims[0] * dims[1] * dims[2]) * 3, 0.0f);
        for (const auto &[key, cell] : cells)
        {
            if (std::count(tags.begin(), tags.end(), key[0]) == 0) continue;
            const std::int64_t c[3] = {key[3] - origin[0], key[2] - origin[1], key[1] - origin[2]};
            if (c[0] < 0 || c[0] >= dims[0] || c[1] >= dims[1] || c[2] >= dims[2]) continue;
            for (auto k = 0; k < 3; ++k)
                expected[static_cast<std::size_t>((c[2] * dims[1] + c[1]) * dims[0] + c[0]) * 3 + static_cast<std::size_t>(k)] +=
                    static_cast<float>(cell.v[k]);
        }
        for (auto k = 0; k < 3; ++k)
            LIBERAFX_CHECK(binding.lingerDims[k] == dims[k] && binding.lingerOrigin[k] == static_cast<double>(origin[k]));
        LIBERAFX_CHECK(sameBits(binding.linger, expected));
    }
};

// Two tag sets whose cells overlap, far pieces on one row (negative and positive x), a moving writer, frames of
// different length, and the writers stopping half way, until the wind is gone.
void lingeringWind()
{
    auto blast = wf::Definition{};
    blast.kind = wf::Kind::PublishAttractor;
    blast.publishTags = kWind;
    blast.radius = 3.5;
    blast.strength = -6;
    blast.linger = 0.4;
    blast.offset = {-37.3, 0.2, 1.1};
    auto stream = blast;
    stream.publishShape = wf::PublishShape::Box;
    stream.extent = {3, 0.5, 0.5};
    stream.radius = 1;
    stream.strength = 2;
    stream.forceMode = wf::ForceMode::Direction;
    stream.direction = {1, 0.25, 0};
    stream.linger = 0.15;
    stream.offset = {5, 0, 0};
    auto fire = blast;
    fire.publishTags = kFire;
    fire.radius = 2.5;
    fire.linger = 0.3;
    fire.offset = {-35, 0, 0};
    const double steps[5] = {1.0 / 60, 1.0 / 30, 1.0 / 144, 0.0, 0.4};
    auto grid = wf::LingerGrid{1.0};
    auto plain = PlainWind{};
    auto frame = wf::Frame{};
    auto time = 0.0;
    for (auto index = 0; index < 60; ++index)
    {
        const auto dt = steps[index % 4 == 3 && index % 8 != 3 ? 3 : index == 45 ? 4 : index % 3];
        time += dt;
        auto moved = wf::kLbIdentity;
        moved[3] = index * 0.37;
        frame.clear();
        const auto writing = index < 25;
        if (writing)
        {
            frame.addAttractor(1, blast, wf::kLbIdentity, time);
            frame.addAttractor(1, stream, moved, time);
            frame.addAttractor(2, fire, wf::kLbIdentity, time);
        }
        frame.settle(&grid, dt);
        if (dt > 0) plain.step(dt);
        if (writing && dt > 0)
        {
            plain.deposit(blast, 0, wf::kLbIdentity, time, dt);
            plain.deposit(stream, 0, moved, time, dt);
            plain.deposit(fire, 1, wf::kLbIdentity, time, dt);
        }
        LIBERAFX_CHECK(grid.size() == plain.cells.size());
        plain.compare(grid, kWind, {0});
        plain.compare(grid, kFire, {1});
        plain.compare(grid, {"Libera"}, {0, 1});
    }
    LIBERAFX_CHECK(grid.size() > 0);
    for (auto index = 0; index < 400 && grid.size() != 0; ++index)
    {
        grid.step(0.1);
        plain.step(0.1);
        LIBERAFX_CHECK(grid.size() == plain.cells.size());
    }
    LIBERAFX_CHECK(grid.size() == 0);
}

// #406: winds of one tag far apart. Whoever stands at one of them reads the wind there as if it were the only one, and the
// block stays as large as before.
void windAroundTheReader()
{
    auto blast = wf::Definition{};
    blast.kind = wf::Kind::PublishAttractor;
    blast.publishTags = kWind;
    blast.radius = 5;
    blast.strength = -6;
    blast.linger = 1.5;
    constexpr auto dt = 1.0 / 60;
    const double directions[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, -1, 1}};
    for (const auto &direction : directions)
        for (const auto distance : {20.0, 54.0, 72.0, 180.0, -1800.0})
        {
            double places[2][3] = {{0.3, 2.1, -4.2}, {}};
            for (auto k = 0; k < 3; ++k) places[1][k] = places[0][k] + direction[k] * distance;
            auto both = wf::LingerGrid{1.0};
            wf::LingerGrid alone[2] = {wf::LingerGrid{1.0}, wf::LingerGrid{1.0}};
            for (auto step = 0; step < 8; ++step)
            {
                auto frame = wf::Frame{};
                wf::Frame single[2];
                for (auto which = 0; which < 2; ++which)
                {
                    auto place = wf::kLbIdentity;
                    for (auto k = 0; k < 3; ++k) place[static_cast<std::size_t>(k * 4 + 3)] = places[which][k];
                    if (step < 3) frame.addAttractor(static_cast<std::uint64_t>(which + 1), blast, place, step * dt);
                    if (step < 3) single[which].addAttractor(1, blast, place, step * dt);
                    single[which].settle(&alone[which], dt);
                }
                frame.settle(&both, dt);
            }
            for (auto which = 0; which < 2; ++which)
            {
                auto here = wf::Binding{}, only = wf::Binding{};
                both.block(wf::QueryMode::Any, kWind, places[which], here);
                alone[which].block(wf::QueryMode::Any, kWind, places[which], only);
                LIBERAFX_CHECK(here.linger.size() <= wf::LingerGrid::kMaxBlock * 3);
                LIBERAFX_CHECK(!only.truncated);
                auto blows = false;
                for (auto x = -4; x <= 4; x += 2)
                    for (auto y = -4; y <= 4; y += 2)
                        for (auto z = -4; z <= 4; z += 2)
                        {
                            const double p[3] = {places[which][0] + x, places[which][1] + y, places[which][2] + z};
                            double a[3]{}, b[3]{};
                            wf::detail::lingerLookup(here, p, a);
                            wf::detail::lingerLookup(only, p, b);
                            for (auto k = 0; k < 3; ++k)
                            {
                                LIBERAFX_CHECK(std::abs(a[k] - b[k]) < 1e-4);
                                blows = blows || std::abs(b[k]) > 0.1;
                            }
                        }
                LIBERAFX_CHECK(blows);
            }
        }
}

// #419: the wind of a warm-up goes into the world's grid. There it blows as it did, moved by whole cells, on top of what blows.
void windOfAnotherGrid()
{
    constexpr auto dt = 1.0 / 60;
    const auto blown = [&](const std::vector<std::string> &tags, double x) {
        auto blast = wf::Definition{};
        blast.kind = wf::Kind::PublishAttractor;
        blast.publishTags = tags;
        blast.radius = 5;
        blast.strength = -6;
        blast.linger = 1.5;
        blast.offset = {x, 0.4, -1.2};
        auto grid = wf::LingerGrid{1.0};
        auto frame = wf::Frame{};
        for (auto step = 0; step < 3; ++step)
        {
            frame.clear();
            frame.addAttractor(1, blast, wf::kLbIdentity, step * dt);
            frame.settle(&grid, dt);
        }
        return grid;
    };
    const auto sum = [](const wf::LingerGrid &world, const wf::LingerGrid &own, const wf::LingerGrid &other, const std::array<double, 3> &moved) {
        auto blows = false;
        for (const auto &tags : {kWind, kFire})
            for (auto x = -30.5; x <= 30; x += 3)
                for (auto y = -12.0; y <= 12; y += 3)
                    for (auto z = -12.0; z <= 12; z += 3)
                    {
                        const double p[3] = {x, y, z}, q[3] = {x - moved[0], y - moved[1], z - moved[2]};
                        double together[3]{}, a[3]{}, b[3]{};
                        world.sample(wf::QueryMode::Any, tags, p, together);
                        own.sample(wf::QueryMode::Any, tags, p, a);
                        other.sample(wf::QueryMode::Any, tags, q, b);
                        for (auto k = 0; k < 3; ++k)
                        {
                            LIBERAFX_CHECK(std::abs(together[k] - a[k] - b[k]) < 1e-3);
                            blows = blows || (std::abs(a[k]) > 0.1 && std::abs(b[k]) > 0.1);
                        }
                    }
        return blows;
    };
    const auto wind = blown(kWind, 1.5);
    const std::array<double, 3> none = {0, 0, 0}, moved = {-7, 2, 3};
    auto empty = wf::LingerGrid{1.0};
    empty.add(wind, none);
    LIBERAFX_CHECK(empty.size() == wind.size() && wind.size() > 0);
    (void)sum(empty, wf::LingerGrid{1.0}, wind, none);
    for (const auto &tags : {kFire, kWind}) // another tag set first, so the two grids number them differently
    {
        auto own = blown(tags, -3.0), world = own, other = wind;
        world.add(other, {-7.3, 2.2, 2.9}); // to the nearest cell
        const auto together = sum(world, own, other, moved);
        LIBERAFX_CHECK(together == (tags == kWind));
        world.step(dt);
        own.step(dt);
        other.step(dt);
        (void)sum(world, own, other, moved);
    }
}

// The Simulation Field's step with a bounds test at every read (docs/design/field-kinds.md).
struct PlainSimulation final
{
    std::array<std::int64_t, 3> dims{};
    std::array<double, 3> origin{};
    double cell = 1;
    std::vector<float> v;

    std::size_t index(std::int64_t x, std::int64_t y, std::int64_t z) const { return static_cast<std::size_t>((z * dims[1] + y) * dims[0] + x); }
    template <class Body> void each(Body body) const
    {
        for (std::int64_t z = 0; z < dims[2]; ++z)
            for (std::int64_t y = 0; y < dims[1]; ++y)
                for (std::int64_t x = 0; x < dims[0]; ++x) body(x, y, z);
    }
    void center(std::int64_t x, std::int64_t y, std::int64_t z, double out[3]) const
    {
        const std::int64_t i[3] = {x, y, z};
        for (auto k = 0; k < 3; ++k) out[k] = origin[k] + (static_cast<double>(i[k]) + 0.5) * cell;
    }
    void lookup(const double p[3], double out[3]) const
    {
        out[0] = out[1] = out[2] = 0;
        double u[3];
        std::int64_t low[3];
        for (auto k = 0; k < 3; ++k)
        {
            u[k] = std::clamp((p[k] - origin[k]) / cell - 0.5, 0.0, static_cast<double>(dims[k] - 1));
            low[k] = static_cast<std::int64_t>(std::floor(u[k]));
            u[k] -= static_cast<double>(low[k]);
        }
        for (auto corner = 0; corner < 8; ++corner)
        {
            std::int64_t c[3];
            auto weight = 1.0;
            for (auto k = 0; k < 3; ++k)
            {
                const auto high = (corner >> k) & 1;
                c[k] = std::min<std::int64_t>(low[k] + high, dims[k] - 1);
                weight *= high ? u[k] : 1.0 - u[k];
            }
            if (weight == 0) continue;
            for (auto k = 0; k < 3; ++k) out[k] += v[index(c[0], c[1], c[2]) * 3 + static_cast<std::size_t>(k)] * weight;
        }
    }
    double still(const std::vector<float> &values, std::int64_t x, std::int64_t y, std::int64_t z, int k) const
    {
        if (x < 0 || y < 0 || z < 0 || x >= dims[0] || y >= dims[1] || z >= dims[2]) return 0.0;
        return values[index(x, y, z) * 3 + static_cast<std::size_t>(k)];
    }
    double wall(const std::vector<double> &values, std::int64_t x, std::int64_t y, std::int64_t z) const
    {
        return values[index(std::clamp<std::int64_t>(x, 0, dims[0] - 1), std::clamp<std::int64_t>(y, 0, dims[1] - 1),
                            std::clamp<std::int64_t>(z, 0, dims[2] - 1))];
    }
    void step(const wf::Definition &definition, const wf::View &view, double dt)
    {
        each([&](auto x, auto y, auto z) {
            double c[3];
            center(x, y, z, c);
            const auto s = wf::sample(view, definition.source, c);
            for (auto k = 0; k < 3; ++k) v[index(x, y, z) * 3 + static_cast<std::size_t>(k)] += static_cast<float>(s.force[k] * dt);
        });
        auto moved = std::vector<float>(v.size());
        each([&](auto x, auto y, auto z) {
            const auto at = index(x, y, z) * 3;
            double c[3], from[3], value[3];
            center(x, y, z, c);
            for (auto k = std::size_t{}; k < 3; ++k) from[k] = c[k] - v[at + k] * dt;
            lookup(from, value);
            for (auto k = std::size_t{}; k < 3; ++k) moved[at + k] = static_cast<float>(value[k]);
        });
        const auto spread = std::clamp(definition.diffusion, 0.0, 1.0);
        each([&](auto x, auto y, auto z) {
            for (auto k = 0; k < 3; ++k)
            {
                const auto at = index(x, y, z) * 3 + static_cast<std::size_t>(k);
                const auto mean = (still(moved, x - 1, y, z, k) + still(moved, x + 1, y, z, k) + still(moved, x, y - 1, z, k) +
                                   still(moved, x, y + 1, z, k) + still(moved, x, y, z - 1, k) + still(moved, x, y, z + 1, k)) / 6.0;
                v[at] = static_cast<float>(moved[at] + (mean - moved[at]) * spread);
            }
        });
        if (definition.solver == wf::Solver::Fluid)
        {
            auto divergence = std::vector<double>(v.size() / 3), pressure = divergence, next = divergence;
            each([&](auto x, auto y, auto z) {
                divergence[index(x, y, z)] = 0.5 * (still(v, x + 1, y, z, 0) - still(v, x - 1, y, z, 0) + still(v, x, y + 1, z, 1) -
                                                    still(v, x, y - 1, z, 1) + still(v, x, y, z + 1, 2) - still(v, x, y, z - 1, 2));
            });
            for (auto iteration = 0; iteration < 20; ++iteration)
            {
                each([&](auto x, auto y, auto z) {
                    next[index(x, y, z)] = (wall(pressure, x - 1, y, z) + wall(pressure, x + 1, y, z) + wall(pressure, x, y - 1, z) +
                                            wall(pressure, x, y + 1, z) + wall(pressure, x, y, z - 1) + wall(pressure, x, y, z + 1) -
                                            divergence[index(x, y, z)]) / 6.0;
                });
                pressure.swap(next);
            }
            each([&](auto x, auto y, auto z) {
                const auto at = index(x, y, z) * 3;
                v[at] -= static_cast<float>(0.5 * (wall(pressure, x + 1, y, z) - wall(pressure, x - 1, y, z)));
                v[at + 1] -= static_cast<float>(0.5 * (wall(pressure, x, y + 1, z) - wall(pressure, x, y - 1, z)));
                v[at + 2] -= static_cast<float>(0.5 * (wall(pressure, x, y, z + 1) - wall(pressure, x, y, z - 1)));
            });
        }
        if (definition.decay > 0)
        {
            const auto keep = static_cast<float>(liberafx::math::deterministic::exp(-dt / definition.decay));
            for (auto &value : v) value *= keep;
        }
        for (auto &value : v)
            if (!std::isfinite(value)) value = 0;
    }
};

// Both solvers on grids of different proportions (one cell thick included), pushed hard enough to reach the walls.
void simulationFields()
{
    auto source = wf::Definition{};
    source.kind = wf::Kind::Procedural;
    source.pattern = wf::Pattern::Radial;
    source.radius = 2.5;
    source.strength = 60;
    source.offset = {0.3, 0.1, -0.2};
    auto definitions = std::vector<wf::Definition>{source};
    const double extents[4][3] = {{2, 1.5, 1}, {1.1, 0.2, 2.3}, {0.2, 0.2, 0.2}, {3, 2, 0.2}};
    for (auto index = 0; index < 8; ++index)
    {
        auto simulation = wf::Definition{};
        simulation.kind = wf::Kind::Simulation;
        simulation.solver = index % 2 == 0 ? wf::Solver::Velocity : wf::Solver::Fluid;
        for (auto k = 0; k < 3; ++k) simulation.extent[k] = extents[index / 2][k];
        simulation.offset = {0.25, 0, 0.1};
        simulation.cell = 0.4;
        simulation.diffusion = index % 3 * 0.3;
        simulation.decay = index % 4 < 2 ? 0.7 : 0;
        simulation.source = 0;
        definitions.push_back(simulation);
    }
    auto memory = std::vector<wf::Memory>(definitions.size());
    auto plain = std::vector<PlainSimulation>(definitions.size());
    auto frame = wf::Frame{};
    const double steps[4] = {1.0 / 60, 1.0 / 30, 1.0 / 144, 0.5};
    auto time = 0.0;
    auto moving = false;
    for (auto tick = 0; tick < 40; ++tick)
    {
        const auto previous = time;
        if (tick != 0) time += steps[tick == 20 ? 3 : tick % 3];
        frame.clear();
        const auto *view = frame.bind(&frame, 1, definitions, wf::kLbIdentity, time, &memory);
        for (auto index = std::size_t{1}; index < definitions.size(); ++index)
        {
            const auto &binding = (*view->bindings)[index];
            auto &expected = plain[index];
            if (tick == 0)
            {
                expected.dims = binding.lingerDims;
                expected.origin = binding.lingerOrigin;
                expected.cell = binding.lingerCell;
                expected.v.assign(binding.linger.size(), 0.0f);
            }
            else
                expected.step(definitions[index], *view, std::min(time - previous, 0.1));
            LIBERAFX_CHECK(sameBits(binding.linger, expected.v));
            moving |= std::any_of(expected.v.begin(), expected.v.end(), [](float value) { return std::abs(value) > 1; });
        }
    }
    LIBERAFX_CHECK(moving);
}
} // namespace

int main()
{
    lingeringWind();
    windAroundTheReader();
    windOfAnotherGrid();
    simulationFields();
    return 0;
}
