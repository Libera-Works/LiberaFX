#pragma once

#include "CoreMinimal.h"
#include <array>
#include <atomic>
#include <memory>
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "Render/LiberaRenderTargetPass.h"
#include "Gpu/LiberaGpuModelShare.h"
#include "Render/LiberaFakeLights.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

namespace liberafx
{
class SpawnableHost;
struct SpawnableScope;
namespace gpu
{
class GpuFrames;
class GpuSource;
class GpuSystem;
class Readback;
}
}

class AActor;
class UTexture;
class UTexture2D;
class UTextureRenderTarget2D;
class FSceneView;

/// #249: the key LOD uses for a view (its view state key, else one from the player and stereo index).
LIBERAGPURUNTIME_API uint64 LiberaGpuLodViewKey(const FSceneView& view);

/// #274: what the GPU particle simulation recorded since the process started (render thread): render graphs built,
/// simulation passes (interpreter, spawn preparation and buffer clears) and uploads from the CPU. Tests and timings
/// read the difference over the frames they measure.
struct FLiberaGpuDispatchCounts
{
    uint64 Graphs = 0, Passes = 0, Uploads = 0;
    /// Particle resource sets alive now (not a running count): a stopped or destroyed effect's drop at once.
    uint64 LiveParticleResources = 0;
    /// #309: thread groups (64 particle slots) of the Spawn and Update passes, a running count.
    uint64 SimulationGroups = 0;
    /// #336: groups of drawn systems that shared their stages, and the systems in them.
    uint64 StageGroups = 0, StagedSystems = 0;
    uint64 StagePasses = 0, StageDispatches = 0; // graph passes of the shared stages, and the dispatches in them
    uint64 LonePasses = 0; // the same work of a system that shares no stage: one dispatch a pass
    uint64 InstanceWorks = 0; // #388: pending instance writes made; they are kept, so a frame like the one before makes none
    uint64 KeptInstanceWorks = 0; // how many there are now (not a running count)
};
LIBERAGPURUNTIME_API FLiberaGpuDispatchCounts LiberaGpuReadDispatchCounts();
class ULiberaFluidOutputTexture;
class FLiberaGpuEffect;
struct FLiberaGpuState;
struct FLiberaGpuDrawBoxPlace;
class FLiberaGpuPointSetPublish;
struct FLiberaGpuFluid2DConfiguration;
struct FLiberaGpuFluid3DConfiguration;
class FLiberaGpuViewExtension;
struct FLiberaProceduralMaterialBinding;
class FSceneInterface;
struct FPrimitiveSceneDesc;
class FLiberaGpuMetaballSurface;
struct FLiberaGpuTopologySurface;
namespace liberafx::point_set { struct SurfaceEdges; }
namespace liberafx::gpu { struct FluidGridKey; struct Fluid2DSettings; struct Fluid3DSettings; }
namespace liberafx { struct SceneLight; }

// One GPU particle system or fluid of an effect's instance. Whoever plays it owns it, and its graphics memory goes with it.
class LIBERAGPURUNTIME_API FLiberaGpuEffectRuntime
{
public:
    FLiberaGpuEffectRuntime();
    ~FLiberaGpuEffectRuntime();
    FLiberaGpuEffectRuntime(const FLiberaGpuEffectRuntime&) = delete;
    FLiberaGpuEffectRuntime& operator=(const FLiberaGpuEffectRuntime&) = delete;

