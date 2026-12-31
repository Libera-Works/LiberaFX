#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include <array>
#include <atomic>
#include <memory>
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuSpawnClock.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "Render/LiberaRenderTargetPass.h"
#include "Gpu/LiberaGpuModelShare.h"
#include "Render/LiberaFakeLights.h"
#include "LiberaGpuEffectRuntime.generated.h"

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
class ULiberaGpuEffectAsset;
struct FLiberaGpuState;
struct FLiberaGpuFieldSource;
struct FLiberaGpuFluidField;
struct FLiberaGpuParticleFieldGather;
struct FLiberaGpuPointSetPublishDesc;
struct FLiberaGpuDrawBoxPlace;
class FLiberaGpuPointSetPublish;
struct FLiberaGpuFluid2DConfiguration;
struct FLiberaGpuFluid3DConfiguration;
struct FLiberaGpuFluidSurfaceEvents;
struct FStreamableHandle;
class FLiberaGpuViewExtension;
class ISceneViewExtension;
struct FLiberaProceduralMaterialBinding;
class FSceneInterface;
struct FPrimitiveSceneDesc;
class FLiberaGpuMetaballSurface;
struct FLiberaGpuDecalReadback;
struct FLiberaGpuTopologySurface;
namespace liberafx::point_set { struct SurfaceEdges; }
namespace liberafx::gpu { struct Fluid2DSettings; struct Fluid3DSettings; struct Fluid3DSceneLight; }

/// #128: the GPU Particle's Owner Discontinuity rows (render_config gpuDiscontinuity): row 0 =
/// (Happened, Kind, Distance, 0), row 1 = (Offset, 0), rows 2-5 = the Delta Matrix rows. The default is no
/// discontinuity: zero rows 0-1 and the identity Delta Matrix. They travel in the FieldMappings buffer at
/// FieldMappingsRow, after the 4 x 4 texture-slot rows.
struct FLiberaGpuEffectValues
{
    static constexpr int32 RowCount = 6;
    static constexpr int32 FieldMappingsRow = 16; // liberafx::gpu::kLbGpuDiscontinuityRow (static_assert in LiberaGpuShaders.h)
    // #182: then the five Emitter Delta rows (Delta Matrix rows, (Delta Position, 0)), computed by the runtime each step.
    static constexpr int32 EmitterDeltaRowCount = 5;
    // #437: then how the step's births are spread along the way of the Emitter Matrix (Core SpawnableHost::gpuBirthSpread;
    // all zero: they are not).
    static constexpr int32 BirthRow = FieldMappingsRow + RowCount + EmitterDeltaRowCount;
    static constexpr int32 BirthRowCount = 8;
    static constexpr int32 FieldMappingsRowCount = BirthRow + BirthRowCount;
    FVector4f Births[BirthRowCount] = {FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0),
        FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0)};
    FVector4f Rows[RowCount] = {FVector4f(0, 0, 0, 0), FVector4f(0, 0, 0, 0), FVector4f(1, 0, 0, 0),
        FVector4f(0, 1, 0, 0), FVector4f(0, 0, 1, 0), FVector4f(0, 0, 0, 1)};
    bool operator==(const FLiberaGpuEffectValues& other) const
    {
        for (auto row = 0; row < RowCount; ++row)
            if (Rows[row] != other.Rows[row]) return false;
        for (auto row = 0; row < BirthRowCount; ++row)
            if (Births[row] != other.Births[row]) return false;
        return true;
    }
    bool operator!=(const FLiberaGpuEffectValues& other) const { return !(*this == other); }
};

UCLASS(Transient)
class LIBERAGPURUNTIME_API ULiberaGpuEffectRuntime : public UObject
{
    GENERATED_BODY()

public:
    ULiberaGpuEffectRuntime();
    virtual ~ULiberaGpuEffectRuntime() override;

    void Initialize(AActor* owner);
    void Tick(float deltaTime) { Tick(deltaTime, deltaTime); }
    // emissionDelta (clamped to deltaTime) limits continuous births to the part
    // of the step before the owning scope's emission end.
    void Tick(float deltaTime, float emissionDelta);
    // Whether a frame in which the time of the system moved by deltaTime has a step of it (particles: SpawnClock::runs).
    bool WantsStep(float deltaTime) const;
    /// #274 (docs/design/gpu-children.md): between BeginGpuBatch and EndGpuBatch (game thread, nesting counted), the
    /// simulation steps of systems whose program allows it are collected instead of recorded one by one; EndGpuBatch
    /// records them in one render command, where the instances of one template run in one dispatch per kernel.
    static void BeginGpuBatch();
    static void EndGpuBatch();
    /// #274: batching on (default) or off (comparisons; the results are the same, bit for bit).
    static void SetGpuBatching(bool enabled);
    static bool IsGpuBatching();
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

