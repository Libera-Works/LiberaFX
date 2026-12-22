#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "LiberaRuntimeTypes.h"
#include "LiberaTopologySettings.h"
#include <memory>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "LiberaSpawnableComponent.generated.h"

namespace liberafx { namespace post_process { struct Entry; } }
namespace liberafx { enum class Result : std::uint8_t; class SpawnableHost; struct SpawnableHostOptions; enum class StatisticsCounter : std::uint32_t; class SpawnableHostPool; struct SpawnableScope; struct CpuParticleSnapshot; struct CpuParticleTiming; struct CoordinateBasis; struct EffectFinishState; struct SpawnablePackage; struct RenderParticle; namespace point_set { class PointSet; } namespace host { struct ParameterDeltaUpdate; class FrameInputs; } namespace ribbon_adapter { struct Definition; } }
class ULiberaSpawnableAsset;
class ULiberaLibraryAsset;
struct FStreamableHandle;
class UCameraComponent;
class USceneComponent;
class UMaterialInterface;
class UStaticMesh;
class UWorld;
class FLiberaSpawnableRenderState;
class FLiberaSpawnableDebugState;
class FLiberaSkeletalPoseRuntime;
struct LiberaParticleMaterialValues;

// Keep deletion of these private runtime types out of the UHT-generated
// vtable-helper translation unit, where only forward declarations are visible.
struct FLiberaSpawnableHostDeleter
{
    std::shared_ptr<liberafx::SpawnableHostPool> Pool;
    uint32 LeaseSlot = UINT32_MAX;
    uint64 LeaseGeneration = 0;
    void operator()(liberafx::SpawnableHost* value) const;
};

struct FLiberaSpawnableRenderStateDeleter
{
    void operator()(FLiberaSpawnableRenderState* value) const;
};

struct FLiberaSpawnableDebugStateDeleter
{
    void operator()(FLiberaSpawnableDebugState* value) const;
};

struct FLiberaSkeletalPoseRuntimeDeleter
{
    void operator()(FLiberaSkeletalPoseRuntime* value) const;
};

struct FLiberaFrameInputsDeleter
{
    void operator()(liberafx::host::FrameInputs* value) const;
};

using FLiberaSpawnableHostPtr = TUniquePtr<liberafx::SpawnableHost, FLiberaSpawnableHostDeleter>;
using FLiberaSpawnableRenderStatePtr = TUniquePtr<FLiberaSpawnableRenderState, FLiberaSpawnableRenderStateDeleter>;
using FLiberaSpawnableDebugStatePtr = TUniquePtr<FLiberaSpawnableDebugState, FLiberaSpawnableDebugStateDeleter>;
using FLiberaSkeletalPoseRuntimePtr = TUniquePtr<FLiberaSkeletalPoseRuntime, FLiberaSkeletalPoseRuntimeDeleter>;
using FLiberaFrameInputsPtr = TUniquePtr<liberafx::host::FrameInputs, FLiberaFrameInputsDeleter>;

USTRUCT(BlueprintType)
struct FLiberaSpawnableAssetBinding
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    FString Identity;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    TObjectPtr<UObject> Asset;
};

// #103 Engine Mesh Point Sets: a Static Mesh's vertices and triangles, read in the editor and
// saved with the component so cooked builds need no CPU access to the mesh. Mesh space; 18
// floats a vertex (position, normal, tangent + sign, UV0, UV1, color).
USTRUCT()
struct FLiberaPointSetMeshBake
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, Category = "Libera Runtime")
    FString Identity;

    UPROPERTY()
    TArray<float> Vertices;

    UPROPERTY()
    TArray<uint32> Indices;

    // Skeletal meshes (#103 phase 5): four reference-skeleton bone indices and weights per vertex.
    UPROPERTY()
    TArray<uint16> Bones;

    UPROPERTY()
    TArray<float> Weights;

    UPROPERTY()
    int32 BoneCount = 0;

    // Reference-skeleton bone names, in bone order (bone groups in Point Set Weight).
    UPROPERTY()
    TArray<FString> BoneNames;

    // Morph targets (in the mesh's order, at most 256): 6 floats a vertex a morph (position delta, normal delta).
    UPROPERTY()
    TArray<float> Morphs;

    UPROPERTY()
    int32 MorphCount = 0;

    // Sections (#101): the first triangle of each mesh section, and its material slot name (Point Set Weight Sections).
    UPROPERTY()
    TArray<uint32> SectionFirst;

    UPROPERTY()
    TArray<FString> SectionNames;
};

// #102 Point Texture (docs/design/morph-colors.md): a texture's pixels as Point Attributes read them, read in the
// editor from the texture's source and saved with the component, so cooked builds need no source data.
// RGBA8, rows top first (UV v = 0 at the top), at most 2048 a side.
USTRUCT()
struct FLiberaPointSetTextureBake
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, Category = "Libera Runtime")
    FString Identity;

    UPROPERTY()
    int32 Width = 0;

    UPROPERTY()
    int32 Height = 0;

    UPROPERTY()
    bool bSRGB = true;

    UPROPERTY()
    TArray<uint8> Pixels;
};

// A Skeletal Mesh Point Set bound to the skinned mesh component whose pose it follows.
struct FLiberaPointSetSkinBinding
{
    FString Identity;
    TWeakObjectPtr<class USkinnedMeshComponent> Mesh;
    int32 BoneCount = 0;
    int32 MorphCount = 0;
};