    // node: the one it plays, for its name in the GPU profiler.
    void Initialize(AActor* owner, const FGuid& node = {});
    // Once after Play: from now on Core makes the steps of this system with those of its host (LbGpuFrame.h). payload: the scope's; index: of the
    // program or fluid in it. InvalidHandle: the scope is over already, which is no fault. Else `why` says what is wrong, or that the memory of
    // the effect is full; effect: its name for that text.
    liberafx::Result JoinHost(liberafx::SpawnableHost& host, const liberafx::SpawnableScope& scope,
        std::shared_ptr<const liberafx::gpu_payload::ScopePayload> payload, uint32 index, const FString& effect, FString& why);
    // Hands the frame that `frames` has just made to the render thread, which runs its steps and gives it back. Right after the host filled it:
    // every system in it is a runtime that lives.
    static void SubmitFrame(const std::shared_ptr<liberafx::gpu::GpuFrames>& frames);
    // Waits for the render thread until it has given back every frame, also those that wait for EndGpuBatch.
    static void FinishFrames();
    /// #274 (docs/design/gpu-children.md): between BeginGpuBatch and EndGpuBatch (game thread, nesting counted), the
    /// steps of systems whose program allows it wait for those of the other frames, and EndGpuBatch runs them, so that the
    /// instances of one template run in one dispatch per kernel, also across effects.
    static void BeginGpuBatch();
    static void EndGpuBatch();
    /// #400: around one step of a sequence of pictures that is not shown in real time (game thread). The limit for the fluids of a picture
    /// (LbFluidBudget.h) does not act on it, and the render thread goes on when the graphics card has done it.
    static void BeginStepApart();
    static void EndStepApart();
    /// #274: batching on (default) or off (comparisons; the results are the same, bit for bit).
    static void SetGpuBatching(bool enabled);
    /// #309 (docs/design/gpu-live-particles.md): simulation passes over the particles they concern only (default) or over
    /// every slot (comparisons; the results are the same, bit for bit).
    static void SetGpuLiveOnly(bool enabled);
    /// #336 (docs/design/gpu-small-systems.md): the Render Graphs, sorts and instances of several systems stage by stage
    /// (default) or one system after the other (comparisons; the results are the same, bit for bit).
    static void SetGpuStaged(bool enabled);
    /// #278: the shared GPU particle pools (Core's LbGpuPool.h): pools, allocated and used slots, and their bytes
    /// (particles and custom data). Any thread.
    static void ReadGpuPoolTotals(uint64& pools, uint64& slots, uint64& usedSlots, uint64& bytes, uint64& usedBytes);
    /// #278: chunks of the pools created so far, a running count. Any thread.
    static uint64 ReadGpuPoolAllocations();

    TSharedPtr<const FLiberaGpuEffect> Effect; // the program of a particle system; null for a fluid

    bool bIsPlaying = false;

    FString LastError;

    bool HasRuntimeState() const { return State.IsValid(); }
    double GetSimulationTime() const;

    bool SetEffect(TSharedPtr<const FLiberaGpuEffect> newEffect);

    // #128: the Render View token of the scope this runtime draws for (LiberaRenderViewTokens.h). Views whose
    // HiddenPrimitives hold it skip this runtime's per-view passes (ribbons, fluid plane and volume). 0 = every view.
    void SetRenderViewToken(uint32 token);
    // #146/#185: the tokens of the scope's quality / LOD entries (by entry, LiberaLodViews.h): a Ribbon Renderer drawn
    // by this program skips views whose HiddenPrimitives hold its entry's token.
    void SetLodTokens(TArray<uint32> tokens);