    UPROPERTY(Transient)
    TObjectPtr<ULiberaGpuEffectAsset> Effect;

    UPROPERTY(Transient)
    TSoftObjectPtr<ULiberaGpuEffectAsset> SoftEffect;

    bool bAutoPlay = true;

    float SpawnPerSecond = 100;

    int32 EmitterSeed = 1;

    bool bIsPlaying = false;

    FString LastError;

    FBox LocalPreviewBounds = FBox(ForceInit);

    bool GetPreviewBounds(FBox& outBounds) const;
    bool HasRuntimeState() const { return State.IsValid(); }
    // SceneCapture components explicitly opt in to this billboard extension.
    TSharedPtr<ISceneViewExtension, ESPMode::ThreadSafe> GetSceneViewExtension() const;
    double GetSimulationTime() const;

    bool SetEffect(ULiberaGpuEffectAsset* newEffect);

    bool ConfigureEmitter(float emitterSpawnRate, int32 seed, bool canonicalSimulation = false);
    bool SetDynamicSpawnRate(double rate);
    // #109: the live quality tier (0 Low .. 4 Cinematic, -1 = not provided, read as High) that
    // Scalability and Quality Tier read in GPU programs from the next tick on.
    void SetQualityTier(int32 tier);
    // #290: what Finish State reads in the GPU Render Graphs (liberafx::EffectFinishState::shaderTime, shaderProgress);
    // Spawn and Update read it from their effect value rows. eventSpawnEnded: the game called Finish and this is a root
    // system, so it takes no GPU events any more and no child is born.
    // clock (#562): what the ages in the Render Graphs read.
    void SetScope(FVector2f finish, const liberafx::ScopeClock& clock, bool eventSpawnEnded);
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
    // output: the producer's fluid output, as Core's payload reader gives it (it must match the resource's).
    bool BindGeneratedTexture(const FString& resourceId, ULiberaGpuEffectRuntime* producer,
        liberafx::gpu_payload::GeneratedOutput output);
    bool SetFluidPresentation(const FMatrix44f& localToWorld, bool visible, const FMatrix44f* effectToHost = nullptr);
    bool IsFluid2D() const;
    // A Fluid 2D output (Dye, Field or Color) as an engine texture; nullptr for any other output.
    UTexture* GetFluidOutputTexture(liberafx::gpu_payload::GeneratedOutput output);
    // Fluid 3D (docs/design/fluid-3d.md): the shipped LiberaFluid3D kernels and a ray-marched box.
    // domainToHost places the domain box (metres) in Unreal world; effectToHost is the owner's effect
    // space, where pushing Fields are read and the volume publishes itself (fieldSource, optional).
    bool SetFluid3D(const liberafx::gpu::Fluid3DSettings& settings, const FMatrix44f& domainToHost,
        const FMatrix44f& effectToHost, bool visible, const FLiberaGpuFieldSource* fieldSource = nullptr);
    // light: the scene's light, `towards` in host axes (fluid-3d-light.md); null: a lit fluid uses its own light.
    bool SetFluid3DPresentation(const FMatrix44f& domainToHost, const FMatrix44f& effectToHost, bool visible,
        const liberafx::gpu::Fluid3DSceneLight* light = nullptr);
    // #399: the Point Sets that the water fills (docs/design/fluid-spray.md); seed: the effect instance's. After SetFluid3D, before Play.
    bool SetFluidSurfaceEvents(const TArray<FLiberaGpuFluidSurfaceEvents>& events, uint32 seed);
    // #399: counts here the children of GPU Event Points that had no room in the system, 2-3 frames late (the render thread adds).
    void SetEventSpawnDrops(TSharedPtr<std::atomic<uint64>, ESPMode::ThreadSafe> drops) { EventSpawnDrops = MoveTemp(drops); }
    bool IsFluid3D() const;
    const liberafx::gpu::Fluid3DSettings* GetFluid3DSettings() const; // null: this is no Fluid 3D

