#include "LbSpawnableHostInternal.h"
#include "../Math/LbDeterministicMath.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"

#include <algorithm>
#include <array>
#include <cmath>

// #112 Post Process Screens as seen by one drawing camera (docs/design/post-process.md §1.1, §2).
namespace liberafx
{
namespace spawnable_host_post_process_detail
{
constexpr auto kMaxScreens = std::size_t{16};

double dot(const double *a, const double *b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// A place as the camera sees it: 0 to 1 over the view, V down; the middle when it is behind the camera.
struct ScreenPlace final
{
    float u = .5f, v = .5f;
    bool ahead = false, inside = false;
};

// One drawing camera in effect space, and the effect as it sees it.
struct EffectView final
{
    std::array<double, 16> camera{}; // columns Right, Up, Forward and Position (renderViewFromHost)
    const double *projection = nullptr;
    double distance = 0;
    ScreenPlace effect{};

    Result set(const CoordinateBasis &basis, const double hostCameraToWorld[16], const double *effectProjection, const double *owner)
    {
        const auto status = renderViewFromHost(basis, hostCameraToWorld, camera.data());
        if (status != Result::Ok) return status;
        projection = effectProjection;
        const double place[3]{owner[3], owner[7], owner[11]};
        const double offset[3]{place[0] - camera[3], place[1] - camera[7], place[2] - camera[11]};
        distance = std::sqrt(dot(offset, offset));
        effect = see(place);
        return Result::Ok;
    }

    ScreenPlace see(const double place[3]) const
    {
        const double right[3]{camera[0], camera[4], camera[8]}, up[3]{camera[1], camera[5], camera[9]},
            forward[3]{camera[2], camera[6], camera[10]};
        const double offset[3]{place[0] - camera[3], place[1] - camera[7], place[2] - camera[11]};
        const auto depth = dot(offset, forward);
        auto seen = ScreenPlace{};
        if (!(depth > 1e-6)) return seen;
        // Normalised device x, y in -1..1 on screen. Perspective divides by depth * tan(fovY / 2); orthographic by half
        // the view height, whatever the depth (still in front of the camera).
        const auto orthographic = projection[0] == 1;
        const auto halfHeight = orthographic ? projection[1] * .5 : liberafx::math::deterministic::tan(projection[1] * .5);
        const auto scale = orthographic ? halfHeight : depth * halfHeight;
        const auto x = dot(offset, right) / (scale * projection[2]), y = dot(offset, up) / scale;
        seen.ahead = true;
        seen.inside = std::abs(x) <= 1 && std::abs(y) <= 1;
        seen.u = static_cast<float>(.5 + .5 * x);
        seen.v = static_cast<float>(.5 - .5 * y);
        return seen;
    }

    // The effect's own weight after the falloffs.
    double weight(double own, double start, double end, bool fadeOffScreen) const
    {
        auto value = std::isfinite(own) ? std::clamp(own, 0.0, 1.0) : 0.0;
        if (std::isfinite(start) && std::isfinite(end) && end > 0)
            value *= end <= start ? (distance <= end ? 1.0 : 0.0) : std::clamp((end - distance) / (end - start), 0.0, 1.0);
        return fadeOffScreen && !effect.inside ? 0.0 : value;
    }
};
} // namespace spawnable_host_post_process_detail
using namespace spawnable_host_post_process_detail;

auto SpawnableHost::postProcessEntries(const double hostCameraToWorld[16], const double hostProjection[4],
    post_process::Entry *out, std::size_t capacity, std::size_t &count) const -> Result
{
    count = 0;
    if (!hostCameraToWorld || !hostProjection || (capacity && !out)) return Result::InvalidArgument;
    // #124: the projection in effect space (orthographic height in metres).
    auto projection = std::array<double, 4>{};
    if (renderProjectionFromHost(impl_->coordinateBasis, hostProjection, projection.data()) != Result::Ok)
        return Result::InvalidArgument;
    if (!impl_->gameIo) return Result::Ok;
    auto rows = std::array<double, kMaxScreens * 32>{};
    std::uint8_t nodes[kMaxScreens][16]{};
    auto screens = std::size_t{};
    auto status = impl_->gameIo->postProcessScreens(rows.data(), nodes, kMaxScreens, screens);
    if (status != Result::Ok) return status;
    if (screens > kMaxScreens) return Result::InvalidBinary;
    // #391: a Screen that is off at the quality tier or Feature Level is not there, so no engine looks for a camera for it.
    auto shown = std::size_t{};
    for (auto index = std::size_t{}; index < screens; ++index)
    {
        if (impl_->screenOff(nodes[index])) continue;
        if (shown != index) std::copy_n(rows.data() + index * 32, 32, rows.data() + shown * 32);
        ++shown;
    }
    screens = shown;
    if (screens > capacity)
    {
        count = screens;
        return capacity == 0 && !out ? Result::Ok : Result::InsufficientWork;
    }

    auto view = EffectView{};
    status = view.set(impl_->coordinateBasis, hostCameraToWorld, projection.data(), impl_->ownerMatrix.data());
    if (status != Result::Ok) return status;

    for (auto index = std::size_t{}; index < screens; ++index)
    {
        const auto *values = rows.data() + index * 32;
        const auto *control = values + 16;
        auto &entry = out[index];
        entry = {};
        for (auto lane = std::size_t{}; lane < post_process::kLbParameters; ++lane)
            entry.values[lane] = std::isfinite(values[lane]) ? static_cast<float>(values[lane]) : 0.0f;
        const auto weight = view.weight(control[0], control[1], control[2], control[3] >= .5);
        // The blur centre at the effect: its projection, in screen UV (0, 0 top left).
        if (control[6] >= .5 && view.effect.ahead)
        {
            entry.values[post_process::BlurCentreU] = view.effect.u;
            entry.values[post_process::BlurCentreV] = view.effect.v;
        }
        entry.weight = static_cast<float>(weight);
        entry.priority = std::isfinite(control[4]) ? static_cast<std::int32_t>(std::clamp(control[4], -1e6, 1e6)) : 0;
        entry.mode = control[5] >= .5 ? post_process::Mode::Override : post_process::Mode::Blend;
    }
    count = screens;
    return Result::Ok;
}

auto SpawnableHost::postProcessModules(const double hostCameraToWorld[16], const double hostProjection[4],
    std::array<post_process::ModuleEntry, post_process::kLbModules> &out, std::size_t &count) const -> Result
{
    using namespace post_process;
    count = 0;
    if (!hostCameraToWorld || !hostProjection) return Result::InvalidArgument;
    auto projection = std::array<double, 4>{};
    if (renderProjectionFromHost(impl_->coordinateBasis, hostProjection, projection.data()) != Result::Ok)
        return Result::InvalidArgument;
    if (!impl_->gameIo) return Result::Ok;

    auto view = EffectView{};
    auto given = std::array<bool, kLbModules + 1>{};
    auto places = std::array<bool, kLbModuleProperties>{};
    auto modules = std::array<ModuleEntry, kLbModules + 1>{};
    auto whole = std::array<double, kLbEffectProperties>{};
    for (auto index = std::size_t{}; index < whole.size(); ++index) whole[index] = kLbEffectPropertyTable[index].without;
    auto next = std::size_t{}, property = std::size_t{};
    double values[4]{};
    for (;;)
    {
        const auto status = impl_->gameIo->postProcessProperty(next, property, values);
        if (status == Result::NodeNotFound) break;
        if (status == Result::NotReady) return Result::Ok; // nothing was evaluated yet
        if (status != Result::Ok) return status;
        if (!view.projection)
        {
            const auto seen = view.set(impl_->coordinateBasis, hostCameraToWorld, projection.data(), impl_->ownerMatrix.data());
            if (seen != Result::Ok) return seen;
        }
        if (property >= kLbModuleProperties)
        {
            whole[property - kLbModuleProperties] = values[0];
            continue;
        }
        const auto &item = kLbModulePropertyTable[property];
        const auto module = static_cast<std::size_t>(item.module);
        auto &entry = modules[module];
        given[module] = places[property] = true;
        if (item.type == PropertyType::WorldPosition)
        {
            const auto seen = view.see(values);
            entry.values[item.first] = seen.u;
            entry.values[item.first + 1u] = seen.v;
        }
        else if (item.type == PropertyType::Color)
            for (auto lane = 0u; lane < 3; ++lane) entry.values[item.first + lane] = static_cast<float>(values[lane] * values[3]);
        else entry.values[item.first] = static_cast<float>(values[0]);
    }
    if (std::none_of(given.begin(), given.end(), [](bool value) { return value; })) return Result::Ok;

    const auto of = [&](EffectValue value) { return whole[static_cast<std::size_t>(value)]; };
    const auto weight = view.weight(of(EffectValue::Weight), of(EffectValue::FalloffStart), of(EffectValue::FalloffEnd),
        of(EffectValue::FadeOffScreen) >= .5);
    const auto priority = of(EffectValue::Priority);
    for (auto index = std::size_t{}; index < kLbModuleProperties; ++index)
    {
        // A place that the effect does not give is its own.
        const auto &item = kLbModulePropertyTable[index];
        if (item.type != PropertyType::WorldPosition || places[index]) continue;
        modules[static_cast<std::size_t>(item.module)].values[item.first] = view.effect.u;
        modules[static_cast<std::size_t>(item.module)].values[item.first + 1u] = view.effect.v;
    }
    for (auto module = std::size_t{1}; module <= kLbModules; ++module)
    {
        if (!given[module]) continue;
        auto &entry = modules[module];
        for (auto &value : entry.values) value = std::isfinite(value) ? value : 0.0f;
        entry.module = static_cast<Module>(module);
        entry.weight = static_cast<float>(weight);
        entry.priority = std::isfinite(priority) ? static_cast<std::int32_t>(std::clamp(std::round(priority), -1e6, 1e6)) : 0;
        entry.mode = of(EffectValue::Override) >= .5 ? Mode::Override : Mode::Blend;
        out[count++] = entry;
    }
    return Result::Ok;
}
} // namespace liberafx
