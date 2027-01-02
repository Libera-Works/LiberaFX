// #349 the lights of the Light Renderers of one world (LbWorldLights.h).
#include "liberafx/engine/Renderer/LbWorldLights.h"
#include "../Math/LbDeterministicMath.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <unordered_map>

namespace liberafx::draw {

namespace world_lights_detail {
struct Source final
{
    std::uint64_t card = 0, play = 0;
    std::vector<Light> lights;
};

struct World final
{
    std::uint32_t readers = 0;
    std::vector<Source> sources;
};

// Cards and boxes hold it, so it outlives each of them, also when the process ends.
struct Registry final
{
    std::atomic<std::uint32_t> readers{0};
    std::mutex mutex;
    std::unordered_map<std::uint64_t, World> worlds; // those with a reader
    std::uint64_t cards = 0;
};

auto registry() -> const std::shared_ptr<Registry>&
{
    static const auto value = std::make_shared<Registry>();
    return value;
}

void stopReading(Registry& all, std::uint64_t& world) noexcept
{
    if (world == 0) return;
    const auto guard = std::lock_guard(all.mutex);
    const auto found = all.worlds.find(world);
    if (found != all.worlds.end() && --found->second.readers == 0) all.worlds.erase(found);
    --all.readers;
    world = 0;
}

// One number for a card and its particle (splitmix64).
auto lightId(std::uint64_t card, std::uint64_t particle) noexcept -> std::uint64_t
{
    auto value = card * 0x9e3779b97f4a7c15ull ^ particle;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
    value ^= value >> 31;
    return value != 0 ? value : 1; // 0 is a free slot
}

// Host world to the box: three rows, and how many host units a metre of the box is. False: the box is flat or a value is no number.
auto toBox(const double* m, std::array<double, 12>& out, double& unit) noexcept -> bool
{
    const auto cofactor = [&](int row, int column) {
        const auto r1 = (row + 1) % 3, r2 = (row + 2) % 3, c1 = (column + 1) % 3, c2 = (column + 2) % 3;
        return m[r1 * 4 + c1] * m[r2 * 4 + c2] - m[r1 * 4 + c2] * m[r2 * 4 + c1];
    };
    const auto determinant = m[0] * cofactor(0, 0) + m[1] * cofactor(0, 1) + m[2] * cofactor(0, 2);
    if (!std::isfinite(determinant) || determinant == 0) return false;
    for (auto row = 0; row < 3; ++row)
    {
        auto& last = out[static_cast<std::size_t>(row * 4 + 3)];
        last = 0;
        for (auto column = 0; column < 3; ++column)
        {
            const auto value = cofactor(column, row) / determinant;
            out[static_cast<std::size_t>(row * 4 + column)] = value;
            last -= value * m[column * 4 + 3];
        }
        if (!std::isfinite(last)) return false;
    }
    // The cube root of a float, and one step nearer to the one of the double.
    const auto volume = std::abs(determinant);
    unit = math::deterministic::cbrt(static_cast<float>(volume));
    unit -= (unit * unit * unit - volume) / (3 * unit * unit);
    return unit > 0;
}
} // namespace world_lights_detail
using namespace world_lights_detail;

struct CardLights::State final
{
    std::shared_ptr<Registry> all = registry();
    std::uint64_t card = 0;
    std::uint64_t world = 0; // where its lights are; 0: nowhere
};

CardLights::CardLights() : state_(std::make_unique<State>())
{
    const auto guard = std::lock_guard(state_->all->mutex);
    state_->card = ++state_->all->cards;
}

CardLights::~CardLights() { withdraw(); }

auto CardLights::wanted(std::uint64_t world) const noexcept -> bool
{
    auto& all = *state_->all;
    if (world == 0 || all.readers.load(std::memory_order_relaxed) == 0) return false;
    const auto guard = std::lock_guard(all.mutex);
    return all.worlds.count(world) != 0;
}

void CardLights::withdraw() noexcept
{
    if (state_->world == 0) return;
    const auto guard = std::lock_guard(state_->all->mutex);
    if (const auto found = state_->all->worlds.find(state_->world); found != state_->all->worlds.end())
    {
        auto& sources = found->second.sources;
        sources.erase(std::remove_if(sources.begin(), sources.end(), [&](const Source& item) { return item.card == state_->card; }), sources.end());
    }
    state_->world = 0;
}

void CardLights::publish(std::uint64_t world, std::uint64_t play, const std::vector<Light>& lights)
{
    if (state_->world != world) withdraw();
    auto& all = *state_->all;
    if (world == 0 || all.readers.load(std::memory_order_relaxed) == 0) return;
    const auto guard = std::lock_guard(all.mutex);
    const auto found = all.worlds.find(world);
    if (found == all.worlds.end()) return;
    auto& sources = found->second.sources;
    auto own = std::find_if(sources.begin(), sources.end(), [&](const Source& item) { return item.card == state_->card; });
    if (own == sources.end()) own = sources.insert(own, Source{state_->card, play, {}});
    own->play = play;
    own->lights = lights;
    state_->world = world;
}

struct BoxLightSelection::State final
{
    std::shared_ptr<Registry> all = registry();
    std::uint64_t world = 0;
    LightSelection selection{kLbBoxLights};
    std::vector<std::uint64_t> ids;
    std::vector<float> positions, colors, brightness, radii;
    std::vector<double> scores;
};

BoxLightSelection::BoxLightSelection() : state_(std::make_unique<State>()) {}
BoxLightSelection::~BoxLightSelection() { clear(); }

void BoxLightSelection::clear() noexcept
{
    stopReading(*state_->all, state_->world);
    state_->selection.clear();
    lights_ = {};
}

auto BoxLightSelection::update(std::uint64_t world, std::uint64_t without, const double* boxToWorld, const std::array<float, 3>& size, double time)
    -> const BoxLights&
{
    auto& s = *state_;
    if (world != s.world)
    {
        clear();
        if (world == 0) return lights_;
        const auto guard = std::lock_guard(s.all->mutex);
        ++s.all->worlds[world].readers;
        ++s.all->readers;
        s.world = world;
    }
    lights_ = {};
    if (world == 0) return lights_;
    auto inverse = std::array<double, 12>{};
    auto unit = 0.0;
    if (!toBox(boxToWorld, inverse, unit))
    {
        s.selection.clear();
        return lights_;
    }
    s.ids.clear();
    s.positions.clear();
    s.colors.clear();
    s.radii.clear();
    s.scores.clear();
    // A light in the box or close to it is not endlessly strong: nearer than a quarter of the diagonal it counts as from there.
    const auto nearest = 0.25 * std::sqrt(double{size[0]} * size[0] + double{size[1]} * size[1] + double{size[2]} * size[2]);
    {
        const auto guard = std::lock_guard(s.all->mutex);
        for (const auto& source : s.all->worlds[world].sources)
        {
            if (without != 0 && source.play == without) continue;
            for (const auto& light : source.lights)
            {
                auto at = std::array<double, 3>{};
                auto away = 0.0;
                for (auto lane = std::size_t{}; lane < 3; ++lane)
                {
                    at[lane] = inverse[lane * 4] * light.position[0] + inverse[lane * 4 + 1] * light.position[1] + inverse[lane * 4 + 2] * light.position[2] +
                        inverse[lane * 4 + 3];
                    const auto outside = at[lane] - std::clamp(at[lane], 0.0, double{size[lane]});
                    away += outside * outside;
                }
                const auto radius = light.radius / unit;
                const auto arrives = lightFalloff(std::sqrt(away), radius, nearest);
                // What lies at one host unit, at one metre of the box: light falls with the square of the distance.
                const auto strength = light.strength / (unit * unit);
                const auto score = (0.2126 * light.tint[0] + 0.7152 * light.tint[1] + 0.0722 * light.tint[2]) * strength * arrives;
                if (!(score > 0) || !std::isfinite(score)) continue;
                s.ids.push_back(lightId(source.card, light.particle));
                for (auto lane = std::size_t{}; lane < 3; ++lane) s.positions.push_back(static_cast<float>(at[lane]));
                for (auto lane = std::size_t{}; lane < 3; ++lane) s.colors.push_back(static_cast<float>(light.tint[lane] * strength));
                s.colors.push_back(1);
                s.radii.push_back(static_cast<float>(radius));
                s.scores.push_back(score);
            }
        }
    }
    s.brightness.assign(s.ids.size(), 1.0f);
    s.selection.update({s.ids.size(), s.ids.data(), s.positions.data(), s.colors.data(), s.brightness.data(), s.radii.data(), {}, s.scores.data()}, time);
    for (const auto& light : s.selection.lights())
    {
        for (auto lane = std::size_t{}; lane < 3; ++lane)
        {
            lights_.places[lights_.count][lane] = static_cast<float>(light.position[lane]);
            lights_.colors[lights_.count][lane] = light.color[lane];
        }
        lights_.places[lights_.count++][3] = light.radius;
    }
    return lights_;
}

} // namespace liberafx::draw
