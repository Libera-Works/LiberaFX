// #150 the lights of a Light Renderer (LbLights.h, docs/design/light-renderer.md section 3).
//   liberafx_lights_tests [visual-check folder]
// Which particles are lights, how they keep their slots, how a change fades, the falloff; with the folder also the lights of
// lights.lfxp in two hosts (Tests/LightsFixture.cs).
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <vector>

namespace {
using namespace liberafx;
using draw::Light;
using draw::LightSelection;

auto near(double actual, double expected) -> bool { return std::abs(actual - expected) <= 1e-4 * std::max(1.0, std::abs(expected)); }

struct Particles final
{
    std::vector<std::uint64_t> ids;
    std::vector<float> positions, colors, brightness, radii;

    // White, so its score is brightness x alpha x radius^2.
    void add(std::uint64_t id, float strength, float radius = 1, float alpha = 1)
    {
        ids.push_back(id);
        for (const auto value : {static_cast<float>(id), 0.0f, 0.0f}) positions.push_back(value);
        for (const auto value : {1.0f, 1.0f, 1.0f, alpha}) colors.push_back(value);
        brightness.push_back(strength);
        radii.push_back(radius);
    }
    auto all() const -> draw::LightCandidates
    {
        return {ids.size(), ids.data(), positions.data(), colors.data(), brightness.data(), radii.data(), {10, 20, 30}};
    }
};

struct Strength final
{
    std::uint64_t id;
    float value;
};

auto of(std::initializer_list<Strength> items) -> Particles
{
    auto result = Particles{};
    for (const auto& [id, strength] : items) result.add(id, strength);
    return result;
}

auto find(const LightSelection& selection, std::uint64_t id) -> const Light*
{
    for (const auto& light : selection.lights()) if (light.particle == id) return &light;
    return nullptr;
}

void falloff()
{
    LIBERAFX_CHECK(near(draw::lightFalloff(1, 1000, 0.1), 1) && near(draw::lightFalloff(2, 1000, 0.1), 0.25));
    LIBERAFX_CHECK(near(draw::lightFalloff(1, 2, 0.1), std::pow(1 - 1.0 / 16, 2)));
    LIBERAFX_CHECK(draw::lightFalloff(2, 2, 0.1) == 0 && draw::lightFalloff(3, 2, 0.1) == 0 && draw::lightFalloff(1, 0, 0.1) == 0);
    LIBERAFX_CHECK(near(draw::lightFalloff(0, 2, 0.5), 4) && draw::lightFalloff(0, 2, 0) == 0);
    LIBERAFX_CHECK(draw::lightFalloff(std::numeric_limits<double>::quiet_NaN(), 2, 0.5) == 0);
}

void choice()
{
    auto selection = LightSelection(2);
    selection.update(of({{1, 1}, {2, 3}, {3, 2}}).all(), 0);
    LIBERAFX_CHECK(selection.lights().size() == 2 && !find(selection, 1));
    const auto* strongest = find(selection, 2);
    LIBERAFX_CHECK(strongest && strongest->slot == 0 && near(strongest->color[1], 3) && strongest->radius == 1);
    LIBERAFX_CHECK(near(strongest->position[0], 12) && near(strongest->position[1], 20) && near(strongest->position[2], 30));

    // Equal ones: the lower id. Alpha and the square of the radius count.
    auto equal = LightSelection(1);
    equal.update(of({{9, 1}, {4, 1}, {7, 1}}).all(), 0);
    LIBERAFX_CHECK(find(equal, 4));
    auto wide = Particles{};
    wide.add(1, 3), wide.add(2, 1, 2), wide.add(3, 8, 1, 0.25f);
    auto widest = LightSelection(1);
    widest.update(wide.all(), 0);
    LIBERAFX_CHECK(find(widest, 2));

    // No light: dark, transparent, without radius, not finite.
    auto none = Particles{};
    none.add(1, 0), none.add(2, 1, 0), none.add(3, 1, 1, 0), none.add(4, -1);
    none.add(5, std::numeric_limits<float>::quiet_NaN()), none.add(6, std::numeric_limits<float>::infinity());
    none.add(7, 1);
    none.positions[6 * 3] = std::numeric_limits<float>::infinity();
    auto dark = LightSelection(8);
    dark.update(none.all(), 0);
    LIBERAFX_CHECK(dark.lights().empty());
    LIBERAFX_CHECK(LightSelection(0).maximum() == 1 && LightSelection(1u << 30).maximum() == draw::kLbMaxLights);
}

void changes()
{
    // A light stays until another is 1.25 times stronger; then one goes out before the other comes in, never both.
    auto selection = LightSelection(1);
    selection.update(of({{1, 1}, {2, 0.5f}}).all(), 0);
    selection.update(of({{1, 1}, {2, 1.2f}}).all(), 1);
    LIBERAFX_CHECK(find(selection, 1) && near(find(selection, 1)->color[0], 1));
    const auto stronger = of({{1, 1}, {2, 2}});
    selection.update(stronger.all(), 1.025);
    LIBERAFX_CHECK(selection.lights().size() == 1 && find(selection, 1) && near(find(selection, 1)->color[0], 0.5));
    const auto before = selection.lights();
    selection.update(stronger.all(), 1.025); // the same time again: nothing moves
    LIBERAFX_CHECK(selection.lights().size() == 1 && selection.lights()[0].color == before[0].color);
    selection.update(stronger.all(), 1.075);
    LIBERAFX_CHECK(selection.lights().size() == 1 && find(selection, 2) && near(find(selection, 2)->color[0], 1)); // half of 2
    selection.update(stronger.all(), 1.2);
    LIBERAFX_CHECK(near(find(selection, 2)->color[0], 2) && find(selection, 2)->slot == 0);

    // Back in time: a new start, fully on.
    selection.update(of({{1, 5}, {2, 1}}).all(), 0.5);
    LIBERAFX_CHECK(selection.lights().size() == 1 && near(find(selection, 1)->color[0], 5));
    selection.clear();
    LIBERAFX_CHECK(selection.lights().empty());
}

void birthsAndDeaths()
{
    // Its own colour fades a particle in and out: a birth is on at once, a death frees the slot at once, the others keep theirs.
    auto selection = LightSelection(2);
    selection.update(of({{1, 1}, {2, 1}}).all(), 0);
    const auto kept = find(selection, 2)->slot;
    selection.update(of({{2, 1}, {3, 1}}).all(), 0.01);
    LIBERAFX_CHECK(!find(selection, 1) && find(selection, 2)->slot == kept && near(find(selection, 3)->color[0], 1));
    // A particle that is dark for a frame comes back fully on: a flicker stays a flicker.
    selection.update(of({{2, 1}, {3, 0}}).all(), 0.02);
    LIBERAFX_CHECK(selection.lights().size() == 1 && !find(selection, 3));
    selection.update(of({{2, 1}, {3, 1}}).all(), 0.03);
    LIBERAFX_CHECK(near(find(selection, 3)->color[0], 1));
    // One that was bright and had to wait fades in when a slot gets free.
    auto one = LightSelection(1);
    one.update(of({{1, 2}, {2, 1}}).all(), 0);
    one.update(of({{2, 1}}).all(), 0.01);
    LIBERAFX_CHECK(!find(one, 1) && (!find(one, 2) || find(one, 2)->color[0] < 0.5f));
    one.update(of({{2, 1}}).all(), 0.2);
    LIBERAFX_CHECK(near(find(one, 2)->color[0], 1));
}

// Many particles whose strength wanders: never more lights than slots, one light per slot and per particle, ascending slots.
void crowd()
{
    auto selection = LightSelection(8);
    for (auto frame = 0; frame < 600; ++frame)
    {
        auto particles = Particles{};
        for (auto id = 1ull; id <= 200; ++id)
            if ((id + static_cast<unsigned>(frame) / 40) % 7 != 0) // some die and others are born
                particles.add(id, static_cast<float>(1.1 + std::sin(id * 1.7 + frame * 0.05)));
        selection.update(particles.all(), frame / 60.0);
        auto ids = std::set<std::uint64_t>{};
        auto last = -1;
        for (const auto& light : selection.lights())
        {
            LIBERAFX_CHECK(static_cast<int>(light.slot) > last && light.slot < 8 && ids.insert(light.particle).second && light.color[0] > 0);
            last = static_cast<int>(light.slot);
        }
        LIBERAFX_CHECK(frame > 0 || selection.lights().size() == 8);
    }
}

auto load(const std::filesystem::path& path) -> SpawnablePackage
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    return package;
}

