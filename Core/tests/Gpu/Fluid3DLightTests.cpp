// #349: the formula of the light grid of Fluid 3D (Core/Shared/Shaders/Fluid3DLight), run as C++ from the shader's text.

#include "../TestCheck.h"
#include "../../Source/Gpu/LbFluid3DReference.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace fluid3d_light_tests
{
using namespace liberafx::gpu_reference;
using namespace liberafx::gpu_reference::fluid3d_draw;

auto near(float a, float b, float tolerance) -> bool { return std::fabs(a - b) <= tolerance; }

// A box of 1 x 2 x 1 metres with the same smoke everywhere.
auto scene(float density) -> void
{
    bound = DrawInput{};
    bound.Fields.resize(16, 32, 16);
    bound.Heat.resize(16, 32, 16);
    for (auto& texel : bound.Fields.texels) texel.w = density;
    for (auto& texel : bound.Heat.texels) texel.y = density;
    bound.Grid = float4(16, 32, 16, 128);
    bound.Domain = float4(1, 2, 1, 5);
    bound.Look = float4(0, 2, 1, 1);
    bound.LightCells.w = 32;
}

auto shadow() -> void
{
    scene(0.0f);
    makeLightGrid(4, 8, 4, 1);
    for (const auto& texel : bound.LightGrid.texels) LIBERAFX_CHECK(texel.x == 0 && texel.w == 0);
    LIBERAFX_CHECK(LiberaFluid3DLightingLeft(0.0f, 1.0f) == 1.0f);
    // Even smoke: the depth is absorption x way to the wall, whatever the direction, the grid and the number of steps.
    for (const auto steps : {3.0f, 32.0f})
        for (const auto way : {float3(0, 1, 0), normalize(float3(0.8f, 0.5f, -0.3f))})
        {
            scene(0.6f);
            bound.LightDirection = float4(way, 1.0f);
            bound.LightCells.w = steps;
            makeLightGrid(4, 8, 4, 1);
            for (auto z = 0; z < 4; ++z)
                for (auto y = 0; y < 8; ++y)
                    for (auto x = 0; x < 4; ++x)
                    {
                        const auto position = float3((x + 0.5f) / 4, (y + 0.5f) / 4, (z + 0.5f) / 4);
                        const auto expected = 0.6f * 5.0f * LiberaFluid3DLightExit(position, way);
                        LIBERAFX_CHECK(near(bound.LightGrid.at(x, y, z).w, expected, 0.001f));
                    }
        }
    // No light in the scene: no way is walked.
    bound.LightDirection.w = 0;
    makeLightGrid(4, 8, 4, 1);
    for (const auto& texel : bound.LightGrid.texels) LIBERAFX_CHECK(texel.w == 0);
}

// The light of one hot place reaches the cells around it, less with the distance. A little way off both grids agree; at the hot
// place itself the coarse one is darker, as it spreads a flame of the size of its cell over its neighbours.
auto glow() -> void
{
    auto fine = 0.0f;
    for (const auto cells : {8, 4})
    {
        scene(0.1f);
        bound.Look.x = 1;
        for (auto z = 6; z < 10; ++z)
            for (auto y = 14; y < 18; ++y)
                for (auto x = 6; x < 10; ++x) bound.Heat.texels[std::size_t(x) + 16 * (y + 32 * z)].x = 2;
        bound.Glow = float4(0.6f, 1.0f, 6.0f, 0.0f);
        makeLightGrid(cells, cells * 2, cells, 1);
        const auto at = [](float y) { return bound.LightGrid.sample(float3(0.5f, y, 0.5f)).x; };
        LIBERAFX_CHECK(at(0.5f) > at(0.65f) && at(0.65f) > at(0.95f));
        if (cells == 8)
        {
            fine = at(0.65f);
            continue;
        }
        LIBERAFX_CHECK(near(at(0.65f) / fine, 1.0f, 0.2f));
    }
    bound.Glow.z = 0;
    makeLightGrid(4, 8, 4, 1);
    for (const auto& texel : bound.LightGrid.texels) LIBERAFX_CHECK(texel.x == 0);
}

// Lights of Light Renderers: the falloff of Core's lightFalloff, never nearer than half the diagonal of a cell, and behind the fire.
auto points() -> void
{
    scene(0.3f);
    makeLightGrid(4, 8, 4, 1);
    const auto plain = bound.LightGrid.texels;
    bound.points = true;
    makeLightGrid(4, 8, 4, 1);
    LIBERAFX_CHECK(std::memcmp(plain.data(), bound.LightGrid.texels.data(), plain.size() * sizeof plain[0]) == 0); // none there: the same bits
    bound.Place0 = float4(0.375f, 0.375f, 0.375f, 1.5f); // the middle of cell 1 1 1
    bound.Color0 = float4(2, 1, 0, 0);
    bound.Place3 = float4(2.0f, 1.0f, 0.5f, 0.5f); // its radius ends outside the box
    bound.Color3 = float4(9, 9, 9, 0);
    makeLightGrid(4, 8, 4, 1);
    const auto nearest = 0.5 * std::sqrt(3 * 0.25 * 0.25);
    for (auto z = 0; z < 4; ++z)
        for (auto y = 0; y < 8; ++y)
            for (auto x = 0; x < 4; ++x)
            {
                const auto away = 0.25 * std::sqrt(double((x - 1) * (x - 1) + (y - 1) * (y - 1) + (z - 1) * (z - 1)));
                const auto edge = away < 1.5 ? 1 - std::pow(away / 1.5, 4) : 0;
                const auto expected = float(2 * edge * edge / std::pow(std::max(away, nearest), 2));
                const auto& texel = bound.LightGrid.at(x, y, z);
                LIBERAFX_CHECK(near(texel.x, expected, 1.e-4f * std::max(1.0f, expected)) && near(texel.y, texel.x / 2, 1.e-4f) && texel.z == 0);
                LIBERAFX_CHECK(texel.w == plain[std::size_t(x) + 4 * (y + 8 * z)].w);
            }
    bound = DrawInput{};
}

// Light that goes through moves light to the side towards the sun and adds none.
auto phase() -> void
{
    for (const auto through : {0.0f, 0.5f, 1.0f})
    {
        auto total = 0.0;
        constexpr auto parts = 20000;
        for (auto index = 0; index < parts; ++index) total += LiberaFluid3DLightingPhase((index + 0.5f) / parts * 2 - 1, through);
        LIBERAFX_CHECK(std::fabs(total / parts - 1) < 0.001);
    }
}

// A volume that is not lit does not read the grid: the same bits whatever the grid holds.
auto off() -> void
{
    const auto pixel = [] {
        auto varyings = VolumeVaryings{};
        varyings.domain = float4(0.5f, 1.0f, 1.0f, 1.0f);
        return VolumePixelMain(varyings);
    };
    scene(0.3f);
    bound.Camera = float4(0.5f, 1.0f, -2.0f, 1.0f);
    bound.Color = float4(1, 1, 1, 1);
    const auto before = pixel();
    makeLightGrid(4, 8, 4, 1);
    bound.Sun = float4(9, 9, 9, 1);
    const auto after = pixel();
    LIBERAFX_CHECK(before.w > 0.1f && std::memcmp(&before, &after, sizeof before) == 0);
    bound.lit = true;
    const auto lit = pixel();
    LIBERAFX_CHECK(lit.w == before.w && lit.x != before.x); // the light changes the colour, never how much is covered
}
// Water that the walls of the box cut (#427): the cut is even, however little the fraction of full water varies, in every direction.
auto waterWall() -> void
{
    // speed: of all the water, or only of the layer on top, which then rubs on the water below.
    const auto see = [](const float3& eye, const float3& direction, float slope, float speed = 0, bool layer = false) {
        scene(0.0f);
        for (auto at = std::size_t{0}; at < bound.Fields.texels.size(); ++at) bound.Fields.texels[at].x = !layer || at / 16 % 32 >= 22 ? speed : 0.0f;
        bound.Look.x = 2;
        for (auto z = 0; z < 16; ++z)
            for (auto y = 0; y < 32; ++y)
                for (auto x = 0; x < 16; ++x) bound.Heat.texels[std::size_t(x) + 16 * (y + 32 * z)].z = y < 24 ? 1.0f - slope * float(z) : 0.0f;
        bound.Light = float4(0.35f, 1.0f, 0.25f, 0.0f);
        bound.Color = float4(0.1f, 0.4f, 1.0f, 1.0f);
        bound.Camera = float4(eye, 1.0f);
        return look(direction);
    };
    for (const auto x : {-0.2f, 0.0f, 0.2f})
    {
        const auto direction = normalize(float3(x, -0.1f, 1.0f));
        const auto still = see(float3(0.5f, 1.0f, -2.0f), direction, 0.0f);
        LIBERAFX_CHECK(still.w > 0.5f && still.x < 0.3f); // blue, not the white of a surface seen from its edge
        for (const auto slope : {0.0001f, -0.0001f}) // the noise points into the box, then out of it
        {
            const auto seen = see(float3(0.5f, 1.0f, -2.0f), direction, slope);
            LIBERAFX_CHECK(near(seen.x, still.x, 0.001f) && near(seen.y, still.y, 0.001f) && near(seen.z, still.z, 0.001f));
        }
    }
    // Water that rubs on water has foam on its surface, not where the box cuts it. Water that moves as one has none, however fast (#474).
    const auto ahead = float3(0.0f, 0.0f, 1.0f), down = normalize(float3(0.01f, -1.0f, 0.01f));
    LIBERAFX_CHECK(near(see(float3(0.5f, 1.0f, -2.0f), ahead, 0, 3, true).x, see(float3(0.5f, 1.0f, -2.0f), ahead, 0).x, 0.001f));
    LIBERAFX_CHECK(see(float3(0.5f, 4.0f, 0.5f), down, 0, 3, true).x > see(float3(0.5f, 4.0f, 0.5f), down, 0).x + 0.3f);
    LIBERAFX_CHECK(near(see(float3(0.5f, 4.0f, 0.5f), down, 0, 3).x, see(float3(0.5f, 4.0f, 0.5f), down, 0).x, 0.001f));
    // A camera in the water, and the water's own surface seen from above.
    LIBERAFX_CHECK(see(float3(0.5f, 0.7f, 0.5f), normalize(float3(0.2f, 0.1f, 1.0f)), 0.0001f).x < 0.3f);
    const auto above = see(float3(0.5f, 4.0f, 0.5f), normalize(float3(0.01f, -1.0f, 0.01f)), 0.0f);
    LIBERAFX_CHECK(above.w > 0.9f && above.x < 0.3f && above.y > above.x + 0.03f && above.z > above.y);
}

// The opacity of the fluid's colour fades the whole picture: over any background it lies between the full fluid and no fluid.
auto opacity() -> void
{
    for (const auto model : {0.0f, 1.0f})
        for (const auto lit : {false, true})
        {
            scene(4.0f);
            for (auto& texel : bound.Heat.texels) texel.x = model;
            bound.Look.x = model;
            bound.lit = lit;
            bound.LightDirection = float4(0.0f, 0.0f, -1.0f, 1.0f); // from behind the camera: the seen side is bright
            bound.SunDirection = float4(0.0f, 0.0f, -1.0f, 0.0f);
            if (lit) makeLightGrid(4, 8, 4, 1);
            bound.Light = float4(0.35f, 1.0f, 0.25f, 0.0f);
            bound.Camera = float4(0.5f, 1.0f, -3.0f, 1.0f);
            bound.Color = float4(0.8f, 0.8f, 0.8f, 1.0f);
            const auto full = look(float3(0, 0, 1));
            LIBERAFX_CHECK(full.x > 0.05f && full.w > 0.9f);
            for (const auto part : {0.5f, 0.0f})
            {
                bound.Color.w = part;
                const auto faded = look(float3(0, 0, 1));
                LIBERAFX_CHECK(near(faded.x, full.x * part, 0.0001f) && near(faded.w, full.w * part, 0.0001f));
            }
        }
}

// Core's plan: the size of the grid, which light is used, and what is refused.
auto plan() -> void
{
    using namespace liberafx::gpu;
    auto s = Fluid3DSettings{};
    auto scene = liberafx::SceneLight{3, {0, 0, 2}, {0.5f, 0.4f, 0.3f}, {0.1f, 0.2f, 0.3f}};
    auto out = Fluid3DLightPlan{};
    LIBERAFX_CHECK(!makeFluid3DLight(s, scene, out) && fluid3DLightBytes(s) == 0); // off
    s.light.source = 1;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.cells[0] == 32 && out.cells[2] == 32 && out.embers == 0);
    LIBERAFX_CHECK(out.grid[3][2] == 1 && out.grid[3][3] == 1 && out.draw[1][0] == 0.5f && out.draw[2][2] == 0.3f);
    LIBERAFX_CHECK(fluid3DLightBytes(s) == 256 * 1024);
    s.light.coarse = 1;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.cells[1] == 16);
    s.light.coarse = 0;
    // Every size stays inside the limit.
    for (const auto size : {8u, 9u, 64u, 100u, 122u, 256u})
    {
        s.width = size;
        s.height = 64;
        s.depth = 64;
        const auto c = fluid3DLightCells(s);
        LIBERAFX_CHECK(c[0] <= 64 && c[1] <= 64 && c[2] <= 64 && c[0] * c[1] * c[2] <= 32768 && c[0] * c[1] * c[2] > 0);
    }
    s.width = 64;
    // A scene without a directional light: no sun, only the light from all around.
    scene.sun[0] = scene.sun[1] = scene.sun[2] = 0;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.grid[3][3] == 0 && out.draw[1][0] == 0 && out.draw[2][0] == 0.1f);
    // A renderer without values, and the choice of its own light: the settings' light.
    scene.known = 0;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.draw[1][0] == 1 && out.draw[2][0] == s.light.ambientR && out.grid[3][1] > 0.5f);
    scene.known = liberafx::kLbSceneAmbientKnown;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.draw[1][0] == 1 && out.draw[2][0] == 0.1f);
    scene.known = 3;
    s.light.source = 2;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.draw[1][0] == 1);
    // Daylight in physical units and no light from all around: the own one grows with the sun, or the shadow were black.
    s.light.source = 1;
    scene.known = liberafx::kLbSceneSunKnown;
    scene.sun[0] = 4;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.draw[1][0] == 4 && std::abs(out.draw[2][0] - 4 * s.light.ambientR) < 1.e-5f);
    scene.sun[0] = 0.5f; // a weaker light than 1 leaves it as it is
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.draw[2][0] == s.light.ambientR);
    scene.known = 3;
    s.light.source = 2;
    s.model = 1;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.embers == 1 && out.grid[6][0] == s.light.fireReach && out.grid[6][2] == 6);
    LIBERAFX_CHECK(fluid3DLightBytes(s) == 512 * 1024);
    s.light.fireStrength = 0;
    LIBERAFX_CHECK(makeFluid3DLight(s, scene, out) && out.embers == 0 && out.grid[6][2] == 0);
    s.model = 2;
    LIBERAFX_CHECK(!makeFluid3DLight(s, scene, out)); // water keeps its own look
    s.model = 0;
    scene.towards[0] = std::nanf("");
    s.light.source = 1;
    LIBERAFX_CHECK(!makeFluid3DLight(s, scene, out));
    s.light.directionX = s.light.directionY = s.light.directionZ = 0;
    LIBERAFX_CHECK(!validFluid3DSettings(s));
}

