// #394: what is read once for an effect (LbEffectPlan.h).
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "../Gpu/LbGpuPayloadDetail.h"
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbJson.h"
#include <algorithm>
#include <cstring>
#include <mutex>

namespace liberafx
{
namespace effect_plan_detail
{
auto parsed(const std::vector<std::uint8_t> &text, json::Value &out) -> bool
{
    return !text.empty() && json::parse(std::string_view(reinterpret_cast<const char *>(text.data()), text.size()), out);
}

// One text as it was read at one Feature Level. The operators of the project's interpreter are part of the reading (#326).
template <class T> struct Reading final
{
    std::size_t scope = 0;
    std::uint32_t featureLevel = 0;
    std::shared_ptr<const gpu_payload::detail::ProjectOperators> operators;
    std::shared_ptr<const T> value;
};

template <class T, class Read>
auto readOnce(std::mutex &mutex, std::vector<Reading<T>> &readings, std::size_t scope, std::uint32_t featureLevel,
    std::shared_ptr<const T> &out, Read &&read) -> Result
{
    auto operators = gpu_payload::detail::projectOperators();
    const auto lock = std::lock_guard<std::mutex>(mutex);
    const auto place = std::find_if(readings.begin(), readings.end(),
        [&](const auto &item) { return item.scope == scope && item.featureLevel == featureLevel; });
    if (place != readings.end() && place->operators == operators)
    {
        out = place->value;
        return Result::Ok;
    }
    auto value = std::make_shared<T>();
    if (const auto result = read(*value); result != Result::Ok) return result;
    out = std::move(value);
    if (place != readings.end()) *place = {scope, featureLevel, std::move(operators), out};
    else readings.push_back({scope, featureLevel, std::move(operators), out});
    return Result::Ok;
}
} // namespace effect_plan_detail

auto SpawnableHost::Impl::readFacts(const SpawnablePackage &package) -> std::shared_ptr<const RenderFacts>
{
    auto facts = std::make_shared<RenderFacts>();
    facts->scopes.resize(1 + package.templates.size());
    auto root = json::Value{};
    const auto rootRead = effect_plan_detail::parsed(package.rootRenderConfiguration, root);
    const auto read = [&]() -> Result {
        if (rootRead)
            if (const auto result = readScopeFacts(root, *facts, facts->scopes[0]); result != Result::Ok) return result;
        for (auto index = std::size_t{}; index < package.templates.size(); ++index)
        {
            auto scope = json::Value{};
            if (!effect_plan_detail::parsed(package.templates[index].renderConfiguration, scope)) continue;
            if (const auto result = readScopeFacts(scope, *facts, facts->scopes[1 + index]); result != Result::Ok) return result;
        }
        if (!rootRead || !root.isObject()) return Result::Ok;
        // #146: the project's default tier, applied until the game provides one.
        if (root.has("defaultQualityTier"))
        {
            const auto tier = root["defaultQualityTier"].integer(-1);
            if (tier < 0 || tier > static_cast<std::int64_t>(HostQualityTier::Cinematic)) return Result::InvalidBinary;
            facts->defaultTier = static_cast<HostQualityTier>(tier);
        }
        // #391: the Feature Level of each renderer of the package's engine.
        if (const auto result = readRendererLevels(root, facts->rendererLevels); result != Result::Ok) return result;
        // #231: the rows set to Stop.
        if (const auto result = readQualityStops(root, package, facts->qualityStops); result != Result::Ok) return result;
        // #233: the effect's budget group, priority and When over budget.
        if (const auto result = readBudget(root, facts->budget); result != Result::Ok) return result;
        // #289: the effect's game tags (the team's rules; never the effect tags of World Fields).
        return readGameTags(root, facts->gameTags);
    };
    facts->result = read();
    return facts;
}

auto SpawnableHost::Impl::useFacts(const RenderFacts &facts) -> Result
{
    if (facts.result != Result::Ok) return facts.result;
    // A copy of a vector does not take over the room that a frame counts on (#437: a frame of the effect allocates nothing).
    const auto births = [this](const ScopeFacts &scope, std::vector<GpuBirthSystem> &out) {
        out = scope.births;
        for (auto &system : out) system.found.indices.reserve(system.rates.size());
        spreadsGpuBirths = spreadsGpuBirths || !out.empty();
    };
    rootDraws = facts.scopes[0].draws;
    births(facts.scopes[0], rootGpuBirths);
    for (auto index = std::size_t{}; index < templates.size(); ++index)
    {
        templates[index]->draws = facts.scopes[1 + index].draws;
        births(facts.scopes[1 + index], templates[index]->gpuBirths);
    }
    ownerDrawRows = facts.ownerDrawRows;
    rootGpuBirthTracks.reserve(rootGpuBirths.size());
    gpuBirthRows.reserve(rootGpuBirths.size() *
        (packageData.fixedStepRate ? std::max(1u, static_cast<unsigned>(packageData.fixedStepMaxSteps)) : 1u));
    for (const auto &port : packageData.gameIoPorts)
        rootDraws = rootDraws || post_process::propertyIndex(port.name.c_str()) >= 0;
    if (facts.defaultTier)
    {
        packageDefaultTier = facts.defaultTier;
        // Instances created before the game sets a tier start at it (they take quality).
        quality = HostQualitySnapshot{HostQualityAvailability::Known, *packageDefaultTier, HostQualitySource::PlatformPolicy, 0};
    }
    rendererLevels = facts.rendererLevels;
    budgetSettings = facts.budget;
    packageGameTags = gameTags = facts.gameTags;
    qualityStops = facts.qualityStops;
    return qualityStops.empty() ? Result::Ok : configureStops();
}

namespace host
{
struct EffectPlan::Impl final
{
    std::shared_ptr<const SpawnablePackage> package;
    mutable std::mutex mutex;
    std::shared_ptr<const void> hostFacts;
    std::vector<effect_plan_detail::Reading<draw::RenderDescription>> renders;
    std::vector<effect_plan_detail::Reading<gpu_payload::ScopePayload>> gpus;
};

EffectPlan::EffectPlan(SpawnablePackage package) : EffectPlan(std::make_shared<const SpawnablePackage>(std::move(package))) {}
EffectPlan::EffectPlan(std::shared_ptr<const SpawnablePackage> package) : impl_(std::make_unique<Impl>())
{
    impl_->package = std::move(package);
}
EffectPlan::~EffectPlan() = default;
const SpawnablePackage &EffectPlan::package() const noexcept { return *impl_->package; }
const std::shared_ptr<const SpawnablePackage> &EffectPlan::sharedPackage() const noexcept { return impl_->package; }
std::size_t EffectPlan::scopes() const noexcept { return 1 + impl_->package->templates.size(); }

std::shared_ptr<const void> EffectPlan::hostFacts() const
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (!impl_->hostFacts) impl_->hostFacts = SpawnableHost::Impl::readFacts(*impl_->package);
    return impl_->hostFacts;
}

std::uint8_t EffectPlan::featureLevel(std::string_view renderer) const
{
    const auto facts = std::static_pointer_cast<const SpawnableHost::Impl::RenderFacts>(hostFacts());
    return renderer.empty() || facts->rendererLevels.empty() ? std::uint8_t{} : featureLevelOf(*impl_->package, renderer);
}

std::vector<std::array<std::uint8_t, 16>> EffectPlan::systemsOff(std::string_view kind, std::uint8_t featureLevel) const
{
    const auto facts = std::static_pointer_cast<const SpawnableHost::Impl::RenderFacts>(hostFacts());
    if (featureLevel == 0 || facts->qualityStops.empty()) return {};
    return systemsOffAt(*impl_->package, kind, featureLevel);
}

Result EffectPlan::render(std::size_t scope, std::uint32_t featureLevel, std::shared_ptr<const draw::RenderDescription> &out,
    draw::DescribeError *error) const noexcept
{
    out.reset();
    if (error) *error = {};
    if (scope >= scopes()) return Result::InvalidArgument;
    const auto &text = scope ? impl_->package->templates[scope - 1].renderConfiguration : impl_->package->rootRenderConfiguration;
    try
    {
        return effect_plan_detail::readOnce(impl_->mutex, impl_->renders, scope, featureLevel, out,
            [&](draw::RenderDescription &value) {
                return text.empty() ? Result::Ok : draw::describeRender(text.data(), text.size(), value, true, error, featureLevel);
            });
    }
    catch (...) { return Result::InsufficientWork; }
}

Result EffectPlan::gpu(std::size_t scope, std::uint32_t featureLevel, std::shared_ptr<const gpu_payload::ScopePayload> &out,
    draw::DescribeError *error) const noexcept
{
    out.reset();
    if (error) *error = {};
    if (scope >= scopes()) return Result::InvalidArgument;
    const auto &package = *impl_->package;
    const auto &containers = scope ? package.templates[scope - 1].gpuContainersJson : package.rootGpuContainersJson;
    const auto &programs = scope ? package.templates[scope - 1].gpuProgramsJson : package.rootGpuProgramsJson;
    const auto &render = scope ? package.templates[scope - 1].renderConfiguration : package.rootRenderConfiguration;
    try
    {
        return effect_plan_detail::readOnce(impl_->mutex, impl_->gpus, scope, featureLevel, out,
            [&](::liberafx::gpu_payload::ScopePayload &value) {
                const auto json = ::liberafx::gpu_payload::ScopeJson{containers.data(), containers.size(), programs.data(), programs.size(),
                    render.data(), render.size(), featureLevel};
                return ::liberafx::gpu_payload::readGpuPayload(json, value, error);
            });
    }
    catch (...) { return Result::InsufficientWork; }
}

struct EffectPlans::Impl final
{
    struct Entry final
    {
        std::vector<std::uint8_t> bytes;
        std::weak_ptr<const EffectPlan> plan;
        const EffectPlan *key = nullptr;
    };
    std::mutex mutex;
    std::vector<Entry> entries;