    // Updates billboard placement only. Compute dispatches and particle storage
    // continue to use their original simulation-space positions.
    bool SetDrawTransform(const FMatrix44f& drawTransform, bool connected);
    // Effect coordinate basis used by Render Graphs: the view is converted into effect space and
    // the outputs back to Unreal space. Without it, effect space is Unreal world space.
    bool SetRenderBasis(const liberafx::CoordinateBasis& basis);
    // #144 stage 5: the instance origin O of the effect this runtime draws for, in host (Unreal world) and effect
    // coordinates. Every effect value, Draw Matrix and EffectToHost row is relative to O; the passes that place
    // results in the world add O in double (camera-relative: O + PreViewTranslation, or a double-float origin).
    bool SetEffectOrigin(const FVector& hostOrigin, const FVector& effectOrigin);
    // #92: each topology draw's own Draw Matrix (effect space, column vectors; one per GetTopologyDraws()
    // entry). Topologies are built in effect world: this times the system's Draw Matrix.
    bool SetTopologyDrawTransforms(const TArray<FMatrix44f>& transforms);
    // #562: the Width and the Tint of topology draw `index` in this frame.
    void SetTopologyLook(int32 index, float width, const FLinearColor& tint);
    // #479: the edges that join the particles of topology draw `index` (its SurfaceSet), as of this frame.
    bool SetTopologySurface(int32 index, const std::shared_ptr<const liberafx::point_set::SurfaceEdges>& edges);
    // #413: where each topology draw's strips are seen from their Bounds (one per GetTopologyDraws() entry; unset: not
    // measured). Only an effect in an editor's preview calls this.
    void SetTopologyDrawBoxes(const TArray<TOptional<FLiberaGpuDrawBoxPlace>>& places);
    bool SetEmitterTransform(const FMatrix44f& matrix);
    // #128: the Owner Discontinuity rows read by Spawn/Update (EffectValues), set every frame; finite values only.
    bool SetEffectValues(const FLiberaGpuEffectValues& values);
    // W6-1: the effect's World Field bindings packed for the GPU (world_field::pack layout),
    // as of the native advance that precedes this tick. Null or empty clears them.
    void SetWorldFieldData(const uint32* words, int32 count);
    void SetWorldFieldData(const TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe>& words) { WorldFieldData = words; }
    // W6-3: the program's World Field source (tags, cell), or null. While enabled (a Field
    // collected the tags in the last advance) each step reduces the particles on the GPU and
    // queues an async readback; ConsumeFieldPoints returns the newest finished one once:
    // xyz triples in effect space, a stable cell id per point and how many steps late it is.
    const FLiberaGpuFieldSource* GetFieldSource() const;
    void SetFieldReduceEnabled(bool enabled);
    bool ConsumeFieldPoints(TArray<double>& points, TArray<uint64>& ids, int32& latencySteps);
    // Fluid Field (docs/design/field-kinds.md §7.1): a tagged Fluid 2D / 3D's coarse grid, set after
    // SetFluid2D / SetFluid3D and before Play. While it has readers (who read it through a Collect Libera
    // Fluids Field in the last advance: liberafx::gpu::kLbFluidReadByCpu, kLbFluidReadByGpu) the fluid reduces
    // its grid once a frame. GPU readers find it by its name (SetFluidGrid); for the CPU it is read back:
    // ConsumeFluidField returns the newest grid once (CellCount float4: domain-axis velocity, density),
    // the domain-to-effect matrix of its frame (row-major, translation at 3, 7, 11) and its lateness.
    bool SetFluidField(const FLiberaGpuFluidField& field);
    const FLiberaGpuFluidField* GetFluidField() const;
    // The coarse grid's box in domain metres (liberafx::gpu::kLbFluid2DFieldGrid / kLbFluid3DFieldGrid).
    bool GetFluidFieldBox(double boxMin[3], double boxSize[3]) const;
    // Where the last presentation placed the fluid: domain metres to effect space (as ConsumeFluidField's matrix).
    std::array<double, 16> GetFluidDomainToEffect() const;
    void SetFluidFieldReaders(uint32 readers);
    void SetFluidGrid(uint32 grid);
    bool ConsumeFluidField(TArray<float>& cells, std::array<double, 16>& domainToEffect, int32& latencySteps);
    // Particle Field (#120, docs/design/field-kinds.md §10.6): the Fields this program's particles feed (the asset's
    // particleFields, in order). While enabled (the Field took the source in the last advance) each step gathers the
    // particles into gather `index`'s grid on the GPU and queues an async readback; gridRows: simulation position ->
    // grid coordinates (liberafx::particle_field::gridFromSimulation of the system's Draw Matrix). ConsumeParticleField
    // returns the newest grid once (4 fixed-point words a cell, x fastest) and how many steps late it is.
    int32 GetParticleFieldCount() const;
    const FLiberaGpuParticleFieldGather* GetParticleField(int32 index) const;
    void SetParticleFieldGather(int32 index, bool enabled, const float gridRows[12]);
    bool ConsumeParticleField(int32 index, TArray<uint32>& cells, int32& latencySteps);
    int32 GetParticleFieldDeliveries() const { return ParticleFieldDeliveries; }
    // #140 GPU Point Set sources (docs/design/gpu-point-set-sources.md): the Point Sets this program publishes (the
    // asset's pointSetPublishes, in order). Readers: SetPointSetScope gives a runtime the sources of its scope (every GPU
    // particle runtime of the scope, itself included); each step installs their snapshots into its World Field data.
    // RecordPointSetSnapshots records the snapshot of every source among `runtimes` in one render command: call it
    // before the first Tick of each step. While SetPointSetReadBack(index, true) (a CPU reader reads the set),
    // the snapshot is read back asynchronously when `readBack` (the last step of a frame); ConsumePointSet returns the newest region once (regionWords words).
    int32 GetPointSetPublishCount() const;
    const FLiberaGpuPointSetPublishDesc* GetPointSetPublish(int32 index) const;
    void SetPointSetScope(TConstArrayView<ULiberaGpuEffectRuntime*> scope);
    static void RecordPointSetSnapshots(TConstArrayView<ULiberaGpuEffectRuntime*> runtimes, bool readBack);
    void SetPointSetReadBack(int32 index, bool readBack);
    bool ConsumePointSet(int32 index, TArray<uint32>& words);
    // #549: the system is switched off (quality tier) and begins anew later: the set is empty for its GPU readers, `words`
    // is the empty region for the CPU's, and nothing that it had before comes back.
    void StopPointSet(int32 index, TArray<uint32>& words);
    // Tests: the CPU hand-offs Core accepted (counted by the caller) and the readbacks queued, per publish.
    void CountPointSetHandOff(int32 index);
    int32 GetPointSetHandOffs(int32 index) const;
    int32 GetPointSetReadbacksQueued(int32 index) const;
    void QueueBurst(uint32 count);
    // #250 fixed-step render interpolation (docs/design/time-determinism.md, "Fixed step"): CaptureRenderPrevious copies
    // the particles before the last step of the frame; SetRenderBlend mixes that copy with the last step by alpha for
    // every draw of the frame (alpha < 0: draw the last step). Render-side only: the simulation is unchanged.
    void CaptureRenderPrevious();
    void SetRenderBlend(float alpha);
    void ClearPendingBursts();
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
    /// Tests: the decal readbacks queued so far.
    int32 GetDecalReadbacksQueued(const FString& flowId) const;
    bool SetProceduralMaterial(const FLiberaProceduralMaterialBinding& binding, const FString& flowId = FString());
    /// #341: the rows of particle values a point of a GPU Ribbon Renderer has for its Procedural Material
    /// (GetTopologyDraws() order; 0: it reads none), and the texture WriteTopologySurface copies them to, 256 points a line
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

