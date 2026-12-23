// PackageGpuRenderer::Impl: the shared device objects and emitters of one package. Methods live in
// LiberaFxGodotGpuImpl.cpp (release, stop) and LiberaFxGodotGpuSelected.cpp (test hooks).
#pragma once
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuBatch.h"
#include "LiberaFxGodotGpuPool.h"
#include "LiberaFxGodotGpuEventSpawn.h"
#include "LiberaFxGodotGpuBlend.h"
#include "LiberaFxGodotGpuRenderTargets.h"
#include "LiberaFxGodotDrawVisibility.h"

namespace liberafx::godot_adapter {

using namespace godot;
using namespace gpu_detail;
using namespace gpu_runtime_detail;

struct PackageGpuRenderer::Impl : std::enable_shared_from_this<PackageGpuRenderer::Impl> {
    Ref<detail::GpuRenderTaskQueue> queue;
    godot::RenderingDevice* device = nullptr;
    const SpawnableHost* seeds = nullptr; // useSeeds
    bool leftOut = false; // without a RenderingDevice: no emitter and no fluid, only the names of the textures that are missing
    // The compute programs below are shared by every player and owned by sharedCompute (LiberaFxGodotShaderCache.h, #304):
    // never free them here.
    godot::RID shader;
    godot::RID pipeline;
    godot::RID traceShader;
    godot::RID tracePipeline;
    godot::RID receiptShader, receiptPipeline;
    godot::RID publishShader;
    godot::RID publishPipeline;
    godot::RID selectedPublishShader, selectedPublishPipeline;
    godot::RID renderShader, renderPipeline;
    godot::RID modelShader, modelPipeline; // gpu-model-instances (GPU Model Renderer)
    godot::RID spriteShader, spritePipeline; // gpu-sprite-instances (GPU Sprite Renderer)
    godot::RID channelShader, channelPipeline; // The sprite channels' copy into their data texture.
    GpuTopologyPipelines topologyPipelines; // Created only when a program has topology draws.
    GpuMetaballPipelines metaballPipelines; // Created only when a program has a GPU Metaball Renderer.
    GpuConstraintPipelines constraintPipelines; // Created only when a program has GPU constraints (#108).
    GpuParticleSortPipelines sortPipelines; // Created only when a renderer has a Sort Mode (#168).
    GpuLivePipelines livePipelines; // Created only when a renderer draws sprites or models (#295).
    GpuFieldReducePipeline fieldReducePipeline; // Created only when a program is a World Field source.
    // Main thread: GPU Field sources handed to the host, and those that currently have points.
    std::unordered_set<std::uint32_t> fieldSources, fieldSourcesWithPoints;
    FluidFieldHandOff fluidFieldHandOff; // Fluid Field sources (field-kinds.md §7.1)
    GpuFieldGatherPipeline fieldGatherPipeline; // Created only when a program feeds a Particle Field (#120).
    ParticleFieldHandOff particleFieldHandOff; // Main thread: GPU Particle Field sources (#120)
    GpuPointSetPipelines pointSetPipelines; // Created only when a program publishes a Point Set (#140).
    GpuEventSpawnPipeline eventSpawnPipeline; // Created only when a program spawns per GPU event (#212).
    GpuBlendPipeline blendPipeline; // Created only for a fixed-step package (#250 render interpolation).
    std::array<godot::RID, 3> standIns{}; // Zeroed VolumeFields, WorldFieldData and Trace buffers.
    godot::RID fieldSampler;
    godot::RID emptyField;
    godot::PackedByteArray parameters;
    godot::PackedByteArray receiptPush;
    std::uint64_t strictRetirementsCompleted = 0;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    std::atomic<std::uint64_t> spatialConsumersCreated{0}, spatialConsumersCompleted{0}, spatialRetirementsUnproved{0};
#endif
    std::vector<Emitter> emitters;
    // #274: the template pools (render thread) and this frame's rounds.
    std::vector<GpuBatchRound> batchRounds;
    std::unique_ptr<GpuDrawBoxes> drawBoxes; // #413 only while an editor's preview measures
    std::vector<bool> batchedEmitters;
    GpuRenderTargetHandles renderTargetHandles; // #131: sprites under Render Texture targets (submitRenderTargets)
    // #109: the live quality tier + 1 for every emitter's simulation (0 = not provided).
    std::uint32_t qualityTier = 0;
    std::array<float, 2> finish{}; // #290 FinishTime (seconds + 1 while finishing, else 0) and FinishProgress
    bool finishRequested = false; // #290 the game called Finish: the root takes no GPU events any more
    std::vector<EmitterTemplate> templates;
    // Local Field: every live Spawnable instance (template, instance) → its spawning parent instance (0 = root).
    struct Lineage { NodeId container{}; std::uint64_t instance = 0, parent = 0; };
    std::vector<Lineage> lineage;
    std::vector<GeneratedGpuDrawTexture> drawBindings;
    godot::PackedStringArray unreadParameters; // #300 (the statistics' unmerged lines)
    std::vector<gpu_payload::NodePackUse> nodePacks; // #326, each pack once
    std::unique_ptr<PackageFluid2DRenderer> fluids;
    std::unique_ptr<PackageFluid3DRenderer> volumes;
    std::vector<RID> flowTextures; // Impl-owned immutable flow map textures.
    std::uint32_t activeCapacity = 0;
    std::uint64_t rootId = 0;
    bool stopping = false;
    // #135: per-emitter visibility skip (LiberaFxGodotGpuVisibility.cpp), decided on the main thread before present.
    visibility::Tracker visibility;
    bool skipUnseen = true;
    void decideVisibility(godot::Node3D* root, bool budgetHidden = false);
    // #285 (LiberaFxGodotGpuViews.cpp): main thread: each group of cameras' view, LOD Fade and node of a GPU
    // sprite/model emitter; render thread: the Render Graph and instance passes of groups 1..; release: their nodes
    // (main) then device resources (render).
    void updateViewVariants(Emitter& emitter, godot::GeometryInstance3D* node);
    static auto materialReadsLodFade(Emitter& emitter) -> bool; // #285 (quality-lod.md §8.2.9)
    auto recordViewVariants(godot::RenderingDevice& device, Emitter& emitter) -> bool;
    void releaseViewVariants(EmitterResources& resources);
    void freeViewVariants(godot::RenderingDevice& device, EmitterResources& resources);

