#include "LbSpawnableHostInternal.h"
#include "../Math/LbDeterministicMath.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"

#include <algorithm>
#include <array>
#include <cmath>

// What an effect asks of the engine's post process, as one drawing camera sees it (docs/design/post-process.md §2).
namespace liberafx
{
namespace spawnable_host_post_process_detail
{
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

// What the Output Properties of an effect give, as one camera sees it.
struct Asks final
{
    EffectView view{};
    std::array<bool, post_process::kLbModules + 1> given{};
    std::array<bool, post_process::kLbModuleProperties> places{};
    std::array<post_process::ModuleEntry, post_process::kLbModules + 1> modules{};
    std::array<double, post_process::kLbEffectProperties> whole{};
    post_process::RadialBlurSource blur{};

    double of(post_process::EffectValue value) const { return whole[static_cast<std::size_t>(value)]; }
    double weight() const
    {
        using post_process::EffectValue;
        return view.weight(of(EffectValue::Weight), of(EffectValue::FalloffStart), of(EffectValue::FalloffEnd), of(EffectValue::FadeOffScreen) >= .5);
    }
    std::int32_t priority() const
    {
        const auto value = of(post_process::EffectValue::Priority);
        return std::isfinite(value) ? static_cast<std::int32_t>(std::clamp(std::round(value), -1e6, 1e6)) : 0;
    }
    post_process::Mode mode() const { return of(post_process::EffectValue::Override) >= .5 ? post_process::Mode::Override : post_process::Mode::Blend; }

    // Nothing is given before the first step. projection: in effect space, and it lives as long as this.
    Result read(const NamedIo &io, const CoordinateBasis &basis, const double hostCameraToWorld[16], const double *projection, const double *owner)
    {
        using namespace post_process;
        for (auto index = std::size_t{}; index < whole.size(); ++index) whole[index] = kLbEffectPropertyTable[index].without;
        auto next = std::size_t{}, property = std::size_t{};
        double values[4]{};
        for (;;)
        {
            const auto status = io.postProcessProperty(next, property, values);
            if (status == Result::NodeNotFound) break;
            if (status == Result::NotReady) // nothing was evaluated yet
            {
                given = {};
                return Result::Ok;
            }
            if (status != Result::Ok) return status;
            if (!view.projection)
            {
                const auto seen = view.set(basis, hostCameraToWorld, projection, owner);
                if (seen != Result::Ok) return seen;
                blur.place = {owner[3], owner[7], owner[11]};
            }
            if (property >= kLbModuleProperties + kLbEffectProperties)
            {
                blur.values[property - kLbModuleProperties - kLbEffectProperties] = values[0];
                continue;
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
                if (item.module == Module::RadialBlur) std::copy_n(values, 3, blur.place.data());
            }
            else if (item.type == PropertyType::Color)
                for (auto lane = 0u; lane < 3; ++lane) entry.values[item.first + lane] = static_cast<float>(values[lane] * values[3]);
            else entry.values[item.first] = static_cast<float>(values[0]);
            if (item.module == Module::RadialBlur && item.type == PropertyType::Float) blur.strength = values[0];
        }
        return Result::Ok;
    }
};
} // namespace spawnable_host_post_process_detail
using namespace spawnable_host_post_process_detail;

auto SpawnableHost::postProcessModules(const double hostCameraToWorld[16], const double hostProjection[4],
    std::array<post_process::ModuleEntry, post_process::kLbModules> &out, std::size_t &count) const -> Result
{
    using namespace post_process;
    count = 0;
    if (!hostCameraToWorld || !hostProjection) return Result::InvalidArgument;
    auto projection = std::array<double, 4>{};
    if (renderProjectionFromHost(impl_->coordinateBasis, hostProjection, projection.data()) != Result::Ok)
        return Result::InvalidArgument;
    if (!impl_->gameIo || impl_->options.rehearsal) return Result::Ok;

    auto asks = Asks{};
    if (const auto status = asks.read(*impl_->gameIo, impl_->coordinateBasis, hostCameraToWorld, projection.data(), impl_->ownerMatrix.data()); status != Result::Ok)
        return status;
    auto &modules = asks.modules;
    const auto &view = asks.view;
    const auto &given = asks.given;
    const auto &places = asks.places;
    if (std::none_of(given.begin(), given.end(), [](bool value) { return value; })) return Result::Ok;

    const auto weight = asks.weight();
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
        entry.priority = asks.priority();
        entry.mode = asks.mode();
        out[count++] = entry;
    }
    return Result::Ok;
}