    void LoadSoftEffect();

    bool Play();

    void Pause();

    void Stop();

    bool ResetEffect();

    /// #231 (quality-lod.md §8.1): one frame of a GPU Particle stopped by its quality tier, in place of Tick. The first
    /// clears every particle in place (#258: the particle buffer only; spawn carry, cursor and bursts restart; nothing is
    /// allocated again); each one moves the system's clock
    /// on, so it resumes empty at the effect's age without a catch-up. IsQualityStopped() until the next Tick.
    bool HoldStopped(float deltaTime);
    bool IsQualityStopped() const { return bQualityStopped; }

#if !UE_BUILD_SHIPPING
    // Explicit development-only diagnostic; never used by gameplay rendering.
    bool VerifyGpuSmoke(FString& report);
    bool VerifyGeneratedTextureFramebuffer(FString& report);
    // Tests: copies the first `count` particles of the live buffer to the CPU, with every row whatever the program
    // stores (liberafx::gpu::fullGpuParticles; read them with readGpuParticle).
    bool ReadParticlesForTest(int32 count, TArray<uint8>& bytes, FString& report);
    // #296 tests: the pool, chunk and slot this system's particles live in (all -1 when it has none).
    bool ReadPoolSlotForTest(FIntVector& place);
    // #296 tests: the steps this system was given (game thread) and the steps recorded for it (render thread).
    void ReadStepCountsForTest(uint32& given, uint32& recorded);
    // #299 tests: whether a Field collects this fluid's grid (its readback runs) and the readbacks still in flight.
    void ReadFluidFieldStateForTest(uint32& readers, int32& grids, int32& pending);
    // Tests: the seconds that this fluid has simulated, -1 without one.
    double ReadFluidTimeForTest();
    // #455 tests: the next read-backs of all fluids come back empty.
    static void LoseFluidReadbacksForTest(int32 count);
    // #250 tests: the previous-step copy and the particles drawn (the blend of the copy and the live buffer while
    // blended, else the live buffer), the first `count` particles of each, with every row.
    bool ReadRenderBlendForTest(int32 count, TArray<uint8>& previous, TArray<uint8>& drawn, bool& blended, FString& report);
    // Tests (#212): the 16 SpawnState words (LbGpuEventSpawn.h) of a program that spawns per GPU event.
    bool ReadSpawnStateForTest(TArray<uint32>& words, FString& report);
    // Tests (W7c): replaces the captured scene depth with `depth` (width x height linear view
    // depths in Unreal units, row 0 at the top) seen by a camera with this world-to-view matrix
    // (column convention: x right, y up, z forward) and projection scales (negative: without perspective).
    bool SetSceneDepthForTest(const TArray<float>& depth, int32 width, int32 height, const FMatrix& worldToView, float p00, float p11);
    // Tests (W6-2): topology `index`'s counters (points, segments; 4..7 the draw arguments) and its
    // first `pointCount` built points (3 float4 each: position + width, color, u / along / strip).
    int32 GetTopologyCount() const;
    bool ReadTopologyForTest(int32 index, int32 pointCount, TArray<uint32>& counters, TArray<FVector4f>& points, FString& report);
    // Tests (#140): records publish `index`'s snapshot from the current buffers (no readback), then copies its region and
    // the inputs it read: the particles (capacity, with every row), or the topology's points (point capacity x 12
    // floats), segments (point capacity words) and the 8 shared counters.
    bool ReadPointSetPublishForTest(int32 index, TArray<uint32>& region, TArray<uint8>& particles, TArray<FVector4f>& points,
        TArray<uint32>& segments, TArray<uint32>& counters, FString& report);
    bool VerifyFluid2DReadback(TArray<FLinearColor>& pixels, FString& report);
    bool VerifyFluid2DSettings(uint32 width, uint32 height, uint32 pressureIterations);
    bool VerifyFluid2DPresentation(const FMatrix44f& localToWorld, bool visible);
    // Tests (Fluid 3D): the Published buffer (cells x 2 float4: velocity + density, then
    // temperature, smoke, water fraction), and the volume drawn into a 128x128 target by a camera
    // that looks at the domain box (pixels with colour or alpha are counted; halves: the green of its left and right half).
    bool ReadFluid3DForTest(TArray<FVector4f>& published, FIntVector& grid, FString& report);
    bool VerifyFluid3DFramebuffer(int32& coveredPixels, float& orthographicDifference, FString& report, FVector2D* halves = nullptr,
        const TCHAR* picture = nullptr); // picture: the name of a test capture
    // Tests (Fluid 2D): the Velocity and Dye cell buffers (index x + W * y).
    bool ReadFluid2DForTest(TArray<FVector4f>& velocity, TArray<FVector4f>& dye, FIntPoint& grid, FString& report);
    // Tests (W6-3): how many World Field points the newest ConsumeFieldPoints returned, and how many reads returned some.
    int32 GetLastFieldPointCount() const { return LastFieldPointCount; }
    int32 GetFieldPointDeliveries() const { return FieldPointDeliveries; }
    int32 GetFluidFieldDeliveries() const { return FluidFieldDeliveries; }
    float GetLastFluidFieldSpeed() const { return LastFluidFieldSpeed; }
    const TArray<double>& GetLastFieldPoints() const { return LastFieldPoints; }
#endif

