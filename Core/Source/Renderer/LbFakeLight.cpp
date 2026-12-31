// #150 the arithmetic of the fake lights (LbFakeLight.h).
#include "liberafx/engine/Renderer/LbFakeLight.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace liberafx::draw {

namespace fake_light_detail {
constexpr auto kLbLines = 540.0;
constexpr auto kLbWholeUpTo = 360.0; // lines: a small picture keeps a sum of its own size
constexpr auto kLbPast = 0.1;        // of kLbLines: how far past a limit the size must be

auto automatic(double part) noexcept -> std::uint32_t
{
    if (part * kLbLines <= kLbWholeUpTo) return 1;
    return static_cast<std::uint32_t>(std::clamp(std::floor(part + 0.5), 2.0, static_cast<double>(kLbFakeLightSmallest)));
}
} // namespace fake_light_detail
using namespace fake_light_detail;

auto fakeLightStep(double resolution, std::uint32_t width, std::uint32_t height, std::uint32_t previous) noexcept -> std::uint32_t
{
    if (!std::isfinite(resolution) || resolution < 0) return 0;
    if (resolution > 0)
    {
        auto best = 1u;
        for (auto step = 2u; step <= kLbFakeLightSmallest; ++step)
            if (std::fabs(resolution - 1.0 / step) < std::fabs(resolution - 1.0 / best) - 1e-9) best = step;
        return best;
    }
    // The lines of a 16:9 picture with as many pixels, so an upright one and half a split screen are judged fairly.
    const auto part = std::sqrt(static_cast<double>(width) * height * 9.0 / 16.0) / kLbLines;
    if (previous < 1 || previous > kLbFakeLightSmallest) return automatic(part);
    const auto atLeast = automatic(std::max(part - kLbPast, 0.0));
    const auto atMost = automatic(part + kLbPast);
    return std::clamp(previous, atLeast, atMost);
}

auto fakeLightRow(const Light& light, const std::array<double, 12>& toCamera, double unitsPerMetre,
    std::array<float, kLbFakeLightRowFloats>& row) noexcept -> bool
{
    auto place = std::array<double, 3>{};
    for (auto axis = std::size_t{}; axis < 3; ++axis)
    {
        place[axis] = toCamera[axis * 4 + 3];
        for (auto lane = std::size_t{}; lane < 3; ++lane) place[axis] += toCamera[axis * 4 + lane] * light.position[lane];
    }
    if (!(place[2] > -light.radius)) return false;
    const auto strength = static_cast<float>(unitsPerMetre * unitsPerMetre); // of a light at one host unit
    row = {static_cast<float>(place[0]), static_cast<float>(place[1]), static_cast<float>(place[2]), light.radius,
        light.color[0] * strength, light.color[1] * strength, light.color[2] * strength,
        static_cast<float>(kLbFakeLightNearest * unitsPerMetre)};
    return true;
}

void addFakeLights(const Light* lights, std::size_t count, const std::array<double, 12>& toCamera, double unitsPerMetre,
    std::vector<float>& rows, bool& limit)
{
    auto row = std::array<float, kLbFakeLightRowFloats>{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
        if (!fakeLightRow(lights[index], toCamera, unitsPerMetre, row)) continue;
        if (rows.size() >= std::size_t{kLbMaxCameraLights} * row.size())
        {
            limit = true;
            return;
        }
        rows.insert(rows.end(), row.begin(), row.end());
    }
}

auto fakeLightRoom(std::uint32_t cpuLights, std::uint64_t gpuParticles, bool& limit) noexcept -> std::uint32_t
{
    if (cpuLights + gpuParticles <= kLbMaxCameraLights) return static_cast<std::uint32_t>(cpuLights + gpuParticles);
    limit = true;
    return kLbMaxCameraLights;
}

auto fakeLightNotice(bool limit) noexcept -> const char*
{
    static auto said = std::atomic<bool>{false};
    if (!limit || said.exchange(true)) return nullptr;
    return "LIBERA FX: the Light Renderers that one camera sees have more particles than the 65,536 fake lights it can draw; the others give no light.";
}

auto fakeLightConstants(const FakeLightView& view) noexcept -> FakeLightConstants
{
    const auto number = [](double value) { return static_cast<float>(value); };
    auto out = FakeLightConstants{};
    const auto step = std::max(view.step, 1u);
    out.screen = {number(view.width), number(view.height), number(1.0 / view.width), number(1.0 / view.height)};
    out.sum = {number(step), number(fakeLightSide(view.width, step)), number(fakeLightSide(view.height, step)), number(view.first[0])};
    const auto turn = view.flipped ? -1.0 : 1.0;
    out.unproject = {number(2 / view.scale[0]), number(2 * turn / view.scale[1]), number((-1 - view.shift[0]) / view.scale[0]),
        number((-turn - view.shift[1]) / view.scale[1])};
    // Without a far plane the sky's depth is x: a very large distance, not an infinite one.
    const auto sky = std::fabs(view.depth[0]) < 1e-12 ? 1e-12 : -view.depth[0];
    out.depthRead = view.orthographic ? std::array<float, 4>{number(1 / view.depth[1]), number(-view.depth[0]), 1, 0}
                                      : std::array<float, 4>{number(view.depth[1]), number(sky), 0, 0};
    out.depthRead[3] = number(view.first[1]);
    out.options = {view.engineNormals ? 1.0f : 0.0f, view.pictureLight, view.clipUp, 0};
    return out;
}

void setProjection(FakeLightView& view, const std::array<double, 16>& projection) noexcept
{
    const auto& m = projection;
    view.orthographic = m[14] == 0; // w does not follow the distance
    const auto lane = view.orthographic ? std::size_t{3} : std::size_t{2};
    view.scale = {m[0], m[5]};
    view.shift = {m[lane], m[4 + lane]};
    view.depth = {m[8 + lane], m[8 + (5 - lane)]};
}

} // namespace liberafx::draw