// From frame to frame: another version only when the grid must be made again.
auto again() -> void
{
    using namespace liberafx::gpu;
    auto s = Fluid3DSettings{};
    s.light.source = 1;
    auto scene = liberafx::SceneLight{3, {0, 1, 0}, {1, 1, 1}, {0.1f, 0.1f, 0.1f}};
    double box[]{2, 0, 0, 5, 0, 2, 0, 6, 0, 0, 2, 7, 0, 0, 0, 1};
    auto plan = Fluid3DLightPlan{};
    const auto next = [&] { LIBERAFX_CHECK(updateFluid3DLight(s, scene, box, plan)); return plan.version; };
    LIBERAFX_CHECK(next() == 1 && plan.grid[3][1] == 1 && plan.draw[0][1] == 1);
    LIBERAFX_CHECK(next() == 1 && next() == 1); // nothing changed
    box[3] = -40;                               // the fluid flies
    scene.sun[0] = 3;                           // another colour is the draw's
    scene.ambient[2] = 0.5f;
    s.light.shadowStrength = 2;
    LIBERAFX_CHECK(next() == 1 && plan.draw[1][0] == 3 && plan.draw[1][3] == 2 && plan.draw[2][2] == 0.5f);
    scene.towards[0] = 1; // the light turns
    LIBERAFX_CHECK(next() == 2 && near(plan.grid[3][0], std::sqrt(0.5f), 1.e-6f) && next() == 2);
    // The fluid turns by a quarter about Z: its X points along the world's Y.
    box[0] = 0, box[1] = -2, box[4] = 2, box[5] = 0;
    LIBERAFX_CHECK(next() == 3 && near(plan.grid[3][0], std::sqrt(0.5f), 1.e-6f) && near(plan.grid[3][1], -std::sqrt(0.5f), 1.e-6f));
    scene.sun[0] = scene.sun[1] = scene.sun[2] = 0; // the light goes out
    LIBERAFX_CHECK(next() == 4 && plan.grid[3][3] == 0);
    s.light.coarse = 1;
    LIBERAFX_CHECK(next() == 5 && plan.cells[0] == 16);
    // Its own light stands with the box: the scene and the place do not matter.
    s.light.source = 2;
    LIBERAFX_CHECK(next() == 6);
    box[0] = 1;
    scene.towards[2] = 9;
    LIBERAFX_CHECK(next() == 6);
    // A flat box, or no number: the last answer stays.
    s.light.source = 1;
    box[0] = box[1] = 0;
    LIBERAFX_CHECK(!updateFluid3DLight(s, scene, box, plan) && plan.version == 6);
    box[0] = std::nan("");
    LIBERAFX_CHECK(!updateFluid3DLight(s, scene, box, plan) && plan.version == 6);
    plan.version = ~0u; // 0 is no version
    s.light.source = 2;
    s.light.coarse = 0;
    LIBERAFX_CHECK(next() == 1);
    s.light.source = 0;
    LIBERAFX_CHECK(!updateFluid3DLight(s, scene, box, plan) && plan.version == 0 && plan.cells[0] == 0);
}
} // namespace fluid3d_light_tests

int main()
{
    fluid3d_light_tests::shadow();
    fluid3d_light_tests::glow();
    fluid3d_light_tests::points();
    fluid3d_light_tests::opacity();
    fluid3d_light_tests::again();
    fluid3d_light_tests::waterWall();
    fluid3d_light_tests::phase();
    fluid3d_light_tests::off();
    fluid3d_light_tests::plan();
    std::puts("Fluid 3D light grid: passed");
    return 0;
}