// #105 Engine Spline Point Sets: the Spline Components that fill a slot the effect names, in order
// (spline 0, 1, …). A slot with no entry uses the Spline Components of the owning actor, in order.
USTRUCT(BlueprintType)
struct FLiberaPointSetSplineSlot
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    FString Slot = TEXT("Spline");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    TArray<TObjectPtr<class USplineComponent>> Splines;
};

// #105 External Points: what the game last gave a slot (SetPointSetPoints), owner space.
struct FLiberaPointSetPointsSlot
{
    FString Slot;
    TArray<float> Vertices;
    bool bDirty = true;
};

USTRUCT(BlueprintType)
struct FLiberaCpuParticleEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|CPU Particles")
    FGuid SystemId;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|CPU Particles")
    FGuid NodeId;

    // Decimal string preserves the full unsigned native ID in Blueprint.
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|CPU Particles")
    FString ParticleId;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|CPU Particles")
    double Time = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|CPU Particles")
    FVector4 Values = FVector4(0, 0, 0, 0);

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|CPU Particles")
    int32 Kind = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|CPU Particles")
    int32 Width = 0;
};

/** One ordinary Draw as the native renderer submits it (for inspection and tests). */
struct FLiberaNativeDrawInfo
{
    FGuid DrawId;
    FGuid ContainerId;
    int64 InstanceId = 0;
    UStaticMesh* Mesh = nullptr;
    /** The Draw's material instances, by slot. */
    TArray<UMaterialInterface*> Materials;
    /** Host space, relative to the owner's root component. */
    FTransform LocalTransform;
    FTransform WorldTransform;
    /** Translucent layer order (Sprite Composition draw order). */
    int32 TranslucentSortPriority = 0;
    /** Drawn as one instance of a shared opaque batch rather than by its own primitive. */
    bool bBatched = false;
    /** The renderer has created the primitive's scene proxy. */
    bool bHasSceneProxy = false;
    /** #285 stage 2, a CPU Model Renderer: how it draws: instanced-gpu (the GPU chain writes the instances) or
        instanced-cpu (no GPU form). Empty for other draws. */
    FString Route;
};

/** One native scene primitive's draw order and bounds as the scene got them (#130, #133; inspection and tests). */
struct FLiberaNativePrimitiveSortInfo
{
    /** cpuSprite, cpuModel, cpuMetaball, directDraw, ribbon, gpuSprite, gpuModel, gpuMetaball or proceduralModel. */
    FString Kind;
    FGuid RendererId;
    /** The bounds the scene sorts and culls with (centred on the anchor for a sorted Framebuffer draw). */
    FBoxSphereBounds SceneBounds;
    /** The bounds of the drawn geometry as measured (GPU draws: the whole world). */
    FBoxSphereBounds MeasuredBounds;
    int32 SortPriority = 0;
    float SortDistanceOffset = 0;
    bool bHasProxy = false;
    /** An instanced draw's custom data floats per instance (#300: up to its last material parameter); 0 for others. */
    int32 CustomDataFloats = 0;
    /** #135: drawn, unseen (built within the grace frames) or "skipped (not visible)" in the last frame. */
    FString Visibility;
    /** #135: frames the renderer card's render data was built / skipped because the engine did not draw it. */
    int64 BuiltFrames = 0;
    int64 SkippedFrames = 0;
};

UCLASS(HideDropdown, ClassGroup = (Effects), meta = (DisplayName = "Libera Spawnable (Internal)"))
class LIBERARUNTIMEFORUNREAL_API ULiberaSpawnableComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    void ClearPreviewDebugDraw();
    bool IsPreviewDebugDrawSuppressed() const { return bSuppressPreviewDebugDraw; }
    ULiberaSpawnableComponent();
    static bool EnsureProceduralMaterialMasters(FString& error);
    // Effect-space axes expressed in host axes: +X=1, +Y=2, +Z=3, with optional sign.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Coordinates")
    FIntVector EffectAxes = FIntVector(2, 3, 1);

    // #209: the scene component whose world transform is the owner (Owner Matrix, re-attachment, bounds anchor, Engine
    // Spline space). The Libera Effect that plays this spawnable sets itself here; when it is the actor's root or
    // attached (to a component, socket or bone) it is the owner, else the actor's root is, as before.
    TWeakObjectPtr<const USceneComponent> PlacementSource;
    const USceneComponent* OwnerPlacement() const;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Coordinates", meta = (ClampMin = "0.000000001"))
    double HostUnitsPerMetre = 100;

    // Effect axes and units to host axes and units (no translation). #144 stage 5: effect values are relative to the
    // instance origin O, so this maps relative values and directions; EffectToWorldMatrix places them.
    FMatrix EffectToHostMatrix() const;
    // EffectToHostMatrix followed by the translation O (host coordinates, double): effect values to the host world.
    FMatrix EffectToWorldMatrix() const;
    // The instance origin O in host coordinates (zero until the host fixes it).
    FVector EffectOriginHost() const;
    // #146: the tier the host's quality nodes read (the game's, else the project's default tier baked into the
    // package); -1 when neither (High). GPU Scalability reads the same.
    int32 HostQualityTier() const;
    // #290: what the effect's Finish State nodes read, as of the last advance (not finishing without a host).
    liberafx::EffectFinishState HostFinishState() const;
    // O in effect coordinates (metres, effect axes), for Core conversions that take an effect origin.
    FVector EffectOrigin() const;
    liberafx::CoordinateBasis EffectCoordinateBasis() const;
    virtual ~ULiberaSpawnableComponent() override;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<ULiberaSpawnableAsset> Package;



    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Rendering")
    TArray<FLiberaSpawnableAssetBinding> AssetBindings;

    // Engine Mesh Point Sets (#103), baked from the bound Static Meshes whenever the effect plays in the
    // editor (or with Bake Point Set Meshes). Cooked builds read these when a mesh has no CPU access.
    UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Libera Runtime|Rendering")
    TArray<FLiberaPointSetMeshBake> PointSetMeshBakes;

    // Engine Textures read by Point Texture nodes (#102), baked from the bound textures whenever the effect plays in
    // the editor (or with Bake Point Set Meshes). Cooked builds read these.
    UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Libera Runtime|Rendering")
    TArray<FLiberaPointSetTextureBake> PointSetTextureBakes;

    // Engine Spline Point Sets (#105): which Spline Components fill each slot. Splines are sent relative to this
    // component's owner and resent whenever they change, so moving splines work.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Point Sets")
    TArray<FLiberaPointSetSplineSlot> SplineSlots;

    // External Points (#105): gives a slot the game's points (world positions; colors optional, one per point).
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Point Sets")
    void SetPointSetPoints(const FString& Slot, const TArray<FVector>& Positions, const TArray<FLinearColor>& Colors);