    struct RecordedConsumerLease final {
        std::shared_ptr<const Emitter> owner;
        gpu::GenerationTicket ticket;

        auto isCurrent() const -> bool
        {
            return owner && ticket.isCurrent() && owner->sourceTicket.origin == owner->scopeEpoch &&
                owner->sourceTicket.isCurrent();
        }
    };

    // Main-thread acquisition and final release only. The render task borrows
    // this const lease while runOnRenderThread drains CPU command recording.
    // No asynchronous draw/slot-reuse completion is inferred from its expiry.
    auto acquireRecordedConsumer(const std::shared_ptr<Emitter>& generation) const -> RecordedConsumerLease
    {
        if (!Thread::is_main_thread() || stopping || !generation || !generation->writeSealed ||
            !generation->epoch || generation->sourceTicket.origin != generation->scopeEpoch ||
            !generation->sourceTicket.isCurrent())
        {
            return {};
        }
        const auto ticket = gpu::captureGeneration(generation->epoch);
        return ticket.isCurrent() ? RecordedConsumerLease{generation, ticket} : RecordedConsumerLease{};
    }

    Impl()
    {
        queue.instantiate();
    }

    auto runOnRenderThread(std::function<Result()> task, String& error) -> Result
    {
        auto result = Result::NotReady;
        if (!queue->enqueue([&result, &task]() { result = task(); }))
        {
            return fail(error, "Godot RenderingServer is unavailable", Result::NotReady);
        }
        if (auto* server = RenderingServer::get_singleton())
        {
            server->force_sync();
        }
        return result;
    }

    auto makeEmitter(EmitterConfig config) -> Emitter
    {
        auto emitter = Emitter(std::move(config));
        emitter.cleanup = [this](EmitterResources& resources)
        {
            releaseResources(resources);
        };
        return emitter;
    }

#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include "LiberaFxGodotGpuSelected.h"
#endif

    void releaseResources(EmitterResources& emitter);

    // Render thread (LiberaFxGodotGpuPrograms.cpp): the programs the emitters and templates need.
    auto createPrograms(bool fixedStep, String& error) -> Result;

    // Main thread, each advance (#82 W8-5, as Unreal's render update): registers every GPU Field
    // source, enables its reduction while a Field collects its tags, hands fresh points to the host
    // and clears the points of sources nobody collects or whose instance is gone. Also hands read-back GPU Point Sets
    // to their CPU readers (#140).
    auto handOffFieldSources(SpawnableHost& host, String& error) -> Result;

    void release(Emitter& emitter)
    {
        // Logical emitter removal/stop, not physical allocation retirement.
        if (emitter.scopeEpoch)
        {
            emitter.scopeEpoch->close();
        }
        emitter.releaseOwned();
    }

    static auto attachEmitter(godot::Node3D& root, Emitter& emitter, String& error) -> Result;

    // Called when the controller stops, even if a private generation still pins
    // Impl. Hide/detach normal visuals NOW; only shared GPU inputs outlive it.
    void stop();

    ~Impl();
};

} // namespace liberafx::godot_adapter