    virtual void BeginDestroy() override;

private:
    bool bQualityStopped = false; // #231
    void InvalidateParticleScope();
#if WITH_DEV_AUTOMATION_TESTS
    friend class FLiberaGpuScopeLifetimeTest;
    friend class FLiberaGpuDefaultEmitterRendererTest;
    friend class FLiberaGpuFluid2DExecutionTest;
    friend class FLiberaGpuFluid2DVorticityTest;
    friend class FLiberaGpuFluid2DModelsTest;
#endif
    UPROPERTY(Transient)
    TArray<TObjectPtr<ULiberaFluidOutputTexture>> FluidOutputTextures;
    TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe> State;
    uint32 RenderViewToken = 0;
    TArray<uint32> LodTokens;
    TSharedPtr<FLiberaGpuFluid2DConfiguration, ESPMode::ThreadSafe> FluidConfiguration;
    TSharedPtr<FLiberaGpuFluid3DConfiguration, ESPMode::ThreadSafe> Fluid3DConfiguration;
    TSharedPtr<FLiberaGpuViewExtension, ESPMode::ThreadSafe> ViewExtension;
    TSharedPtr<FStreamableHandle> LoadHandle;
    TWeakObjectPtr<AActor> Owner;
    uint64 LoadGeneration = 0;
    liberafx::gpu_spawn::SpawnClock Births; // #574: how many are born in each step, and in which slots
    double Elapsed = 0;
    double DynamicSpawnRate = -1;
    // #109: the live quality tier + 1 for the gpu-particle QualityTier constant (0 = not provided).
    uint32 QualityTier = 0;
    FVector2f Finish = FVector2f::ZeroVector;
    std::array<float, liberafx::ScopeClock::kLbShared> Clock{}; // #562: ScopeClock::shared
    TOptional<double> ScopeAge; // of SetScope; without a scope the program's own time counts
    bool bEventSpawnEnded = false;
    TSharedPtr<std::atomic<uint64>, ESPMode::ThreadSafe> EventSpawnDrops;
    int32 LastFieldPointCount = 0;
    int32 FieldPointDeliveries = 0;
    int32 FluidFieldDeliveries = 0;
    int32 ParticleFieldDeliveries = 0;
    float LastFluidFieldSpeed = 0;
    TArray<double> LastFieldPoints;
    FMatrix44f DrawTransform = FMatrix44f::Identity;
    FMatrix44f EmitterTransform = FMatrix44f::Identity;
    // #182: the Emitter Matrix of the previous step, for the Emitter Delta Matrix (identity on the first step).
    FMatrix44f PreviousEmitterTransform = FMatrix44f::Identity;
    bool bHasPreviousEmitterTransform = false;
    FLiberaGpuEffectValues EffectValues;
    TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe> WorldFieldData;
    // #479: by topology draw, the last edges and the same as the kernels read them.
    TMap<int32, std::shared_ptr<const liberafx::point_set::SurfaceEdges>> TopologyEdges;
    TMap<int32, TSharedPtr<const FLiberaGpuTopologySurface, ESPMode::ThreadSafe>> TopologySurfaces;
    // #140: the GPU Point Set sources of this runtime's scope (SetPointSetScope), passed to each step.
    TArray<TSharedPtr<FLiberaGpuPointSetPublish, ESPMode::ThreadSafe>> PointSetInstalls;
    // #175: each decal step's readback ring (LiberaGpuDecalRows.cpp), made by its first RequestDecalRows.
    TMap<FString, TSharedPtr<FLiberaGpuDecalReadback, ESPMode::ThreadSafe>> DecalReadbacks;
    TMap<FString, LiberaFakeLights::FRowSourceRef> LightSources; // of State
    TArray<int32> PointSetHandOffs;
    FMatrix44f AuthoredDrawTransform = FMatrix44f::Identity;
    bool bHasDrawTransform = false;
    bool bDrawsWater = false; // #470: counted in RemoveWater
    bool bCanonicalSimulation = false;
    bool bHasRenderBasis = false;
    liberafx::CoordinateBasis RenderBasis{};
    FMatrix44f RenderEffectToHost = FMatrix44f::Identity;
    // #162: the host draw transform of an unconnected Draw Matrix (identity in effect space): the basis, or identity
    // without one.
    FMatrix44f UnconnectedDrawTransform() const { return bHasRenderBasis ? RenderEffectToHost : FMatrix44f::Identity; }
    // #162: the owner actor's location in the simulation's space: effect space (metres) under a render basis, the
    // host location without one; zero for a canonical simulation.
    bool EmitterAnchor(FVector3f& anchor) const;
    FVector HostOrigin = FVector::ZeroVector;
    FVector EffectOrigin = FVector::ZeroVector;
    TMap<FString, TWeakPtr<FLiberaGpuState, ESPMode::ThreadSafe>> GeneratedTextureSources;
    // #341: GetTopologyValues, by topology.
    UPROPERTY(Transient)
    TArray<TObjectPtr<UTextureRenderTarget2D>> TopologyValues;
};