#if WITH_EDITOR
    // Plays the effect once to learn which Engine Meshes (#103) and Point Texture textures (#102) it needs, and bakes them.
    UFUNCTION(CallInEditor, Category = "Libera Runtime|Rendering")
    void BakePointSetMeshes();
#endif

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Rendering", meta = (ClampMin = "0.0"))
    float GpuSpawnPerSecond = 100;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FString LastError;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    bool bAutoPlay = true;

    /** #135: skip building render data of renderer cards the engine did not draw for 2 frames (the simulation keeps
        running). Off = always build (debugging). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Rendering")
    bool bSkipUnseenDraws = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime", meta = (ClampMin = "0.0"))
    double PlayRate = 1;

    /** #213: this placed effect's instance seed (0 to 4294967295): the same seed plays the same random values, CPU and
        GPU particles alike. The effect's Fixed Seed, when it has one, wins. Change it with SetSeed before Play. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime", meta = (ClampMin = "0", ClampMax = "4294967295"))
    int64 Seed = 0;

    /** #289: this effect's game tags (the team's rules, e.g. Battle.Enemy), added to the asset's Game Tags when it
        starts playing. ULiberaGameTagsLibrary acts on effects by these tags. Applies from the next Play. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Game Tags")
    TArray<FString> GameTags;

    /** #289 time source: advance by the world's real (undilated) delta instead of the game delta (Global Time
        Dilation x the owner's Custom Time Dilation), and keep advancing while the game is paused (the component then
        ticks even when paused). Off, the effect stands still while paused (still drawn) unless the engine's own Tick
        Even When Paused flag (Component Tick) is on. Applies from the next Play. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Time")
    bool bUseRealTime = false;

    /** #289: the native instance, playing or paused (null when stopped or finished), for game-tag operations. */
    liberafx::SpawnableHost* GetGameTagHost() const;

    UPROPERTY()
    TObjectPtr<UCameraComponent> EffectCameraOverride;

    /** #94: the camera for the "Menu" view (for example a screen-locked orthographic camera that draws the menu). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Camera Views")
    TObjectPtr<UCameraComponent> MenuCamera;

    /** #94: a view moving farther than this (metres) in one frame reports Cut (besides the player camera's own cuts). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Camera Views", meta = (ClampMin = "0"))
    double CameraCutDistance = 10;

    /** #94: supplies the camera for a named view (None removes it). "Game" is the player's camera, "Menu" uses MenuCamera. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Camera Views")
    void SetCameraView(const FString& View, UCameraComponent* Camera);

    UPROPERTY(Transient)
    TMap<FString, TObjectPtr<UCameraComponent>> CameraViews;

    /** #128 Owner Discontinuity: the owner's root got another attach parent or socket since the last frame -> Kind -1. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity")
    bool bDetectReattach = true;

    /** #128: the owner moved farther than this (metres) in one frame -> Kind -2. 0 = off. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity", meta = (ClampMin = "0"))
    float TeleportDistance = 0;

    /** #128: the Game view reported a camera cut (see CameraCutDistance) -> Kind -3, Previous / New = the camera
        before and after the cut. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity")
    bool bDetectCameraCut = true;

    /** #128: tells the effect its owner jumped from Previous to New (world transforms). Kind is the game's own value
        (negative values are clamped to 0). Published on the next frame; several reports in one frame keep the first
        Previous and the latest New and Kind. */
    UFUNCTION(BlueprintCallable, Category = "Libera|Owner Discontinuity")
    void ReportOwnerDiscontinuity(const FTransform& Previous, const FTransform& New, int32 Kind);

    /** #128: ReportOwnerDiscontinuity from the owner transform last published to the effect to the current one. */
    UFUNCTION(BlueprintCallable, Category = "Libera|Owner Discontinuity")
    void ReportOwnerJump(int32 Kind);

    /** #139: samples the cameras and the owner; Core (liberafx/engine/Host/LbFrameInputs.h) decides cuts and discontinuities and
     * writes the camera views, Owner Matrix and the reserved Owner Discontinuity properties. Once per frame.
     */
    liberafx::Result PublishFrameInputs(liberafx::SpawnableHost& host);

    /** A lower limit for the live instances of one Spawnable Group (#376). 0 uses the runtime's own limit, the highest. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime", meta = (ClampMin = "0"))
    int32 MaxActivePerTemplate = 0;

    /** The bytes the live instances of one Spawnable Group may use (#376). 0 uses the runtime's own limit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime", meta = (ClampMin = "0"))
    int64 MemoryBudgetBytesPerTemplate = 0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime", meta = (ClampMin = "1"))
    int32 EventCapacity = 128;

    // #88: where this effect's CPU particle topologies are built (applies from the next Play).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance")
    ELiberaTopologyBackendChoice TopologyBackend = ELiberaTopologyBackendChoice::ProjectDefault;
    // The backend the playing host was created with (Parent when nothing plays).
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Performance")
    ELiberaTopologyBackend GetTopologyBackendInUse() const;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance")
    bool bUsePreparedHosts = true;
    // #153: hosts prepared while loading. The pool grows in chunks of this size while every host is in use, up to
    // the profile's preparedHostPool (default 1024) and preparedPoolMemoryMiB.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance", meta = (ClampMin = "1", ClampMax = "1024"))
    int32 PreparedHostCapacity = 16;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance", meta = (ClampMin = "1", ClampMax = "16"))
    int32 PreparationWorkers = 4;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance")
    bool bUseSharedSimulation = true;
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int32 LastSimulationBatchSize = 0;
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Performance")
    bool UsesPreparedStorage() const;
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Performance")
    ELiberaRuntimeResult PrewarmEffect();

    bool SharedFrameIsCurrent(liberafx::SpawnableHost* host, uint64 generation) const;
    void CompleteSharedFrame(liberafx::SpawnableHost* host, uint64 generation, double delta, uint8 result, int32 batchSize = 1);
    /** #256: after the shared advance and before CompleteSharedFrame, on any thread (the shared effect world runs every
        component's at once on the game's threads): reads and packs the render data that needs no engine object. Touches
        only this component's host and render state; does nothing when the frame is not current. */
    void PrepareSharedRender(liberafx::SpawnableHost* host, uint64 generation);
    /** #256: the host the render state reads (game thread, or the shared prepare above). */
    liberafx::SpawnableHost* RenderHost() const;
    /** #112: appends this effect's Post Process Screens as seen by one camera (Unreal world, columns Right, Up,
        Forward, Position; Projection: the host projection of LiberaCameraProjection.h, #124). False when nothing plays. */
    /** #128: whether View draws the effect root's Render View (its post process takes part in that view). */
    bool DrawsRootRenderView(const class FSceneView& View) const;
    /** #128: the Render View the effect root draws into (Game before the package is prepared). */
    FName GetRootRenderView() const;
    bool CollectPostProcess(const double CameraToWorld[16], const double Projection[4],
        TArray<liberafx::post_process::Entry>& Out) const;
    /** Broadcast after a shared simulation frame for this component completes (game thread). */
    FSimpleMulticastDelegate OnSharedFrameCompleted;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime", meta = (ClampMin = "1"))
    int32 InstructionBudget = 10000;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    double TimeSeconds = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    double RealTimeSeconds = 0;
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult SetTimeScale(double ratio);
    /** #213: sets Seed (applies to the playing effect too; particles already born keep their Seeds). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult SetSeed(int64 NewSeed);
    /** #213: the instance seed in use: the effect's Fixed Seed, else Seed. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime")
    int64 GetInstanceSeed() const;

    ELiberaRuntimeResult SetNodeParameter(const FGuid& containerId, const FGuid& nodeId,
        uint32 inputSlot, uint32 component, bool isInt32, int32 intValue, double floatValue);
    ELiberaRuntimeResult SetNodeParameters(const liberafx::host::ParameterDeltaUpdate* updates,
        std::size_t updateCount);

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bIsPlaying = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bRootFinished = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    ELiberaRuntimeResult LastResult = ELiberaRuntimeResult::NotReady;

    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaSpawnableHostEvent OnHostEvent;

    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaGameIoEvent OnGameIoEvent;

    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaSpawnableRuntimeError OnRuntimeError;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Play(bool bRestart = true);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    void Pause();

    // The soft end: emission stops, Owner Destroy reaches the live instances, and once everything has ended On Destroy
    // fires and the effect is finished. Seconds (effect time) is the latest end from now, 0 = now; negative = no limit.
    // Stop is another operation: at once, without Owner Destroy or On Destroy.
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Finish(float seconds = -1.0f);

    // Force never dispatches natural Destroy or an automatic End phase.
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ForceTerminate();

    // InstanceId is an opaque 64-bit identity; preserve event bits, including sign.
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ForceTerminateChild(FGuid containerId, int64 instanceId);

    // User-authored signal entry; this notification does not select End policy.
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Signals")
    ELiberaRuntimeResult NotifyEndRequest(FGuid userSignalNodeId);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Signals")
    ELiberaRuntimeResult NotifyChildEndRequest(FGuid containerId, int64 instanceId, FGuid userSignalNodeId);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Stop();

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Signals")
    ELiberaRuntimeResult DispatchSignal(FGuid nodeId);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignal(const FString& name);

    /** #196 fires an Input Signal that carries a value: 1, 2, 3, 4 or 16 values as they are (effect space, colours,
        numbers). Two firings in one frame each keep their own value. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalWithValues(const FString& name, const TArray<double>& values);

    /** #196 fires a Float signal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalWithFloat(const FString& name, double value);

    /** #196 fires a Color signal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalWithColor(const FString& name, FLinearColor color);

    /** #196 fires a Vector3 or World Position signal with a world location (cm): the effect reads metres, Y up. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalAtLocation(const FString& name, FVector location);

    /** #196 fires a Matrix signal with a transform, converted like the Owner Matrix. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSignalWithTransform(const FString& name, const FTransform& transform);

    /** #196 fires a signal with a value in Unreal coordinates (cm, Z up), converted like SetGameSpatialProperty:
        3 values for Position, Vector and Direction; 16 (row-major) for Transform. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult FireGameSpatialSignal(const FString& name, ELiberaSpatialValueKind kind,
        const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameProperty(const FString& name, const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameBoolProperty(const FString& name, bool value);

    /** #162 a Game I/O value in Unreal space (cm, Z up), converted into the effect's space (metres, Y up) with this
        component's coordinate basis, like the Owner Matrix. SetGameProperty passes values unchanged. Values: 3 for
        Position, Vector and Direction; 16 (row-major) for Transform. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameSpatialProperty(const FString& name, ELiberaSpatialValueKind kind,
        const TArray<double>& values);

    /** #162 a world location (cm) as a Position (World Position, Spawn Input positions): converted to metres, Y up. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameLocationProperty(const FString& name, FVector location);

    /** #162 a transform (location, rotation, scale) as a Transform (Spawn Input matrices): converted like Owner Matrix. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetGameTransformProperty(const FString& name, const FTransform& transform);

    /** #162 the other way: a value the effect hands out (an Output Property's values, ReadRootValue) is in effect space
        (metres, Y up, relative to the effect's origin). This gives it in Unreal world coordinates (cm, Z up) with this
        component's basis: Position and Transform also get the origin back; Vector and Direction only turn (Vector
        scales). 3 values (16 row-major for Transform). Numbers that are not positions or directions need nothing. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult ConvertEffectToWorld(ELiberaSpatialValueKind kind, const TArray<double>& effectValues,
        TArray<double>& worldValues) const;

    /** #162 an effect-space position (metres, Y up, relative to the effect's origin) as an Unreal world location (cm). */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Game I/O")
    FVector EffectLocationToWorld(FVector effectLocation) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId, const FString& name);

    /** #196 an Instance Input Signal with a value, as it is (effect space, colours, numbers). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, const TArray<double>& values);

    /** #196 an Instance Input Signal with a value in Unreal coordinates, converted like FireGameSpatialSignal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, ELiberaSpatialValueKind kind, const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetOwnerMatrix(const TArray<double>& values);

    /** #144 stage 5: the effect's origin O (world position, engine units) for the next start, instead of the owner's
     *  position. Call it before Play; it applies to effects that read Owner Matrix (others keep O at the world origin)
     *  and stays until ClearEffectOrigin. Inside the effect positions are relative to O. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Placement")
    void SetEffectOrigin(FVector WorldPosition);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Placement")
    void ClearEffectOrigin();

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ReadRootValue(FGuid nodeId, FVector4& value, int32& componentCount) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
        FVector4& value, int32& componentCount) const;

    // Effect time after which the scope creates no new particles (+inf while open).
    // An invalid container reads the root scope.
    ELiberaRuntimeResult ReadScopeEmissionEnd(FGuid containerId, int64 instanceId, double& endTime) const;
    // #139: the GPU births of one scope for the step (stepStart, now] (Core's host::scopeEmissionWindow: a released
    // child has ended).
    // #262 (instance-matrix.md): a Spawnable instance's anchor, its Instance Matrix translation in host world (the
    // effect's world origin when its pin is unconnected). False without a host or for an unknown instance.
    bool ReadInstanceAnchor(FGuid containerId, int64 instanceId, FVector& position) const;
    ELiberaRuntimeResult ReadScopeEmissionWindow(FGuid containerId, int64 instanceId, double stepStart, double scopeStart,
        double now, bool& bOpen, double& seconds) const;
    // #147 (docs/design/time-determinism.md, "Fixed step"): a fixed-step effect's step (0 = none) and how many steps the
    // last advance ran. The GPU programs are dispatched once per step, each with the inputs that step recorded
    // (WatchFixedStepValue once per node, then ReadFixedStepValue for step 0 .. steps - 1).
    double ReadFixedStep(int32& steps) const;
    ELiberaRuntimeResult WatchFixedStepValue(FGuid nodeId);
    // The effect time at the end of step (the step's simulation time; exact, from Core's tick clock).
    ELiberaRuntimeResult ReadFixedStepTime(int32 step, double& time) const;
    ELiberaRuntimeResult ReadFixedStepValue(FGuid containerId, int64 instanceId, FGuid nodeId, int32 step, FVector4& value,
        int32& componentCount) const;
    // #250: the alpha a fixed-step effect that interpolates draws its GPU particles by (between the step before the last
    // and the last step), or -1: draw the last step (no fixed step, interpolation off, no host).
    float ReadRenderBlend() const;
    // #250: turns the host's render interpolation on or off (default kLbRenderInterpolationDefault); C++ only, for
    // tests and games that want the last step drawn.
    ELiberaRuntimeResult SetRenderInterpolation(bool bOn);
    // C++ only, read-only: the generation of the current Host (or private
    // CPU Ribbon Consumer). Render states pin it to reject stale boundaries.
    uint64 GetRenderHostGeneration() const { return HostGeneration; }
    ELiberaRuntimeResult ReadCpuParticleCount(FGuid systemId, uint32& count) const;
    ELiberaRuntimeResult PopCpuParticleEvent(FLiberaCpuParticleEvent& particleEvent, bool& hasEvent);
    ELiberaRuntimeResult PopScopedCpuParticleEvent(FGuid containerId, int64 instanceId,
        FLiberaCpuParticleEvent& particleEvent, bool& hasEvent);
    ELiberaRuntimeResult ReadCpuParticleCount(FGuid containerId, int64 instanceId,
        FGuid systemId, uint32& count) const;
    ELiberaRuntimeResult ReadCpuParticleTiming(FGuid containerId, int64 instanceId,
        FGuid systemId, SIZE_T index, double& age, double& life) const;
    ELiberaRuntimeResult ReadCpuParticleBatch(FGuid containerId, int64 instanceId, FGuid systemId,
        SIZE_T first, liberafx::CpuParticleSnapshot* snapshots, liberafx::CpuParticleTiming* timings,
        SIZE_T capacity, SIZE_T& written) const;
    // Field topology (W4): what Field `field` (index in the effect's Field table) captured, in capture order.
    // W6-1: the scope's World Field bindings packed for GPU particles; empty when none read a Field.
    // Valid until the next native advance. Bound in effect world: set each consumer's Draw Matrix in a copy
    // (liberafx/engine/Fields/LbWorldFieldPack.h) before uploading it (#92).
    ELiberaRuntimeResult ReadWorldFieldGpuData(FGuid containerId, int64 instanceId, const uint32*& words, int32& count) const;
    // #140 GPU Point Set sources: whether a CPU reader of the scope reads Point Set `set` (false when the scope has no CPU
    // world), and a read-back region (gpu_point_set::regionWords words) handed to the CPU readers from the next advance.
    ELiberaRuntimeResult ReadGpuPointSetReadBack(FGuid containerId, int64 instanceId, uint32 set, bool& wanted) const;
    ELiberaRuntimeResult SetGpuPointSet(FGuid containerId, int64 instanceId, uint32 set, const uint32* words, int32 count);
    // W6-3: GPU particle system `source` as a World Field source (points: effect-space xyz triples,
    // one id each). Empty tags remove it. Whether a Field took it in the last native advance.
    ELiberaRuntimeResult SetGpuFieldSource(uint32 source, const TArray<FString>& tags, const TArray<double>& points, const TArray<uint64>& ids);
    bool IsGpuFieldSourceCollected(uint32 source) const;
    // #231 (quality-lod.md §8.1): whether GPU Particle `nodeId` of a scope (invalid container: the root) is set to Stop
    // and off at the host's quality tier; the presentation then skips and clears it.
    bool IsGpuSystemStopped(FGuid containerId, FGuid nodeId) const;
    // Fluid Field (field-kinds.md §7.1): a tagged fluid's coarse grid (see SpawnableHost::setFluidFieldSource);
    // empty tags remove the source.
    ELiberaRuntimeResult SetFluidFieldSource(uint32 source, const TArray<FString>& tags, const double* domainToEffect,
        const double* boxMin, const double* boxSize, const uint32* dims, const float* cells);
    bool IsFluidFieldSourceCollected(uint32 source) const;
    // Particle Field (#120): GPU particle system grid `source` for Field table row `field` (see
    // SpawnableHost::setParticleFieldSource; dims: 3 counts, cells: 4 fixed-point words a cell); null cells remove it.
    ELiberaRuntimeResult SetParticleFieldSource(uint32 source, uint32 field, const uint32* dims, const uint32* cells);
    bool IsParticleFieldSourceCollected(uint32 source) const;
    // #92: the registered source's Draw Matrix (16 doubles, row-major, translation at 3/7/11, effect space;
    // null = identity): its points are captured into effect world through it.
    ELiberaRuntimeResult SetGpuFieldSourceDrawMatrix(uint32 source, const double* matrix);
    ELiberaRuntimeResult ReadCpuFieldBatch(FGuid containerId, int64 instanceId, int32 field,
        SIZE_T first, liberafx::CpuParticleSnapshot* snapshots, SIZE_T capacity, SIZE_T& written) const;
    // #341: the rows of particle values a CPU ribbon's Procedural Material reads (ribbon_adapter::readRibbonParticleValues).
    ELiberaRuntimeResult ReadRibbonParticleValues(FGuid containerId, int64 instanceId, const liberafx::ribbon_adapter::Definition& ribbon,
        uint32 first, float* rows, uint32 capacity, uint32& written) const;
    // #193: the links the Constraint of a CPU system (field -1) or of a Point Set (its field source) broke: two ids a link.
    ELiberaRuntimeResult ReadCpuBrokenLinks(FGuid containerId, int64 instanceId, FGuid systemId, int32 field,
        std::vector<uint64_t>& pairs) const;
    // #192: Point Set `index` of the scope as it is now (effect space; the copy shares its data), for a Procedural Model;
    // NotReady while it has no points.
    ELiberaRuntimeResult ReadPointSet(FGuid containerId, int64 instanceId, SIZE_T index, liberafx::point_set::PointSet& set) const;
    // Render Graph inputs (simulation space); custom receives customStride slots per particle.
    ELiberaRuntimeResult ReadCpuParticleRender(FGuid containerId, int64 instanceId, FGuid systemId,
        SIZE_T first, liberafx::RenderParticle* particles, SIZE_T capacity, SIZE_T& written,
        double* custom = nullptr, SIZE_T customStride = 0) const;
    ELiberaRuntimeResult ReadCpuParticleMaterialBatch(FGuid containerId, int64 instanceId, FGuid systemId,
        SIZE_T first, LiberaParticleMaterialValues* values, SIZE_T capacity, SIZE_T& written, const uint32* customSlots = nullptr) const;
    ELiberaRuntimeResult ReadCpuParticleMaterialCustom(FGuid containerId, int64 instanceId, FGuid systemId,
        SIZE_T first, const uint32* slots, SIZE_T slotCount, float* values, SIZE_T capacity, SIZE_T& written) const;
    ELiberaRuntimeResult ReadCpuParticleAt(FGuid containerId, int64 instanceId,
        FGuid systemId, SIZE_T index, uint64& particleId,
        double& positionX, double& positionY, double& positionZ,
        double& colorR, double& colorG, double& colorB, double& colorA,
        double& sizeX, double& sizeY) const;
    ELiberaRuntimeResult ReadCpuParticleAt(FGuid systemId, SIZE_T index, uint64& particleId,
        double& positionX, double& positionY, double& positionZ,
        double& colorR, double& colorG, double& colorB, double& colorA,
        double& sizeX, double& sizeY) const;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Rendering")
    int32 GetRenderObjectCount() const;

    // #141: true while this component plays a package the editor transferred for its asset (development builds).
    bool IsPlayingAssetOverride() const { return bPlayingAssetOverride; }

    // #100: the native effect instance a Libera Field Source names in Ignored Effects (null when not playing).
    const liberafx::SpawnableHost* GetNativeHostForFields() const { return NativeHost.Get(); }

    void GetNativeRenderSubmissionStats(int32& logicalRenderObjects, int32& nativePrimitives,
        int32& opaqueBatches, int32& cpuParticleBatches, int32& liveCpuParticles,
        int32& allocatedInstanceCapacity, uint64& submittedBytes) const;
    void UpdateOwnerPresentation();
    void GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const;
    /** #88 (tests): the particle-topology Ribbon renderers' vertices as floats, and how many updates ran on compute / CPU. */
    void GetTopologyRibbons(TArray<float>& vertices, int64& computeUpdates, int64& cpuUpdates, int32& lastFallback) const;
    void GetNativePrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const;
    /** #135: render data builds and skips (draws not rendered last frame) summed over every renderer card. */
    void GetDrawVisibility(int64& builtFrames, int64& skippedFrames, int32& skippingDraws) const;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Rendering")
    int32 GetGpuInstanceCount() const;

    /** #128 limits and costs: CPU time, particles, memory and every counter with the limit behind it
        (docs/site/limits-and-costs.md). False when nothing plays. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Performance")
    bool GetEffectStatistics(FLiberaEffectStatistics& Statistics) const;
    /** #263: the counters (LbStatistics.h ids, cumulative) and the per-frame limit of valued signal firings, without
        allocating in Core; what the editor connection sends as its "statistics" message. False when nothing plays. */
    bool ReadStatisticsCounters(TMap<FString, uint64>& Counters, uint32& SignalValuesPerFrame) const;
    /** #376: adds the Spawnable Groups that left new instances out, one entry per group and kind of limit. */
    void ReadGroupLimits(TArray<FLiberaGroupLimit>& Groups) const;

    /** #153 the prepared playback pools of this component's world: hosts, idle hosts, growth and estimated bytes.
        False outside a game world. Also in "stat LiberaFX". */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Performance")
    bool GetPreparedPoolStatistics(FLiberaPreparedPoolStatistics& Statistics) const;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Debugger")
    int64 GetDebuggerGeneration() const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Debugger")
    ELiberaRuntimeResult AttachExecutionDebugger(int64 generation, FGuid containerId, int64 instanceId, const FString& invitation);

    UFUNCTION(CallInEditor, Category = "Libera Runtime|Debugger")
    void AttachLocalDebugger();

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Libera Runtime|Debugger")
    void DetachExecutionDebugger();
    bool HasPendingDebugWork() const { return DebugJobPending(); }

