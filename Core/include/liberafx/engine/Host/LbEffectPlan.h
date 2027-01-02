#pragma once

#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Host/LbThreads.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

// #394 (docs/design/thread-provider.md): what is read once for an effect, however often it starts.
//
// A start reads the package, its render configurations and its GPU programs. For a large effect that is most of the
// time of a start, and each start read the same ones again. An EffectPlan is a loaded package with
// what was read from it; nothing of it changes, and every host and every engine component of the effect shares it.
namespace liberafx { class SpawnableHost; class CpuParticleProgram; struct CustomNodeDescriptor; struct BoundLibrary; }

namespace liberafx::host
{
class PreparedPools;
class LIBERA_RUNTIME_CORE_API EffectPlan final
{
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class ::liberafx::SpawnableHost;
    friend class PreparedPools; // knows them weakly
    friend class EffectPlans;   // the plans with its libraries, weakly
    std::shared_ptr<const void> hostFacts() const; // SpawnableHost's own part

public:
    explicit EffectPlan(SpawnablePackage package);
    explicit EffectPlan(std::shared_ptr<const SpawnablePackage> package);
    ~EffectPlan();
    EffectPlan(const EffectPlan &) = delete;
    EffectPlan &operator=(const EffectPlan &) = delete;

    const SpawnablePackage &package() const noexcept;
    const std::shared_ptr<const SpawnablePackage> &sharedPackage() const noexcept;
    // The scopes of the package: 0 is the effect itself, 1 + i is templates[i].
    std::size_t scopes() const noexcept;
    // featureLevelOf and systemsOffAt of the package.
    std::uint8_t featureLevel(std::string_view renderer) const;
    std::vector<std::array<std::uint8_t, 16>> systemsOff(std::string_view kind, std::uint8_t featureLevel) const;
    // readPackageGameIo of the package, read at the first call; empty when it cannot be read: a start says why.
    const std::vector<PackageGameIoPort> &gameIoPorts() const noexcept;
    // describeRender of a scope's render configuration (with or without its preview draws) and readGpuPayload of a scope at a Feature
    // Level. Read at the first call, the same object after it; any thread. A scope without the block gives an empty
    // description. A failure is not kept: out is null and error (when given) says why.
    Result render(std::size_t scope, std::uint32_t featureLevel, std::shared_ptr<const draw::RenderDescription> &out,
                  draw::DescribeError *error = nullptr, bool includePreview = true) const noexcept;
    Result gpu(std::size_t scope, std::uint32_t featureLevel, std::shared_ptr<const gpu_payload::ScopePayload> &out,
               draw::DescribeError *error = nullptr) const noexcept;
    // The CPU particles of a scope (CpuParticleProgram::load) with the project's nodes; for another registry they are loaded anew.
    Result particles(std::size_t scope, const CustomNodeDescriptor *registry, std::size_t registryCount, bool batching,
                     std::shared_ptr<const CpuParticleProgram> &out) const noexcept;
    // Reads all of it for every scope now, while a game loads, so that the first start finds them. What cannot be read is left to the
    // start, which says why.
    void readAhead(std::uint32_t featureLevel, bool includePreview) const noexcept;
    // The same for the CPU particles: a prepared host has asked for them already, a plain one asks at its start.
    void readParticlesAhead(const CustomNodeDescriptor *registry, std::size_t registryCount) const noexcept;
};

// What the first start of an effect will ask for (EffectPlans::readAtLoad).
struct PlanAtLoad final
{
    std::string_view name{};       // of the effect
    bool imported = false;         // the engine's import has checked the bytes (getImported)
    bool pictures = true;          // false: this run draws nothing
    bool preview = true;           // the draws with those of the editor's preview, as the engine's start asks for them
    std::string_view renderer{};   // in use, for the Feature Level; empty: level 0
    const CustomNodeDescriptor *registry = nullptr; // the project's nodes
    std::size_t registryCount = 0;
};

// Finds the plan of an effect that somebody uses, by the bytes of its package: a package that changed has other bytes and so
// another plan. It owns none of them: a plan goes at once with its last user. The engine's asset of an effect should hold the
// plan it was played with, so that an effect that plays now and then is read once. Any thread.
class LIBERA_RUNTIME_CORE_API EffectPlans final
{
    struct Impl;
    std::shared_ptr<Impl> impl_; // the plans know it weakly, to leave it when they go

public:
    EffectPlans();
    ~EffectPlans();
    EffectPlans(const EffectPlans &) = delete;
    EffectPlans &operator=(const EffectPlans &) = delete;
    // The plan of these bytes; loads the package when nobody uses one. The result of loadSpawnablePackage. Packages load side by
    // side; a thread that asks for one that another is loading waits for it.
    Result get(const std::uint8_t *bytes, std::size_t count, std::shared_ptr<const EffectPlan> &out, const PackageReading &reading = {}) noexcept;
    // The same with loadImportedPackage: only for an engine's asset whose import has checked these bytes. get finds its plan, too: the same bytes are
    // as good from there.
    Result getImported(const std::uint8_t *bytes, std::size_t count, std::shared_ptr<const EffectPlan> &out, const PackageReading &reading = {}) noexcept;
    // #589: an engine calls this when it loads the asset of an effect, so that no start reads it. A thread of the game reads the plan and what a
    // start asks of it; without one that takes the work, it is done now. Keep the result with the asset: it holds the plan, and the effect
    // needs no other call. Let it go with the asset or when its bytes change, at any time: nobody waits, and a reading that has not begun is
    // left out. A start that comes before the reading has ended waits for the rest of it. What cannot be read is left to the start,
    // which says why. An effect with soft libraries has its package read only: what it plays is known when they are bound. Any thread; the
    // bytes and what settings points to are copied. Null: no memory.
    std::shared_ptr<const void> readAtLoad(const std::uint8_t *bytes, std::size_t count, const PlanAtLoad &settings, const Threads &threads) noexcept;
    // What an effect with soft libraries plays: own, a plan of these, with libraries[i] in slot i (docs/design/shared-libraries.md §5.3). The same
    // libraries give the plan that somebody still holds, without reading or hashing anything. Hold own beside it. An effect without slots is own.
    // InvalidArgument: a library does not fit its slot, or count is not that of the slots. NotReady: a library is not registered. slot (when
    // given) is the one at fault; libraryFits says why.
    Result bind(const std::shared_ptr<const EffectPlan> &own, const BoundLibrary *libraries, std::size_t count, std::shared_ptr<const EffectPlan> &out,
                std::size_t *slot = nullptr) noexcept;
    // The package of a plan in use, for an interface that plays bytes; empty for a plan of others.
    std::vector<std::uint8_t> bytes(const EffectPlan &plan) const;
    std::size_t size() const noexcept; // plans in use
    // ExecutionDebugProtocol::programIdentity of the bytes of a plan in use, made when a debugger asks; 0 for a plan of others.
    std::uint64_t programIdentity(const EffectPlan &plan) const noexcept;
};
// The one that the engines ask at each start.
LIBERA_RUNTIME_CORE_API EffectPlans &processEffectPlans();
} // namespace liberafx::host