// lights.lfxp: still particles in a row, brightness 2, radius 3 m, 3 engine lights at once.
void played(const std::filesystem::path& folder, const CoordinateBasis& basis)
{
    const auto package = load(folder / "lights.lfxp");
    auto description = draw::RenderDescription{};
    LIBERAFX_CHECK(draw::describeRender(package.rootRenderConfiguration.data(), package.rootRenderConfiguration.size(), description, false, nullptr) == Result::Ok);
    const auto found = std::find_if(description.draws.begin(), description.draws.end(), [](const auto& item) { return item.kind == draw::Kind::Light; });
    LIBERAFX_CHECK(found != description.draws.end() && found->light.maximum == 3 && found->light.type == draw::LightType::Engine);
    auto frame = std::unique_ptr<draw::LightFrame>{};
    auto wrong = *found;
    wrong.kind = draw::Kind::Decal;
    LIBERAFX_CHECK(draw::LightFrame::create(wrong, frame) == Result::InvalidArgument && !frame);
    LIBERAFX_CHECK(draw::LightFrame::create(*found, frame) == Result::Ok && frame->maximum() == 3);

    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(load(folder / "lights.lfxp"), {}, host) == Result::Ok);
    LIBERAFX_CHECK(host->setCoordinateBasis(basis) == Result::Ok);
    const double owner[12]{1, 0, 0, 5, 0, 1, 0, 6, 0, 0, 1, 7};
    LIBERAFX_CHECK(host->setOwnerMatrix(owner, 12) == Result::Ok);
    for (auto step = 0; step <= 5; ++step) LIBERAFX_CHECK(host->advance(step * 0.1, step ? 0.1 : 0) == Result::Ok);
    LIBERAFX_CHECK(frame->update(*host, {}) == Result::Ok);
    const auto& lights = frame->lights();
    LIBERAFX_CHECK(lights.size() == 3);
    for (const auto& light : lights)
    {
        LIBERAFX_CHECK(near(light.radius, 3 * basis.unitsPerMetre) && near(light.color[0], 2)); // the radius in host units, the strength not
        // The particles 1 to 5 stand at x = -3 to 1 m from the owner; the first three are the lights.
        LIBERAFX_CHECK(light.particle >= 1 && light.particle <= 3);
        const double place[3]{(static_cast<double>(light.particle) - 4) * basis.unitsPerMetre, 0, 0};
        for (auto axis = std::size_t{}; axis < 3; ++axis) LIBERAFX_CHECK(near(light.position[axis] - owner[axis * 4 + 3], place[axis]));
    }
    // Fake lights are not chosen: all five, and the engine lights start again afterwards.
    LIBERAFX_CHECK(frame->update(*host, {}, {}, true) == Result::Ok && frame->lights().size() == 5);
    for (auto index = std::size_t{}; index < 5; ++index) LIBERAFX_CHECK(frame->lights()[index].slot == index && near(frame->lights()[index].color[0], 2));
    LIBERAFX_CHECK(frame->update(*host, {}) == Result::Ok && frame->lights().size() == 3);
    frame->clear();
    LIBERAFX_CHECK(frame->lights().empty() && frame->update(*host, {}) == Result::Ok && frame->lights().size() == 3);
}
} // namespace

int main(int argc, char** argv)
{
    falloff();
    choice();
    changes();
    birthsAndDeaths();
    crowd();
    if (argc >= 2)
    {
        auto metres = CoordinateBasis{};
        auto centimetres = CoordinateBasis{};
        centimetres.unitsPerMetre = 100;
        played(argv[1], metres);
        played(argv[1], centimetres);
    }
    std::puts("lights: ok");
    return 0;
}