    // Under the mutex.
    auto find(const std::uint8_t *bytes, std::size_t count) const -> std::shared_ptr<const EffectPlan>
    {
        for (const auto &entry : entries)
            if (entry.bytes.size() == count && std::memcmp(entry.bytes.data(), bytes, count) == 0)
                if (auto plan = entry.plan.lock()) return plan;
        return nullptr;
    }

    void leave(const EffectPlan *key) noexcept
    {
        const auto lock = std::lock_guard<std::mutex>(mutex);
        entries.erase(std::remove_if(entries.begin(), entries.end(), [key](const auto &entry) { return entry.key == key; }), entries.end());
    }
};

EffectPlans::EffectPlans() : impl_(std::make_shared<Impl>()) {}
EffectPlans::~EffectPlans() = default;

Result EffectPlans::get(const std::uint8_t *bytes, std::size_t count, std::shared_ptr<const EffectPlan> &out) noexcept
{
    out.reset();
    if (!bytes || count == 0) return Result::InvalidArgument;
    try
    {
        {
            const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
            out = impl_->find(bytes, count);
        }
        if (out) return Result::Ok;
        auto package = SpawnablePackage{};
        if (const auto result = loadSpawnablePackage(bytes, count, package); result != Result::Ok) return result;
        auto entry = Impl::Entry{std::vector<std::uint8_t>(bytes, bytes + count), {}, nullptr};
        auto plan = std::shared_ptr<const EffectPlan>(new EffectPlan(std::move(package)),
            [home = std::weak_ptr<Impl>(impl_)](const EffectPlan *value) {
                if (const auto plans = home.lock()) plans->leave(value);
                delete value;
            });
        const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
        out = impl_->find(bytes, count); // another thread was first
        if (out) return Result::Ok;      // the lock goes before plan, which then takes it
        entry.plan = plan;
        entry.key = plan.get();
        impl_->entries.push_back(std::move(entry));
        out = std::move(plan);
        return Result::Ok;
    }
    catch (...) { out.reset(); return Result::InsufficientWork; }
}

std::size_t EffectPlans::size() const noexcept
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->entries.size();
}

EffectPlans &processEffectPlans()
{
    static auto plans = EffectPlans{};
    return plans;
}
} // namespace host
} // namespace liberafx