    // Fluid scopes use the shipped LiberaFluid2D global shader and an engine-owned
    // RGBA16F output texture. No author-created component or user shader is used.
    // effectToHost is the owner's effect space in Unreal world (pushing Fields read World Fields there).
    bool SetFluid2D(const liberafx::gpu::Fluid2DSettings& settings, float sizeScale,
        const FMatrix44f& localToWorld, bool visible, bool automaticPlane = true,
        const FMatrix44f& effectToHost = FMatrix44f::Identity, UTexture2D* texture = nullptr);
    bool SetFluidPresentation(const FMatrix44f& localToWorld, bool visible, const FMatrix44f* effectToHost = nullptr);
    bool IsFluid2D() const;
    // A Fluid 2D output (Dye, Field or Color) as an engine texture; nullptr for any other output.
    UTexture* GetFluidOutputTexture(liberafx::gpu_payload::GeneratedOutput output);
    // Fluid 3D (docs/design/fluid-3d.md): the shipped LiberaFluid3D kernels and a ray-marched box.
    // domainToHost places the domain box (metres) in Unreal world; effectToHost is the owner's effect
    // space, where pushing Fields are read.
    bool SetFluid3D(const liberafx::gpu::Fluid3DSettings& settings, const FMatrix44f& domainToHost,
        const FMatrix44f& effectToHost, bool visible);
    // light: the scene's light, `towards` in host axes (fluid-3d-light.md); null: a lit fluid uses its own light. lightWorld: the number that
    // the Light Renderers of its world give their lights with (LiberaLightWorld); 0: none of them reaches it.
    // lightPlay: that of the effect (LiberaLightPlay).
    bool SetFluid3DPresentation(const FMatrix44f& domainToHost, const FMatrix44f& effectToHost, bool visible,
        const liberafx::SceneLight* light = nullptr, uint64 lightWorld = 0, uint64 lightPlay = 0);
    // What others read of the configured fluid, of the package (null: nothing): the coarse grid of its tags (field-kinds.md §7.1), and of a Fluid 3D
    // its dense cells as points and the Point Sets that its water fills (#399, fluid-spray.md; seed: the effect instance's). Before Play.
    bool SetFluidReads(std::shared_ptr<const liberafx::gpu_payload::FluidField> field, std::shared_ptr<const liberafx::gpu_payload::FieldSource> cells = {},
        std::shared_ptr<const std::vector<liberafx::gpu_payload::SurfaceEvents>> events = {}, uint32 seed = 0);
    // #399: counts here the children of GPU Event Points that had no room in the system, 2-3 frames late (the render thread adds).
    void SetEventSpawnDrops(TSharedPtr<std::atomic<uint64>, ESPMode::ThreadSafe> drops) { EventSpawnDrops = MoveTemp(drops); }
    bool IsFluid3D() const;
    // True once when the cap of the fluid pool refused the grids of this fluid, a frame or two late.
    bool TakeFluidLeftOut(liberafx::gpu::FluidGridKey& fluid) const;
    // The same when it waited for room on the graphics card (#622).
    bool TakeFluidHeldBack(liberafx::gpu::FluidGridKey& fluid) const;
    const liberafx::gpu::Fluid3DSettings* GetFluid3DSettings() const; // null: this is no Fluid 3D