auto SpawnableHost::hasRadialBlurCards() const noexcept -> bool
{
    return impl_->radialBlurs;
}

void SpawnableHost::Impl::readRadialBlurs()
{
    const auto facts = std::static_pointer_cast<const RenderFacts>(plan->hostFacts());
    const auto read = [&](std::size_t scope) -> std::unique_ptr<draw::RadialBlurCards> {
        if (!facts->scopes[scope].radialBlurs) return nullptr;
        radialBlurs = true;
        auto description = std::shared_ptr<const draw::RenderDescription>{};
        // What cannot be read is left to the engine's own reading, which says why.
        return plan->render(scope, featureLevel, description, nullptr, false) == Result::Ok ? draw::RadialBlurCards::read(*description) : nullptr;
    };
    rootBlurs = read(0);
    for (auto index = std::size_t{}; index < templates.size(); ++index) templates[index]->blurs = read(1 + index);
}

auto SpawnableHost::radialBlurPoints(const double hostCameraToWorld[16], const double hostProjection[4],
    std::vector<post_process::RadialBlurPoint> &out) -> Result
{
    using namespace post_process;
    if (!hostCameraToWorld || !hostProjection) return Result::InvalidArgument;
    auto camera = RadialBlurCamera{};
    if (renderProjectionFromHost(impl_->coordinateBasis, hostProjection, camera.projection.data()) != Result::Ok) return Result::InvalidArgument;
    if (impl_->options.rehearsal) return Result::Ok;
    auto asks = Asks{};
    if (impl_->gameIo)
        if (const auto status = asks.read(*impl_->gameIo, impl_->coordinateBasis, hostCameraToWorld, camera.projection.data(), impl_->ownerMatrix.data()); status != Result::Ok)
            return status;
    if (asks.given[static_cast<std::size_t>(Module::RadialBlur)])
    {
        camera.matrix = asks.view.camera;
        auto point = RadialBlurPoint{};
        if (seeRadialBlur(asks.blur, camera, asks.weight(), asks.priority(), asks.mode(), point)) out.push_back(point);
    }
    if (!hasRadialBlurCards() || impl_->time < 0 || displayHidden()) return Result::Ok;

    // The cards: PostProcess.Weight, the falloffs and the priority of the effect count for them too. Their places are in the host's axes, so the
    // camera is too; only its unit changes.
    if (!asks.view.projection)
    {
        for (auto index = std::size_t{}; index < asks.whole.size(); ++index) asks.whole[index] = kLbEffectPropertyTable[index].without;
        if (const auto status = asks.view.set(impl_->coordinateBasis, hostCameraToWorld, camera.projection.data(), impl_->ownerMatrix.data()); status != Result::Ok)
            return status;
    }
    std::copy_n(hostCameraToWorld, 16, camera.matrix.data());
    for (auto axis = std::size_t{}; axis < 3; ++axis) camera.matrix[axis * 4 + 3] /= impl_->coordinateBasis.unitsPerMetre;
    const auto view = draw::RendererFrameView{hostCameraToWorld, hostProjection, nullptr};
    const auto add = [&](draw::RadialBlurCards &cards, const SpawnableScope &scope) {
        return cards.add(*this, scope, view, camera, asks.weight(), asks.priority(), asks.mode(), out);
    };
    if (impl_->rootBlurs)
        if (const auto status = add(*impl_->rootBlurs, {}); status != Result::Ok) return status;
    for (const auto &state : impl_->templates)
        for (const auto &instance : state->instances)
        {
            if (!state->blurs) break;
            auto scope = SpawnableScope{};
            scope.kind = SpawnableScopeKind::Instance;
            std::copy_n(state->data->containerId.data(), 16, scope.containerId);
            scope.instanceId = instance.id;
            if (const auto status = add(*state->blurs, scope); status != Result::Ok) return status;
        }
    return Result::Ok;
}
} // namespace liberafx
