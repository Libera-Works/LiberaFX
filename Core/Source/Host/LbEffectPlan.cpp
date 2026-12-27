// #394: what is read once for an effect (LbEffectPlan.h).
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "../Gpu/LbGpuPayloadDetail.h"
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbJson.h"
#include <algorithm>
#include <cstring>
#include <functional>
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
    bool preview = false;
    std::shared_ptr<const gpu_payload::detail::ProjectOperators> operators;
    std::shared_ptr<const T> value;
};

template <class T, class Read>
auto readOnce(std::mutex &mutex, std::vector<Reading<T>> &readings, std::size_t scope, std::uint32_t featureLevel, bool preview,
    std::shared_ptr<const T> &out, Read &&read) -> Result
{
    auto operators = gpu_payload::detail::projectOperators();
    const auto lock = std::lock_guard<std::mutex>(mutex);
    const auto place = std::find_if(readings.begin(), readings.end(),
        [&](const auto &item) { return item.scope == scope && item.featureLevel == featureLevel && item.preview == preview; });
    if (place != readings.end() && place->operators == operators)
    {
        out = place->value;
        return Result::Ok;
    }
    auto value = std::make_shared<T>();
    if (const auto result = read(*value); result != Result::Ok) return result;
    out = std::move(value);
    if (place != readings.end()) *place = {scope, featureLevel, preview, std::move(operators), out};
    else readings.push_back({scope, featureLevel, preview, std::move(operators), out});
    return Result::Ok;
}
} // namespace effect_plan_detail

auto SpawnableHost::Impl::readFacts(const SpawnablePackage &package,
    const std::function<std::shared_ptr<const json::Value>(std::size_t)> &tree) -> std::shared_ptr<const RenderFacts>
{
    auto facts = std::make_shared<RenderFacts>();
    facts->scopes.resize(1 + package.templates.size());
    const auto rootTree = tree(0);
    const auto none = json::Value{};
    const auto &root = rootTree ? *rootTree : none;
    const auto rootRead = rootTree != nullptr;
    const auto read = [&]() -> Result {
        if (rootRead)
            if (const auto result = readScopeFacts(root, *facts, facts->scopes[0]); result != Result::Ok) return result;
        for (auto index = std::size_t{}; index < package.templates.size(); ++index)
        {
            const auto scope = tree(1 + index);
            if (!scope) continue;
            if (const auto result = readScopeFacts(*scope, *facts, facts->scopes[1 + index]); result != Result::Ok) return result;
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

    // The render configuration of a scope is a text that three readings need, and parsing it is most of their time. It is parsed
    // once and goes when all three have had it. Under the mutex.
    enum Use : unsigned { Facts = 1, Render = 2, Gpu = 4, All = 7 };
    struct Tree final
    {
        std::shared_ptr<const json::Value> value;
        unsigned used = 0;
    };
    std::vector<Tree> trees;

    auto tree(std::size_t scope, Use use) -> std::shared_ptr<const json::Value>
    {
        if (trees.empty()) trees.resize(1 + package->templates.size());
        auto &kept = trees[scope];
        auto value = kept.value;
        if (!value)
        {
            auto read = std::make_shared<json::Value>();
            if (!effect_plan_detail::parsed(scope ? package->templates[scope - 1].renderConfiguration : package->rootRenderConfiguration, *read))
                return nullptr; // the reading itself says why
            value = std::move(read);
        }
        const auto before = kept.used;
        kept.used |= use;
        kept.value = before != All && kept.used != All ? value : nullptr;
        return value;
    }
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
    if (!impl_->hostFacts) impl_->hostFacts = SpawnableHost::Impl::readFacts(*impl_->package,
        [this](std::size_t scope) { return impl_->tree(scope, Impl::Facts); });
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
    draw::DescribeError *error, bool includePreview) const noexcept
{
    out.reset();
    if (error) *error = {};
    if (scope >= scopes()) return Result::InvalidArgument;
    const auto &text = scope ? impl_->package->templates[scope - 1].renderConfiguration : impl_->package->rootRenderConfiguration;
    try
    {
        return effect_plan_detail::readOnce(impl_->mutex, impl_->renders, scope, featureLevel, includePreview, out,
            [&](draw::RenderDescription &value) {
                if (text.empty()) return Result::Ok;
                const auto tree = impl_->tree(scope, Impl::Render);
                return draw::describeRender(text.data(), text.size(), value, includePreview, error, featureLevel, tree.get());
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
        return effect_plan_detail::readOnce(impl_->mutex, impl_->gpus, scope, featureLevel, false, out,
            [&](::liberafx::gpu_payload::ScopePayload &value) {
                const auto tree = impl_->tree(scope, Impl::Gpu);
                const auto json = ::liberafx::gpu_payload::ScopeJson{containers.data(), containers.size(), programs.data(), programs.size(),
                    render.data(), render.size(), featureLevel, tree.get()};
                return ::liberafx::gpu_payload::readGpuPayload(json, value, error);
            });
    }
    catch (...) { return Result::InsufficientWork; }
}

void EffectPlan::readAhead(std::uint32_t featureLevel, bool includePreview) const noexcept
{
    try { (void)hostFacts(); }
    catch (...) {} // the host reads them again
    auto description = std::shared_ptr<const draw::RenderDescription>{};
    auto payload = std::shared_ptr<const gpu_payload::ScopePayload>{};
    for (auto scope = std::size_t{}; scope < scopes(); ++scope)
    {
        (void)render(scope, featureLevel, description, nullptr, includePreview);
        (void)gpu(scope, featureLevel, payload);
    }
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
