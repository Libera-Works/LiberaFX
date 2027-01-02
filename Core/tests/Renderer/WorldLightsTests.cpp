// #349 the lights of a world's Light Renderers for a box (LbWorldLights.h, docs/design/fluid-3d-light.md section 9): who keeps lights and when,
// the place and strength in the box, the four that are chosen, the fade of a change, and the plan of a lit Fluid 3D.
#include "../TestCheck.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"
#include "liberafx/engine/Renderer/LbWorldLights.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

namespace world_lights_tests {
using namespace liberafx;
using draw::BoxLightSelection;
using draw::CardLights;
using draw::Light;

constexpr auto kLbWorld = std::uint64_t{7};
const auto kLbUnit = std::array<float, 3>{1, 1, 1};

auto near(double actual, double expected) -> bool { return std::abs(actual - expected) <= 1e-4 * std::max(1.0, std::abs(expected)); }

// A white light, host units.
auto light(std::uint64_t particle, double x, double y, double z, float strength = 1, float radius = 10) -> Light
{
    auto result = Light{};
    result.particle = particle;
    result.position = {x, y, z};
    result.radius = radius;
    result.tint = {1, 1, 1};
    result.strength = strength;
    return result;
}

const double kLbBox[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

void readers()
{
    auto card = CardLights{};
    const auto one = std::vector<Light>{light(1, 2, 0.5, 0.5)};
    LIBERAFX_CHECK(!card.wanted(kLbWorld) && !card.wanted(0));
    card.publish(kLbWorld, 0, one); // nobody reads it
    auto box = std::make_unique<BoxLightSelection>();
    LIBERAFX_CHECK(box->update(0, 0, kLbBox, kLbUnit, 0).count == 0 && !card.wanted(kLbWorld));
    LIBERAFX_CHECK(box->update(kLbWorld, 0, kLbBox, kLbUnit, 0).count == 0 && card.wanted(kLbWorld) && !card.wanted(kLbWorld + 1));
    card.publish(kLbWorld, 0, one);
    LIBERAFX_CHECK(box->update(kLbWorld, 0, kLbBox, kLbUnit, 0).count == 1);
    card.publish(kLbWorld + 1, 0, one); // the effect went to another world
    LIBERAFX_CHECK(box->update(kLbWorld, 0, kLbBox, kLbUnit, 0.1).count == 0);
    card.publish(kLbWorld, 0, one);
    {
        auto second = CardLights{};
        second.publish(kLbWorld, 0, one); // the same particle of another card is another light
        LIBERAFX_CHECK(box->update(kLbWorld, 0, kLbBox, kLbUnit, 0.2).count == 2);
    }
    LIBERAFX_CHECK(box->update(kLbWorld, 0, kLbBox, kLbUnit, 0.3).count == 1);
    card.withdraw();
    LIBERAFX_CHECK(box->update(kLbWorld, 0, kLbBox, kLbUnit, 0.4).count == 0);
    card.publish(kLbWorld, 0, one);
    box.reset();
    LIBERAFX_CHECK(!card.wanted(kLbWorld));
    card.withdraw(); // its world is gone
}

// A box that is turned by a quarter about Z, 50 host units a metre, at (100, 200, 300).
void place()
{
    const double box[16]{0, -50, 0, 100, 50, 0, 0, 200, 0, 0, 50, 300, 0, 0, 0, 1};
    auto selection = BoxLightSelection{};
    selection.update(kLbWorld, 0, box, {1, 2, 1}, 0);
    auto card = CardLights{};
    auto item = light(1, 50, 225, 325, 10000, 200); // strength: 1 at 100 units
    item.tint = {1, 0.5f, 0};
    card.publish(kLbWorld, 0, {item});
    const auto& found = selection.update(kLbWorld, 0, box, {1, 2, 1}, 0);
    LIBERAFX_CHECK(found.count == 1);
    LIBERAFX_CHECK(near(found.places[0][0], 0.5) && near(found.places[0][1], 1) && near(found.places[0][2], 0.5) && near(found.places[0][3], 4));
    LIBERAFX_CHECK(near(found.colors[0][0], 4) && near(found.colors[0][1], 2) && found.colors[0][2] == 0 && found.places[1][3] == 0);
    const double flat[16]{0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    LIBERAFX_CHECK(selection.update(kLbWorld, 0, flat, {1, 2, 1}, 0).count == 0);
}

void choice()
{
    auto selection = BoxLightSelection{};
    selection.update(kLbWorld, 0, kLbBox, kLbUnit, 0);
    auto card = CardLights{};
    auto lights = std::vector<Light>{light(1, 20, 0, 0, 1000), // its radius ends before the box
        light(2, 3, 0.5, 0.5), light(3, 4, 0.5, 0.5), light(4, 5, 0.5, 0.5), light(5, 6, 0.5, 0.5), light(6, 7, 0.5, 0.5)};
    lights.push_back(light(7, std::nan(""), 0, 0));
    card.publish(kLbWorld, 0, lights);
    const auto has = [&](double x) {
        const auto& found = selection.lights();
        for (auto index = 0u; index < found.count; ++index)
            if (near(found.places[index][0], x)) return static_cast<double>(found.colors[index][0]);
        return 0.0;
    };
    selection.update(kLbWorld, 0, kLbBox, kLbUnit, 1);
    LIBERAFX_CHECK(selection.lights().count == 4 && has(3) == 1 && has(4) == 1 && has(5) == 1 && has(6) == 1 && has(7) == 0);
    // The one that was left out gets much stronger: the weakest goes out in the first half of the change, and it comes in in the second.
    lights[5].strength = 100;
    card.publish(kLbWorld, 0, lights);
    selection.update(kLbWorld, 0, kLbBox, kLbUnit, 1.025);
    LIBERAFX_CHECK(near(has(6), 0.5) && has(7) == 0);
    selection.update(kLbWorld, 0, kLbBox, kLbUnit, 1.075);
    LIBERAFX_CHECK(has(6) == 0 && near(has(7), 50));
    selection.update(kLbWorld, 0, kLbBox, kLbUnit, 1.2);
    LIBERAFX_CHECK(has(7) == 100 && selection.lights().count == 4);
}

// A card of GPU particles: the rows of its fake lights are asked for only while somebody takes them, and it still draws them itself.
void rows()
{
    auto card = std::unique_ptr<draw::LightCard>{};
    LIBERAFX_CHECK(draw::LightCard::create(draw::LightSettings{draw::LightType::Fake, 1}, card) == Result::Ok && card);
    auto input = draw::LightCardInput{};
    input.world = kLbWorld;
    LIBERAFX_CHECK(card->update(input) == Result::Ok && card->ticket() == 0);
    auto box = std::make_unique<BoxLightSelection>();
    box->update(kLbWorld, 0, kLbBox, kLbUnit, 0);
    LIBERAFX_CHECK(card->update(input) == Result::Ok && card->ticket() != 0 && card->mode() == draw::LightMode::Fake);
    const float values[2 * 9]{2, 0.5f, 0.5f, 1, 1, 1, 1, 3, 5, 3, 0.5f, 0.5f, 1, 1, 1, 1, 1, 5};
    const auto read = draw::LightRows{values, 2, 9, {0, 3, 7, 8}, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}, 1, 0};
    input.rows = &read;
    input.ticket = card->ticket();
    LIBERAFX_CHECK(card->update(input) == Result::Ok && card->lights().empty()); // the engine draws fake lights from the rows
    input.rows = nullptr;
    LIBERAFX_CHECK(box->update(kLbWorld, 0, kLbBox, kLbUnit, 0.1).count == 2); // both, though the card has one engine light
    card->hide();
    LIBERAFX_CHECK(card->ticket() == 0 && box->update(kLbWorld, 0, kLbBox, kLbUnit, 0.2).count == 0);
    box.reset();
    LIBERAFX_CHECK(card->update(input) == Result::Ok && card->ticket() == 0);
}

// A fire lights its smoke already: it leaves out the cards of its own play and takes those of others.
void ownPlay()
{
    auto fire = gpu::Fluid3DSettings{};
    fire.model = 1;
    fire.light.source = 1;
    fire.light.fireStrength = 3;
    LIBERAFX_CHECK(gpu::fluid3DLeavesOut(fire, 5) == 5);
    auto box = BoxLightSelection{};
    box.update(kLbWorld, 5, kLbBox, kLbUnit, 0);
    auto own = CardLights{}, other = CardLights{}, unknown = CardLights{};
    own.publish(kLbWorld, 5, {light(1, 2, 0.5, 0.5)});
    LIBERAFX_CHECK(box.update(kLbWorld, 5, kLbBox, kLbUnit, 0).count == 0);
    other.publish(kLbWorld, 6, {light(1, 3, 0.5, 0.5)});
    LIBERAFX_CHECK(box.update(kLbWorld, 5, kLbBox, kLbUnit, 0).count == 1 && box.lights().places[0][0] == 3);
    unknown.publish(kLbWorld, 0, {light(1, 4, 0.5, 0.5)});
    LIBERAFX_CHECK(box.update(kLbWorld, 5, kLbBox, kLbUnit, 0).count == 2);
    fire.light.fireStrength = 0; // now the cards are its light
    LIBERAFX_CHECK(gpu::fluid3DLeavesOut(fire, 5) == 0 && box.update(kLbWorld, 0, kLbBox, kLbUnit, 0).count == 3);
    fire.light.fireStrength = 3;
    fire.model = 0; // smoke
    LIBERAFX_CHECK(gpu::fluid3DLeavesOut(fire, 5) == 0);
}

void plan()
{
    using namespace liberafx::gpu;
    auto s = Fluid3DSettings{};
    s.light.source = 1;
    LIBERAFX_CHECK(!fluid3DWantsEffectLights(s));
    auto lights = draw::BoxLights{};
    lights.count = 1;
    lights.places[0] = {1, 2, 3, 4};
    lights.colors[0] = {5, 6, 7, 0};
    auto light = Fluid3DLightPlan{};
    const auto next = [&] { LIBERAFX_CHECK(updateFluid3DLight(s, {}, kLbBox, light, &lights)); return light.version; };
    LIBERAFX_CHECK(next() == 1 && light.lights == 0); // the setting is off
    s.light.effectLights = 1;
    LIBERAFX_CHECK(fluid3DWantsEffectLights(s) && next() == 2 && next() == 2 && light.lights == 1);
    LIBERAFX_CHECK(light.points[0] == lights.places[0] && light.points[4] == lights.colors[0] && light.points[1][0] == 0);
    lights.colors[0][0] = 6; // it flickers
    LIBERAFX_CHECK(next() == 3);
    lights.places[0][0] = std::nanf("");
    LIBERAFX_CHECK(!updateFluid3DLight(s, {}, kLbBox, light, &lights) && light.version == 3);
    lights = {};
    LIBERAFX_CHECK(next() == 4 && light.lights == 0);
    LIBERAFX_CHECK(updateFluid3DLight(s, {}, kLbBox, light) && light.version == 4);
    s.model = 2;
    LIBERAFX_CHECK(!fluid3DWantsEffectLights(s)); // water
}
} // namespace world_lights_tests

int main()
{
    world_lights_tests::readers();
    world_lights_tests::place();
    world_lights_tests::choice();
    world_lights_tests::rows();
    world_lights_tests::ownPlay();
    world_lights_tests::plan();
    std::puts("world lights: ok");
    return 0;
}
