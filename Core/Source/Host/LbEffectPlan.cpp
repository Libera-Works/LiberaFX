// #394: what is read once for an effect (LbEffectPlan.h).
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include "../Gpu/LbGpuPayloadDetail.h"
#include "../Package/LbPackageLibraries.h"
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"
#include "liberafx/engine/Vm/LbExecutionDebugProtocol.h"
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>

namespace liberafx
{
namespace effect_plan_detail
{
// One block as it was read at one Feature Level. The operators of the project's interpreter are part of the reading (#326).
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
    const std::function<const blocks::Block *(std::size_t)> &opened) -> std::shared_ptr<const RenderFacts>
{
    auto facts = std::make_shared<RenderFacts>();
    facts->scopes.resize(1 + package.templates.size());
    const auto read = [&]() -> Result {
        for (auto index = std::size_t{}; index < facts->scopes.size(); ++index)
            if (const auto *block = opened(index))
                if (const auto result = readScopeFacts(*block, *facts, facts->scopes[index]); result != Result::Ok) return result;
        const auto *block = opened(0);
        if (!block) return Result::Ok; // the render configuration's own readers report it
        const auto &root = block->table<blocks::DrawScopeRecord>()[0];
        // #146: the project's default tier, applied until the game provides one.
        if (root.defaultQualityTier != -1)
        {
            if (root.defaultQualityTier < 0 || root.defaultQualityTier > static_cast<std::int32_t>(HostQualityTier::Cinematic)) return Result::InvalidBinary;
            facts->defaultTier = static_cast<HostQualityTier>(root.defaultQualityTier);
        }
        // #391: the Feature Level of each renderer of the package's engine.
        if (const auto result = readRendererLevels(*block, facts->rendererLevels); result != Result::Ok) return result;
        // #231: the rows set to Stop.
        if (const auto result = readQualityStops(*block, package, facts->qualityStops); result != Result::Ok) return result;
        // #233: the effect's budget group, priority and When over budget.
        if (const auto result = readBudget(*block, facts->budget); result != Result::Ok) return result;
        // #289: the effect's game tags (the team's rules; never the effect tags of World Fields).
        return readGameTags(*block, facts->gameTags);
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
    if (packageData.fixedStepRate != 0 || packageData.warmupTime > 0)
        for (const auto &scope : facts.scopes)
            fixedStepWatches.insert(fixedStepWatches.end(), scope.gpuInputs.begin(), scope.gpuInputs.end());
    if (packageData.warmupTime > 0) readWarmupWork();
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
    std::weak_ptr<PreparedPools> pools;
    using LibraryKeys = std::vector<std::array<std::uint8_t, 16>>;
    std::vector<std::pair<LibraryKeys, std::weak_ptr<const EffectPlan>>> bound; // EffectPlans::bind
    mutable std::mutex mutex;
    std::shared_ptr<const void> hostFacts;
    std::once_flag portsRead;
    std::vector<PackageGameIoPort> ports;
    std::vector<effect_plan_detail::Reading<draw::RenderDescription>> renders;
    std::vector<effect_plan_detail::Reading<gpu_payload::ScopePayload>> gpus;
    struct Particles final
    {
        std::size_t scope = 0;
        bool batching = true;
        std::vector<CustomNodeDescriptor> registry;
        std::shared_ptr<const CpuParticleProgram> value;
    };
    std::vector<Particles> particles; // one of a scope, with its last registry

    // The render configuration of each scope, which three readings need: checked once. Under the mutex.
    std::vector<std::unique_ptr<blocks::Block>> draws;

    auto renderConfiguration(std::size_t scope) const -> const std::vector<std::uint8_t> &
    {
        return scope ? package->templates[scope - 1].renderConfiguration : package->rootRenderConfiguration;
    }
    // Null: there is none, or it is damaged; the reading itself says why.
    auto opened(std::size_t scope) -> const blocks::Block *
    {
        if (draws.empty()) draws.resize(1 + package->templates.size());
        const auto &bytes = renderConfiguration(scope);
        if (!draws[scope] && !bytes.empty())
        {
            auto block = std::make_unique<blocks::Block>();
            auto message = std::string{};
            if (block->open(blocks::kLbDrawBlock, bytes.data(), bytes.size(), message) != blocks::BlockFault::None) return nullptr;
            draws[scope] = std::move(block);
        }
        return draws[scope].get();
    }

    // #647: the Draw Stack is one list (docs/design/sort-order.md §1), while the package counts each scope's places from 0, so that Effect
    // nodes of one file share their body. So every scope begins after the places of those before it. Scopes with one body are as
    // instances of one group: they have the same places, and their draws may still be one. Under the mutex.
    std::vector<std::uint32_t> firstPlaces;

    auto firstPlace(std::size_t scope) -> std::uint32_t
    {
        if (!firstPlaces.empty() || package->templates.empty()) return firstPlaces.empty() ? 0 : firstPlaces[scope];
        auto next = placesOf(opened(0), package->rootGpuBlock);
        auto places = std::vector<std::uint32_t>{0};
        for (auto index = std::size_t{}; index < package->templates.size(); ++index)
        {
            const auto &own = package->templates[index];
            const auto same = std::find_if(package->templates.begin(), package->templates.begin() + static_cast<std::ptrdiff_t>(index),
                [&](const auto &other) { return other.renderConfiguration == own.renderConfiguration && other.gpuBlock == own.gpuBlock; });
            const auto before = static_cast<std::size_t>(same - package->templates.begin());
            places.push_back(before < index ? places[1 + before] : next);
            if (before == index) next = std::min(next + placesOf(opened(1 + index), own.gpuBlock), draw::kLbMaxOrder);
        }
        firstPlaces = std::move(places);
        return firstPlaces[scope];
    }

    static auto placesOf(const blocks::Block *render, const std::vector<std::uint8_t> &gpuBytes) -> std::uint32_t
    {
        auto places = std::uint32_t{};
        const auto count = [&places](const auto &targets) {
            for (const auto &target : targets) places = std::max(places, std::min(target.order, draw::kLbMaxOrder) + 1);
        };
        if (render) count(render->table<blocks::DrawTargetRecord>());
        auto gpu = blocks::Block{};
        auto message = std::string{};
        if (!gpuBytes.empty() && gpu.open(blocks::kLbGpuBlock, gpuBytes.data(), gpuBytes.size(), message) == blocks::BlockFault::None)
            count(gpu.table<blocks::GpuTargetRecord>());
        return places;
    }

    void place(std::size_t scope, draw::Target &target)
    {
        target.order = std::min(target.order + firstPlace(scope), draw::kLbMaxOrder);
    }
};

EffectPlan::EffectPlan(SpawnablePackage package) : EffectPlan(std::make_shared<const SpawnablePackage>(std::move(package))) {}
EffectPlan::EffectPlan(std::shared_ptr<const SpawnablePackage> package) : impl_(std::make_unique<Impl>())
{
    impl_->package = std::move(package);
}
EffectPlan::~EffectPlan() = default;

Result EffectPlan::particles(std::size_t scope, const CustomNodeDescriptor *registry, std::size_t registryCount, bool batching,
    std::shared_ptr<const CpuParticleProgram> &out) const noexcept
{
    out.reset();
    if (scope >= scopes() || (!registry && registryCount != 0)) return Result::InvalidArgument;
    try
    {
        const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
        const auto place = std::find_if(impl_->particles.begin(), impl_->particles.end(),
            [&](const auto &item) { return item.scope == scope && item.batching == batching; });
        if (place != impl_->particles.end() && std::equal(place->registry.begin(), place->registry.end(), registry, registry + registryCount, sameCustomNodeDescriptor))
        {
            out = place->value;
            return Result::Ok;
        }
        const auto &bytes = scope ? impl_->package->templates[scope - 1].cpuPrograms : impl_->package->cpuPrograms;
        auto made = Impl::Particles{scope, batching, {registry, registry + registryCount}, {}};
        if (const auto result = CpuParticleProgram::load(bytes.data(), bytes.size(), registry, registryCount, batching, made.value); result != Result::Ok)
            return result;
        out = made.value;
        if (place != impl_->particles.end()) *place = std::move(made);
        else impl_->particles.push_back(std::move(made));
        return Result::Ok;
    }
    catch (const std::bad_alloc &)
    {
        out.reset();
        return Result::InsufficientWork;
    }
}
const SpawnablePackage &EffectPlan::package() const noexcept { return *impl_->package; }
const std::shared_ptr<const SpawnablePackage> &EffectPlan::sharedPackage() const noexcept { return impl_->package; }
std::size_t EffectPlan::scopes() const noexcept { return 1 + impl_->package->templates.size(); }

std::shared_ptr<const void> EffectPlan::hostFacts() const
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (!impl_->hostFacts) impl_->hostFacts = SpawnableHost::Impl::readFacts(*impl_->package,
        [this](std::size_t scope) { return impl_->opened(scope); });
    return impl_->hostFacts;
}

const std::vector<PackageGameIoPort> &EffectPlan::gameIoPorts() const noexcept
{
    try
    {
        std::call_once(impl_->portsRead, [this] {
            if (readPackageGameIo(*impl_->package, impl_->ports) != Result::Ok) impl_->ports.clear();
        });
    }
    catch (...) {} // no memory: the next call tries again
    return impl_->ports;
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
    const auto &bytes = impl_->renderConfiguration(scope);
    try
    {
        return effect_plan_detail::readOnce(impl_->mutex, impl_->renders, scope, featureLevel, includePreview, out,
            [&](draw::RenderDescription &value) {
                if (bytes.empty()) return Result::Ok;
                const auto result = draw::describeRender(bytes.data(), bytes.size(), value, includePreview, error, featureLevel, impl_->opened(scope));
                for (auto &item : value.draws) impl_->place(scope, item.target);
                return result;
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
    const auto &block = scope ? package.templates[scope - 1].gpuBlock : package.rootGpuBlock;
    const auto &render = impl_->renderConfiguration(scope);
    try
    {
        return effect_plan_detail::readOnce(impl_->mutex, impl_->gpus, scope, featureLevel, false, out,
            [&](::liberafx::gpu_payload::ScopePayload &value) {
                const auto source = ::liberafx::gpu_payload::ScopeSource{block.data(), block.size(), render.data(), render.size(), featureLevel, impl_->opened(scope)};
                const auto result = ::liberafx::gpu_payload::readGpuPayload(source, value, error);
                for (auto &program : value.programs)
                {
                    for (auto &renderer : program.renderers) impl_->place(scope, renderer.target);
                    for (auto &topology : program.topologyDraws) impl_->place(scope, topology.target);
                }
                value.package = impl_->package;
                value.scope = scope;
                return result;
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

void EffectPlan::readParticlesAhead(const CustomNodeDescriptor *registry, std::size_t registryCount) const noexcept
{
    auto program = std::shared_ptr<const CpuParticleProgram>{};
    for (auto scope = std::size_t{}; scope < scopes(); ++scope)
        if (const auto &bytes = scope ? impl_->package->templates[scope - 1].cpuPrograms : impl_->package->cpuPrograms; !bytes.empty())
            (void)particles(scope, registry, registryCount, true, program);
}

std::shared_ptr<PreparedPools> PreparedPools::of(const std::shared_ptr<const EffectPlan> &plan) noexcept
{
    if (!plan) return nullptr;
    try
    {
        const auto lock = std::lock_guard<std::mutex>(plan->impl_->mutex);
        auto pools = plan->impl_->pools.lock();
        if (!pools) plan->impl_->pools = pools = std::shared_ptr<PreparedPools>(new PreparedPools(plan));
        return pools;
    }
    catch (...) { return nullptr; }
}

struct EffectPlans::Impl final
{
    struct Entry final
    {
        std::vector<std::uint8_t> bytes;
        std::weak_ptr<const EffectPlan> plan;
        const EffectPlan *key = nullptr; // null: a thread is loading it
    };
    std::mutex mutex;
    std::condition_variable loaded; // one that was being loaded is there, or was refused
    std::vector<Entry> entries;

    // Under the mutex.
    auto find(const std::uint8_t *bytes, std::size_t count) const -> std::shared_ptr<const EffectPlan>
    {
        for (const auto &entry : entries)
            if (entry.bytes.size() == count && std::memcmp(entry.bytes.data(), bytes, count) == 0)
                if (auto plan = entry.plan.lock()) return plan;
        return nullptr;
    }

    // Under the mutex. The bytes of an entry stay where they are when the list grows.
    auto loading(const std::uint8_t *bytes, std::size_t count) const -> bool
    {
        return std::any_of(entries.begin(), entries.end(), [&](const auto &entry) {
            return !entry.key && entry.bytes.size() == count && std::memcmp(entry.bytes.data(), bytes, count) == 0;
        });
    }

    // Of the one that this thread loads: ends it, with the plan or without.
    void end(const std::uint8_t *own, const std::shared_ptr<const EffectPlan> &plan) noexcept
    {
        {
            const auto lock = std::lock_guard<std::mutex>(mutex);
            const auto place = std::find_if(entries.begin(), entries.end(), [own](const auto &entry) { return entry.bytes.data() == own; });
            if (!plan) entries.erase(place);
            else
            {
                place->plan = plan;
                place->key = plan.get();
            }
        }
        loaded.notify_all();
    }

    static auto get(const std::shared_ptr<Impl> &impl, std::vector<std::uint8_t> bytes, bool imported,
        std::shared_ptr<const EffectPlan> &out, const PackageReading &reading) noexcept -> Result;
    static auto get(const std::shared_ptr<Impl> &impl, const std::uint8_t *bytes, std::size_t count, bool imported,
        std::shared_ptr<const EffectPlan> &out, const PackageReading &reading) noexcept -> Result;

    // What readAtLoad gives out, and the work of it. The work knows it weakly: without an owner there is nothing to read for.
    struct AtLoad final
    {
        std::mutex mutex;
        std::shared_ptr<const EffectPlan> plan;
    };
    struct Work final
    {
        std::weak_ptr<Impl> plans;
        std::weak_ptr<AtLoad> owner;
        std::vector<std::uint8_t> bytes;
        std::string name, renderer;
        std::vector<CustomNodeDescriptor> registry;
        bool imported, pictures, preview;

        void run() noexcept
        {
            const auto home = plans.lock();
            const auto held = owner.lock();
            if (!home || !held) return;
            // What Core makes once in a process, also when this effect does not need it: another may come without a load (docs/design/thread-provider.md §8a).
            auto nodes = std::size_t{};
            (void)builtinNodes(nodes);
            (void)gpu_payload::builtInOperatorTable();
            auto plan = std::shared_ptr<const EffectPlan>{};
            if (get(home, std::move(bytes), imported, plan, {name}) != Result::Ok) return;
            {
                const auto lock = std::lock_guard<std::mutex>(held->mutex);
                held->plan = plan;
            }
            if (!plan->package().softLibraries.empty()) return;
            (void)plan->gameIoPorts();
            plan->readParticlesAhead(registry.data(), registry.size());
            try
            {
                if (pictures) plan->readAhead(plan->featureLevel(renderer), preview);
            }
            catch (...) {} // no memory: the start reads them
        }
    };

    void leave(const EffectPlan *key) noexcept
    {
        const auto lock = std::lock_guard<std::mutex>(mutex);
        entries.erase(std::remove_if(entries.begin(), entries.end(), [key](const auto &entry) { return entry.key == key; }), entries.end());
    }
};

EffectPlans::EffectPlans() : impl_(std::make_shared<Impl>()) {}
EffectPlans::~EffectPlans() = default;

Result EffectPlans::get(const std::uint8_t *bytes, std::size_t count, std::shared_ptr<const EffectPlan> &out, const PackageReading &reading) noexcept
{
    return Impl::get(impl_, bytes, count, false, out, reading);
}

Result EffectPlans::getImported(const std::uint8_t *bytes, std::size_t count, std::shared_ptr<const EffectPlan> &out, const PackageReading &reading) noexcept
{
    return Impl::get(impl_, bytes, count, true, out, reading);
}

Result EffectPlans::Impl::get(const std::shared_ptr<Impl> &impl, const std::uint8_t *bytes, std::size_t count, bool imported,
    std::shared_ptr<const EffectPlan> &out, const PackageReading &reading) noexcept
{
    out.reset();
    if (!bytes || count == 0) return Result::InvalidArgument;
    try
    {
        {
            const auto lock = std::lock_guard<std::mutex>(impl->mutex);
            out = impl->find(bytes, count); // without a copy of the bytes: nearly every start ends here
        }
        return out ? Result::Ok : get(impl, std::vector<std::uint8_t>(bytes, bytes + count), imported, out, reading);
    }
    catch (...) { return Result::InsufficientWork; }
}

Result EffectPlans::Impl::get(const std::shared_ptr<Impl> &impl, std::vector<std::uint8_t> bytes, bool imported,
    std::shared_ptr<const EffectPlan> &out, const PackageReading &reading) noexcept
{
    const auto *own = bytes.data();
    const auto count = bytes.size();
    out.reset();
    try
    {
        auto lock = std::unique_lock<std::mutex>(impl->mutex);
        while (!(out = impl->find(own, count)) && impl->loading(own, count)) impl->loaded.wait(lock);
        if (out) return Result::Ok;
        impl->entries.push_back(Entry{std::move(bytes), {}, nullptr}); // the same address
    }
    catch (...) { return Result::InsufficientWork; }
    auto plan = std::shared_ptr<const EffectPlan>{};
    auto result = Result::InsufficientWork;
    try
    {
        auto package = SpawnablePackage{};
        result = imported ? loadImportedPackage(own, count, package, reading) : loadSpawnablePackage(own, count, package, reading);
        if (result == Result::Ok)
            plan = std::shared_ptr<const EffectPlan>(new EffectPlan(std::move(package)), [home = std::weak_ptr<Impl>(impl)](const EffectPlan *value) {
                if (const auto plans = home.lock()) plans->leave(value);
                delete value;
            });
    }
    catch (...) { result = Result::InsufficientWork; }
    impl->end(own, plan);
    out = std::move(plan);
    return result;
}

std::shared_ptr<const void> EffectPlans::readAtLoad(const std::uint8_t *bytes, std::size_t count, const PlanAtLoad &settings, const Threads &threads) noexcept
{
    if (!bytes || count == 0 || (!settings.registry && settings.registryCount != 0)) return nullptr;
    try
    {
        auto owner = std::make_shared<Impl::AtLoad>();
        auto work = std::unique_ptr<Impl::Work>(new Impl::Work{impl_, owner, {bytes, bytes + count}, std::string(settings.name), std::string(settings.renderer),
            {settings.registry, settings.registry + settings.registryCount}, settings.imported, settings.pictures, settings.preview});
        const auto run = [](void *context, std::uint32_t) noexcept { std::unique_ptr<Impl::Work>(static_cast<Impl::Work *>(context))->run(); };
        auto *given = work.release();
        if (!runInBackground(threads, run, given)) run(given, 0);
        return owner;
    }
    catch (...) { return nullptr; }
}

Result EffectPlans::bind(const std::shared_ptr<const EffectPlan> &own, const BoundLibrary *libraries, std::size_t count,
    std::shared_ptr<const EffectPlan> &out, std::size_t *slot) noexcept
{
    out.reset();
    if (slot) *slot = 0;
    if (!own || (!libraries && count != 0)) return Result::InvalidArgument;
    const auto &slots = own->package().softLibraries;
    if (count != slots.size()) return Result::InvalidArgument;
    if (count == 0)
    {
        out = own;
        return Result::Ok;
    }
    try
    {
        auto from = EffectPlan::Impl::LibraryKeys{};
        auto to = EffectPlan::Impl::LibraryKeys{};
        for (auto index = std::size_t{}; index < count; ++index)
        {
            if (slot) *slot = index;
            const auto &library = libraries[index];
            auto head = package_libraries::Container{};
            if (library.bytes && (!package_libraries::readContainerHead(library.bytes, library.size, head) ||
                package_libraries::compatibility(slots[index], head) != package_libraries::Fit::Ok)) return Result::InvalidArgument;
            if (library.bytes && !package_libraries::find(library.key)) return Result::NotReady;
            from.push_back(slots[index].key);
            to.push_back(library.bytes ? library.key : package_libraries::emptyKey(static_cast<std::uint32_t>(index)));
        }
        {
            const auto lock = std::lock_guard<std::mutex>(own->impl_->mutex);
            for (const auto &[keys, plan] : own->impl_->bound)
                if (keys == to && (out = plan.lock())) return Result::Ok;
        }
        const auto package = bytes(*own);
        if (package.empty()) return Result::InvalidArgument;
        // Nothing but the keys of the slots is another, so the hashes of the other libraries are as good as they were.
        if (const auto result = Impl::get(impl_, package_libraries::withKeys(package.data(), package.size(), from, to), true, out, {}); result != Result::Ok)
            return result == Result::InsufficientWork ? result : Result::InvalidArgument;
        const auto lock = std::lock_guard<std::mutex>(own->impl_->mutex);
        auto &bound = own->impl_->bound;
        bound.erase(std::remove_if(bound.begin(), bound.end(), [](const auto &item) { return item.second.expired(); }), bound.end());
        bound.emplace_back(std::move(to), out);
        return Result::Ok;
    }
    catch (...)
    {
        out.reset();
        return Result::InsufficientWork;
    }
}

std::vector<std::uint8_t> EffectPlans::bytes(const EffectPlan &plan) const
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    for (const auto &entry : impl_->entries)
        if (entry.key == &plan) return entry.bytes;
    return {};
}

std::size_t EffectPlans::size() const noexcept
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return static_cast<std::size_t>(std::count_if(impl_->entries.begin(), impl_->entries.end(), [](const auto &entry) { return entry.key != nullptr; }));
}

std::uint64_t EffectPlans::programIdentity(const EffectPlan &plan) const noexcept
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    for (const auto &entry : impl_->entries)
        if (entry.key == &plan) return ExecutionDebugProtocol::programIdentity(entry.bytes.data(), entry.bytes.size());
    return 0;
}

EffectPlans &processEffectPlans()
{
    static auto plans = EffectPlans{};
    return plans;
}
} // namespace host
} // namespace liberafx