    // Effect coordinate basis used by Render Graphs: the view is converted into effect space and
    // the outputs back to Unreal space. Without it, effect space is Unreal world space.
    bool SetRenderBasis(const liberafx::CoordinateBasis& basis);
    // #144 stage 5: the instance origin O of the effect this runtime draws for, in host (Unreal world) and effect
    // coordinates. Every effect value, Draw Matrix and EffectToHost row is relative to O; the passes that place
    // results in the world add O in double (camera-relative: O + PreViewTranslation, or a double-float origin).
    bool SetEffectOrigin(const FVector& hostOrigin, const FVector& effectOrigin);
    // #479: the edges that join the particles of topology draw `index` (its SurfaceSet), as of this frame.
    bool SetTopologySurface(int32 index, const std::shared_ptr<const liberafx::point_set::SurfaceEdges>& edges);
    // #413: where each topology draw's strips are seen from their Bounds (one per Program::topologyDraws entry; unset: not
    // measured). Only an effect in an editor's preview calls this.
    void SetTopologyDrawBoxes(const TArray<TOptional<FLiberaGpuDrawBoxPlace>>& places);
    // What the CPU reads of this system: the points and grids of its particles, its Point Sets, the grid of a fluid. Core does all of it
    // (LbGpuSource.h). Once a frame on the game thread, before the host fills its GPU frame: tells the host what is new, and where a fluid is
    // after its presentation. Core places the sources of particles.
    liberafx::Result PlaceSources(liberafx::SpawnableHost& host, const liberafx::SpawnableScope& scope, const uint8* node);
    // #140 GPU Point Set sources (docs/design/gpu-point-set-sources.md): the Point Sets this program publishes (the
    // asset's pointSetPublishes, in order).
    int32 GetPointSetPublishCount() const;
    const liberafx::gpu_payload::PointSetPublish* GetPointSetPublish(int32 index) const;
    /// GPU Model Renderer steps (flow IDs) of the current effect, in flow order.
    TArray<FString> GetModelSteps() const;
    /// GPU Sprite Renderer steps (flow IDs): quads drawn with their material (docs/design/sprite-materials.md).
    TArray<FString> GetSpriteSteps() const;
    /// Instances of a step's primitive: the capacity, times the parts of a sprite composition.
    int32 GetStepInstanceCount(const FString& flowId) const;
    /// Particle capacity: the instance count of each model step's primitive.
    int32 GetParticleCapacity() const;
    /// #225: bytes of one particle on the GPU, without its custom data.
    uint32 GetParticleBytes() const;
    /// Queues the GPU Scene write of a model or sprite step's instances into its ISM primitive (already
    /// in the scene, with GetStepInstanceCount() instances and 4 custom data floats, 20 for a sprite:
    /// colour, then the system channels 4-19): its Render Graph is
    /// evaluated for this camera (host world; cameraProjection in Unreal units, LiberaCameraProjection.h) and every
    /// particle slot becomes one instance; dead slots are hidden. Call once per frame on the game thread, after the
    /// frame's simulation. #340: wordVectors float4 of a sprite's custom data from the vector wordFirstVector on get its
    /// particle's attribute words (those of its named attributes). #413: with a place the box of the drawn
    /// instances is measured (an editor's preview only). share (#625): which of a model step's instances the primitive shows.
    bool WriteModelInstances(FSceneInterface* scene, FPrimitiveSceneDesc* primitive, const FString& flowId,
        const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection,
        int32 wordFirstVector = 0, int32 wordVectors = 0, const FLiberaGpuDrawBoxPlace* box = nullptr,
        const FLiberaGpuModelShare& share = {});
    /// #112 render targets: a sprite step under a Render Texture target draws into its slot instead of the GPU Scene.
    /// The source builds its instances per view on the render thread (the Render Graph for that view's camera,
    /// LiberaGpuSpriteInstances.usf); null while the program is not playing. Call on the game thread.
    FLiberaRenderTargetGpuSource GetRenderTargetSpriteSource(const FString& flowId) const;
    /// GPU Metaball Renderer steps (flow IDs): fused iso-surfaces (docs/design/metaball-renderer.md).
    TArray<FString> GetMetaballSteps() const;
    /// Vertex capacity of a metaball step's surface (liberafx::metaball::GpuVertexBudget); 0 for other steps.
    int32 GetMetaballMaxVertices(const FString& flowId) const;
    /// Builds a metaball step's surface on the GPU for this camera (host world): its Render Graph, the
    /// Shader SDK metaball kernels and the vertex factory buffers plus indirect arguments the surface
    /// draws. Call once per frame on the game thread, after the frame's simulation.
    bool WriteMetaballSurface(const TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>& surface,
        const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection);
    /// #175 GPU Decal Renderer steps (flow IDs): their Render Graph rows become engine decals (docs/site/decal-renderer.md).
    TArray<FString> GetDecalSteps() const;
    /// #150 GPU Light Renderer steps (flow IDs).
    TArray<FString> GetLightSteps() const;
    /// #150: the rows of a light step, for LiberaFakeLights::FSet::ShowRows: evaluated once a frame by the first view that sees
    /// the lights, and not at all without one. Null while the effect does not play. Game thread, after the frame's simulation.
    LiberaFakeLights::FRowSourceRef LightSource(const FString& flowId);
    /// #175: runs a decal step's Render Graph for this camera (host world) and queues an asynchronous copy of its output
    /// rows (ring of 3: a busy ring skips the frame, never waits). Call once per frame on the game thread, after the
    /// frame's simulation.
    bool RequestDecalRows(const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin,
        const FVector4d& cameraProjection, uint64 ticket = 0);
    /// #175: the newest read-back rows of a decal step, once: capacity rows of `stride` floats in effect world (a dead
    /// slot's row is zero), and the float offsets of position, xAxis, yAxis, zAxis, size and color. #150: of a light step
    /// position, color, brightness and radius; outTicket is the ticket of the request.
    bool ConsumeDecalRows(const FString& flowId, TArray<float>& rows, int32& stride, int32 slots[6], uint64* outTicket = nullptr);
    bool SetProceduralMaterial(const FLiberaProceduralMaterialBinding& binding, const FString& flowId = FString());
    /// #341: the rows of particle values a point of a GPU Ribbon Renderer has for its Procedural Material
    /// (Program::topologyDraws order; 0: it reads none), and the texture WriteTopologySurface copies them to, 256 points a line
    /// (null without rows). Call on the game thread.
    int32 GetTopologyValueRows(int32 topology) const;
    UTexture* GetTopologyValues(int32 topology);
    /// #181: vertex capacity of a GPU Ribbon Renderer drawn as a surface with a material; 0 for other ribbons.
    int32 GetTopologySurfaceMaxVertices(int32 topology) const;
    /// #181: expands a GPU Ribbon Renderer's built strips (its Render Graph for this camera first) into the surface's
    /// vertex factory buffers and indirect arguments, facing this camera (host world). Call once per frame on the game
    /// thread, after the frame's simulation.
    bool WriteTopologySurface(const TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>& surface, int32 topology,
        const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection);

