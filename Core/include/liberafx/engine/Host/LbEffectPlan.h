#pragma once

#include "liberafx/engine/Gpu/LbGpuPayload.h"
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
namespace liberafx { class SpawnableHost; class CpuParticleProgram; struct CustomNodeDescriptor; }

namespace liberafx::host
{
class PreparedPools;
class LIBERA_RUNTIME_CORE_API EffectPlan final
{
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class ::liberafx::SpawnableHost;
    friend class PreparedPools; // knows them weakly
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
    // side; when two threads load the same one, both get the plan of the first.
    Result get(const std::uint8_t *bytes, std::size_t count, std::shared_ptr<const EffectPlan> &out, const PackageReading &reading = {}) noexcept;
    // The same with loadImportedPackage: only for an engine's asset whose import has checked these bytes. get finds its plan, too: the same bytes are
    // as good from there.
    Result getImported(const std::uint8_t *bytes, std::size_t count, std::shared_ptr<const EffectPlan> &out, const PackageReading &reading = {}) noexcept;
    std::size_t size() const noexcept; // plans in use
    // ExecutionDebugProtocol::programIdentity of the bytes of a plan in use, made when a debugger asks; 0 for a plan of others.
    std::uint64_t programIdentity(const EffectPlan &plan) const noexcept;
};
// The one that the engines ask at each start.
LIBERA_RUNTIME_CORE_API EffectPlans &processEffectPlans();
} // namespace liberafx::host
