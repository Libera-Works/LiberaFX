// #349: pictures of a Fluid 3D smoke and an explosion, today's look beside the lit one, drawn on the CPU with the shaders' own text.
//   liberafx_fluid3d_light_pictures <folder> [threads] [smoke|thick|explosion] [motion|life]
// Writes one .ppm per picture (sRGB, no tone curve) and keeps the simulated volumes in the folder, so that a second run only draws.
// Sequences instead of single pictures: "motion" (the smoke moves, the light turns, the camera turns), "life" (from the start to the end).
// Not a test: Fluid3DLightTests.cpp checks the formula.

#include "../../Source/Gpu/LbFluid3DReference.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fluid3d_light_pictures
{
using namespace liberafx::gpu_reference;
using namespace liberafx::gpu_reference::fluid3d_draw;
constexpr auto kLbPictureSize = 480;
constexpr auto kLbMotionFrames = 24, kLbLifeFrames = 300;

auto since(std::chrono::steady_clock::time_point start) -> double
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

struct Effect final
{
    std::string name;
    liberafx::gpu::Fluid3DSettings settings;
    int frames = 0;
};

auto effect(const std::string& name) -> Effect
{
    auto result = Effect{name, {}, 200};
    auto& s = result.settings;
    s.vorticity = 1.5f; // Fluid3DPresets.Create(Smoke): the bundled sample Fluid3DSmoke
    if (name == "smoke") return result;
    // The two lit samples (Editor/Assets/Samples/Unlisted/Fluid3DThickSmoke.lfxproj and Fluid3DExplosion.lfxproj): the same values.
    s.height = 96;
    s.domainHeight = 1.5f;
    s.forceCount = 1; // curl noise breaks the round column up
    s.forces[0].kind = 2;
    s.forces[0].seed = 7;
    s.forces[0].animationSpeed = 1;
    if (name == "thick")
    {
        s.width = s.depth = 80; // room for the cloud, as below
        s.height = 104;
        s.domainWidth = s.domainDepth = 1.25f;
        s.domainHeight = 1.625f;
        s.sourceY = 0.148f;
        s.sourceRadius = 0.13f;
        s.sourceVelocityY = 1.4f;
        s.sourceSeconds = 1;
        s.densityDissipation = 1.2f;
        s.velocityDissipation = 1.2f;
        s.absorption = 180;
        s.vorticity = 9;
        s.forces[0].strength = 0.1f;
        s.forces[0].frequency = 9;
        result.frames = 80;
        return result;
    }
    s.width = s.depth = 72; // room for the cloud: it is gone before it reaches the walls
    s.domainWidth = s.domainDepth = 1.35f;
    s.domainHeight = 1.8f;
    s.model = 1;
    s.sourceTemperature = 2;
    s.fuelBurnRate = 6;
    s.heatYield = 1.2f;
    s.coolingRate = 1.1f;
    s.sourceY = 0.22f;
    s.sourceRadius = 0.19f;
    s.sourceAmount = 400;
    s.sourceVelocityY = 1.4f;
    s.sourceSeconds = 0.1f;
    s.densityDissipation = 2.2f;
    s.velocityDissipation = 3;
    s.buoyancy = 1.2f;
    s.absorption = 260;
    s.emission = 7;
    s.vorticity = 14;
    s.colorG = 0.35f;
    s.colorB = 0.08f;
    s.forces[0].strength = 0.25f;
    s.forces[0].frequency = 10;
    result.frames = 45;
    return result;
}

auto simulate(const Effect& effect, const std::filesystem::path& folder, int threads) -> void
{
    const auto cache = folder / (effect.name + ".volume");
    auto published = std::vector<float4>(std::size_t(liberafx::gpu::fluid3DCellCount(effect.settings)) * 2);
    if (auto file = std::ifstream(cache, std::ios::binary); file)
    {
        file.read(reinterpret_cast<char*>(published.data()), std::streamsize(published.size() * sizeof(float4)));
    }
    else
    {
        auto simulation = fluid3d_simulation::Simulation(effect.settings, threads);
        const auto start = std::chrono::steady_clock::now();
        for (auto frame = 0; frame < effect.frames; ++frame)
        {
            simulation.step(1.0f / 60.0f);
        }
        std::printf("%s: %.0f ms for one frame of the simulation\n", effect.name.c_str(), since(start) / effect.frames);
        published = simulation.fields.back();
        std::ofstream(cache, std::ios::binary)
            .write(reinterpret_cast<const char*>(published.data()), std::streamsize(published.size() * sizeof(float4)));
    }
    show(effect.settings, published);
}

auto srgb(float v) -> unsigned char
{
    v = std::clamp(v, 0.0f, 1.0f);
    v = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    return static_cast<unsigned char>(v * 255.0f + 0.5f);
}

// turn: the camera's way around the box, in degrees.
auto draw(const std::filesystem::path& file, int threads, float turn = 0) -> void
{
    const auto centre = float3(bound.Domain.x, bound.Domain.y, bound.Domain.z) * 0.5f;
    const auto distance = 1.37f * std::max(bound.Domain.y, 1.5f);
    const auto angle = turn * 3.14159265f / 180.0f;
    const auto eye = centre + float3(-distance * std::sin(angle), 0.12f, -distance * std::cos(angle));
    const auto forward = normalize(centre - eye);
    const auto right = normalize(cross(float3(0, 1, 0), forward));
    const auto up = cross(forward, right);
    bound.Camera = float4(eye, 1.0f);
    const auto start = std::chrono::steady_clock::now();
    auto pixels = std::vector<unsigned char>(std::size_t(kLbPictureSize) * kLbPictureSize * 3);
    dispatch(kLbPictureSize, 1, kLbPictureSize, threads, [&](const uint3& id) {
        const auto x = (float(id.x) + 0.5f) / kLbPictureSize * 2 - 1, y = 1 - (float(id.z) + 0.5f) / kLbPictureSize * 2;
        const auto background = lerp(float3(0.10f, 0.12f, 0.15f), float3(0.03f, 0.04f, 0.06f), y * 0.5f + 0.5f);
        auto colour = look(normalize(forward + right * (x * 0.36f) + up * (y * 0.36f)));
        const auto shown = float3(colour.xyz()) + background * (1.0f - colour.w);
        auto* out = &pixels[(std::size_t(id.z) * kLbPictureSize + id.x) * 3];
        out[0] = srgb(shown.x);
        out[1] = srgb(shown.y);
        out[2] = srgb(shown.z);
    });
    std::printf("%s: %.0f ms\n", file.filename().string().c_str(), since(start));
    auto stream = std::ofstream(file, std::ios::binary);
    stream << "P6\n" << kLbPictureSize << ' ' << kLbPictureSize << "\n255\n";
    stream.write(reinterpret_cast<const char*>(pixels.data()), std::streamsize(pixels.size()));
}

// A low sun from the right, a little towards the viewer, and a weak blue sky.
auto scene(bool fire) -> liberafx::gpu::Fluid3DSceneLight
{
    if (fire) return {3, {0.85f, 0.5f, -0.25f}, {1.5f, 1.38f, 1.2f}, {0.18f, 0.22f, 0.30f}};
    return {3, {0.85f, 0.5f, -0.25f}, {1.05f, 0.98f, 0.88f}, {0.07f, 0.09f, 0.13f}};
}

auto run(const std::filesystem::path& folder, const std::string& name, int threads) -> void
{
    const auto fire = name == "explosion";
    auto chosen = effect(name);
    simulate(chosen, folder, threads);
    const auto picture = [&](const char* kind) { draw(folder / (name + "-" + kind + ".ppm"), threads); };
    bound.lit = false;
    picture("today");
    auto& s = chosen.settings;
    s.light.source = 1;
    for (const auto coarse : {1u, 0u})
    {
        s.light.coarse = coarse;
        const auto start = std::chrono::steady_clock::now();
        light(s, scene(fire), threads);
        std::printf("%s: %.0f ms for the light grid of %.0f cells an axis\n", name.c_str(), since(start), bound.LightCells.x);
        picture(coarse ? "lit-16" : "lit-32");
    }
    // What a new effect gets with its own light and no other value touched.
    s.light = {};
    s.light.source = 2;
    light(s, scene(fire), threads);
    picture("start-values");
    // The sun behind the smoke.
    s.light.source = 1;
    auto behind = scene(fire);
    behind.towards[0] = 0.35f;
    behind.towards[1] = 0.35f;
    behind.towards[2] = 0.85f;
    light(s, behind, threads);
    picture("behind");
}

// Pictures for the eye that follows them: the smoke moves, then the light turns, then the camera.
auto motion(const std::filesystem::path& folder, const std::string& name, int threads) -> void
{
    const auto fire = name == "explosion";
    const auto chosen = effect(name);
    auto s = chosen.settings;
    s.light.source = 1;
    auto simulation = fluid3d_simulation::Simulation(chosen.settings, threads);
    const auto file = [&](const char* kind, int index) { return folder / (name + "-" + kind + "-" + std::to_string(1000 + index) + ".ppm"); };
    for (auto frame = 0; frame < chosen.frames; ++frame)
    {
        simulation.step(1.0f / 60.0f);
        if (frame + kLbMotionFrames < chosen.frames) continue;
        show(s, simulation.fields.back());
        light(s, scene(fire), threads);
        draw(file("moves", frame + kLbMotionFrames - chosen.frames), threads);
        bound.lit = false; // the same frame unlit: what of the change is the smoke itself
        draw(file("unlit", frame + kLbMotionFrames - chosen.frames), threads);
    }
    for (auto index = 0; index < kLbMotionFrames; ++index)
    {
        auto turned = scene(fire);
        const auto angle = float(index) * 3.14159265f / 180.0f * 2; // 120 degrees a second
        turned.towards[0] = 0.88f * std::cos(angle);
        turned.towards[2] = -0.88f * std::sin(angle);
        light(s, turned, threads);
        draw(file("light", index), threads);
    }
    light(s, scene(fire), threads);
    for (auto index = 0; index < kLbMotionFrames; ++index) draw(file("camera", index), threads, float(index));
}
// The whole life of an effect, twelve pictures a second: for choosing the values of a sample.
auto life(const std::filesystem::path& folder, const std::string& name, int threads) -> void
{
    const auto chosen = effect(name);
    auto s = chosen.settings;
    s.light.source = 1;
    auto simulation = fluid3d_simulation::Simulation(s, threads);
    for (auto frame = 0; frame < kLbLifeFrames; ++frame)
    {
        simulation.step(1.0f / 60.0f);
        if (frame % 5 != 4) continue;
        show(s, simulation.fields.back());
        light(s, scene(name == "explosion"), threads);
        draw(folder / (name + "-life-" + std::to_string(1000 + frame + 1) + ".ppm"), threads);
    }
}
} // namespace fluid3d_light_pictures

int main(int count, char** arguments)
{
    if (count < 2) return 2;
    const auto folder = std::filesystem::path(arguments[1]);
    std::filesystem::create_directories(folder);
    const auto threads = count > 2 ? std::max(1, std::atoi(arguments[2])) : 4;
    const auto only = count > 3 ? std::string(arguments[3]) : std::string{};
    const auto mode = count > 4 ? std::string(arguments[4]) : std::string{};
    using namespace fluid3d_light_pictures;
    for (const auto* name : {"smoke", "thick", "explosion"})
        if (only.empty() || only == name) (mode == "motion" ? motion : mode == "life" ? life : run)(folder, name, threads);
    return 0;
}