    bool Play();

    void Stop();

    bool ResetEffect();

    /// #231 (quality-lod.md §8.1): its quality tier stops it, as of the last frame.
    bool IsQualityStopped() const { return bQualityStopped; }

private:
    bool bQualityStopped = false; // #231
    void InvalidateParticleScope();
    friend struct FLiberaGpuVerification; // LiberaTests reads the GPU state through it
    TArray<TStrongObjectPtr<ULiberaFluidOutputTexture>> FluidOutputTextures;
    TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe> State;
    uint32 RenderViewToken = 0;
    TArray<uint32> LodTokens;
    TSharedPtr<FLiberaGpuFluid2DConfiguration, ESPMode::ThreadSafe> FluidConfiguration;
    TSharedPtr<FLiberaGpuFluid3DConfiguration, ESPMode::ThreadSafe> Fluid3DConfiguration;
    TSharedPtr<FLiberaGpuViewExtension, ESPMode::ThreadSafe> ViewExtension;
    TWeakObjectPtr<AActor> Owner;
    FGuid Node;
    std::shared_ptr<liberafx::gpu::GpuSystem> System; // JoinHost; the host leaves it out when this is gone
    double Elapsed = 0; // the time of its particles after the last frame
    uint32 StepsGiven = 0; // #296: to the render thread; tests compare it with FLiberaGpuState::StepsRecorded
    TSharedPtr<std::atomic<uint64>, ESPMode::ThreadSafe> EventSpawnDrops;
    // #479: by topology draw, the last edges and the same as the kernels read them.
    TMap<int32, std::shared_ptr<const liberafx::point_set::SurfaceEdges>> TopologyEdges;
    TMap<int32, TSharedPtr<const FLiberaGpuTopologySurface, ESPMode::ThreadSafe>> TopologySurfaces;
    // #175: the read-back of each decal step (LiberaGpuDecalRows.cpp), made by its first RequestDecalRows.
    TMap<FString, std::shared_ptr<liberafx::gpu::Readback>> DecalReadbacks;
    TMap<FString, LiberaFakeLights::FRowSourceRef> LightSources; // of State
    // The sources of State as the host knows them: it lets go of them when this is emptied, whatever the render thread still holds.
    TArray<std::shared_ptr<liberafx::gpu::GpuSource>> HostSources;
    bool bDrawsWater = false; // #470: counted in RemoveWater
    bool bHasRenderBasis = false;
    liberafx::CoordinateBasis RenderBasis{};
    FMatrix44f RenderEffectToHost = FMatrix44f::Identity;
    FVector HostOrigin = FVector::ZeroVector;
    FVector EffectOrigin = FVector::ZeroVector;
    // #341: GetTopologyValues, by topology.
    TArray<TStrongObjectPtr<UTextureRenderTarget2D>> TopologyValues;
};