#if WITH_EDITORONLY_DATA
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libera Runtime|Debugger")
    FString LocalDebuggerInvitation;
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libera Runtime|Debugger")
    FGuid DebugContainerId;
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libera Runtime|Debugger")
    int64 DebugInstanceId = 0;
#endif

    virtual void TickComponent(float deltaTime, ELevelTick tickType,
        FActorComponentTickFunction* tickFunction) override;
    // #103 phase 5: each Skeletal Mesh Point Set's current pose, before every step; #105 changed Engine Splines and
    // External Points too.
    liberafx::Result PublishPointSetPoses(liberafx::SpawnableHost& host) const;
    virtual void Deactivate() override;
    virtual void BeginDestroy() override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type endPlayReason) override;
    virtual void OnUnregister() override;
    virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
    // #196: kind -1 passes the values as they are; otherwise a liberafx::SpatialValueKind.
    ELiberaRuntimeResult FireGameSignalValue(const FString& name, const TArray<double>& values, int32 kind);
    ELiberaRuntimeResult FireInstanceSignalValue(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, const TArray<double>& values, int32 kind);
    // #144 stage 5: SetEffectOrigin, applied when a host is created (before the owner can fix O).
    bool bHasEffectOriginOverride = false;
    FVector EffectOriginOverride = FVector::ZeroVector;
    // Hard references on the component CDO keep the shipped masters in cooked builds.
    UPROPERTY()
    TArray<TObjectPtr<UMaterialInterface>> ProceduralMaterialMasters;
    // Keep SceneProxy's material and approved assets alive until primitive
    // removal has completed, even if public properties change during play.
    bool bSuppressPreviewDebugDraw = false;
    ELiberaRuntimeResult ForceTerminateScope(FGuid containerId, int64 instanceId, bool wholeEffect);
    ELiberaRuntimeResult NotifyEndRequestScope(FGuid containerId, int64 instanceId,
        FGuid userSignalNodeId, bool wholeEffect);
    ELiberaRuntimeResult Report(ELiberaRuntimeResult result);
    // #215/#244: the package bytes with every soft library slot bound to the asset's Soft Libraries. Starts loading the
    // bound library assets when they are not loaded (Play runs again once they are) and returns NotReady meanwhile.
    ELiberaRuntimeResult BindSoftLibraries(TConstArrayView<uint8> bytes, const liberafx::SpawnablePackage& package, TArray<uint8>& bound,
        bool bRestart);
    TSharedPtr<FStreamableHandle> SoftLibraryLoad;
    void CancelPendingPlay(); // #290: a Play that waits for that load
    UPROPERTY(Transient)
    TArray<TObjectPtr<ULiberaLibraryAsset>> LoadedLibraries;
    void DrainEvents();
    void ReleaseHost();
    // #289 (LiberaSpawnableComponentGameTags.cpp): creation game tags, the time source, and the release after a
    // game-tag Stop that killed the instance.
    // Also applies the time source: Use Real Time keeps the component ticking while the game is paused.
    liberafx::Result ApplyInstanceOptions(liberafx::SpawnableHost& host);
    float TimeSourceDelta(float deltaTime) const;
    friend class ULiberaGameTagsLibrary;
    // #103: gives the host every Engine Mesh its Point Sets need (bound mesh, or the baked copy).
    bool SupplyPointSetMeshes();
    bool SupplySkeletalPointSet(const FString& identity, const std::string& name);
    // #102: gives the host every Engine Texture its Point Attributes read (bound texture, or the baked copy).
    bool SupplyPointSetTextures();
    TArray<FLiberaPointSetSkinBinding> PointSetSkins;
    // #105: the knots last sent for each slot's splines (resent only when they change), and External Points.
    liberafx::Result PublishPointSetCurves(liberafx::SpawnableHost& host) const;
    mutable TMap<FString, TArray<float>> SentSplineKnots;
    mutable TArray<FLiberaPointSetPointsSlot> PointSetPoints;
    bool RefreshRendering();
    bool DebugJobPending() const;
    void TickDebugger(float deltaTime);
    void ReleaseDebugger();
    FLiberaSpawnableHostPtr NativeHost;
    FLiberaSpawnableRenderStatePtr RenderState;
    FLiberaSpawnableDebugStatePtr DebugState;
    FLiberaSkeletalPoseRuntimePtr SkeletalPoseState;
    uint64 DebugPackageIdentity = 0;
    uint64 HostGeneration = 0;
    bool bPlayingAssetOverride = false;
    uint16 ReportedDrops = 0; // #109/#128: counters (LbStatistics.h) already warned about for this component
    uint64 ReportedVisibilitySkips = 0;
    // #128 (LiberaSpawnableComponentStatistics.cpp): engine report to the host, once-per-counter warnings, stat group.
    void ReportStatistics(liberafx::SpawnableHost& host);
    // #376: the component's limits of a Spawnable Group; 0 keeps the runtime's own.
    void ApplyGroupLimits(liberafx::SpawnableHostOptions& options) const;
    bool WarnGroupLimit(const liberafx::SpawnableHost& host, liberafx::StatisticsCounter counter) const;
    bool bStopping = false;
    bool bSourceInitialAdvancePending = false;
    bool bForceTerminated = false;
    int32 EventDrainDepth = 0;
    TMap<FGuid, TSet<int64>> CancelledBatchScopes;
    // #128 / #139 Owner Discontinuity and camera views: Core's per-frame rules, reset for every new host.
    FTransform CurrentOwnerTransform() const;
    uint64 CurrentOwnerParentIdentity() const;
    FLiberaFrameInputsPtr FrameInputs;
    uint64 FrameInputsHostGeneration = 0;
};
