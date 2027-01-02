#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "LiberaRuntimeTypes.h"
#include "LiberaEffectTypes.h"
#include "LiberaTopologySettings.h"
#include "Templates/PimplPtr.h"
#include <cstddef>
#include <cstdint>

#include "LiberaEffectComponent.generated.h"

namespace liberafx { class SpawnableHost; enum class GameCallKind : std::uint8_t; }
namespace liberafx::host { struct ParameterDeltaUpdate; }
class FLiberaEffectPlay;
struct FLiberaGpuDrawBoxLog;
class UCameraComponent;
class USkinnedMeshComponent;

// #209: a scene component, so it attaches like the engine's own effect components: to a socket or bone with Setup
// Attachment, by dragging it onto a mesh in a Blueprint, or with Spawn Libera Effect Attached. When it is the actor's root
// or attached, its own world transform is the effect's owner (Owner Matrix); created at runtime and never attached, the
// actor's root is, as before.
class ADirectionalLight;

UCLASS(ClassGroup = (Effects), meta = (BlueprintSpawnableComponent, DisplayName = "Libera Effect"))
class LIBERARUNTIMEFORUNREAL_API ULiberaEffectComponent : public USceneComponent
{
    GENERATED_BODY()

public:
    void ClearPreviewDebugDraw();
    ULiberaEffectComponent();
    virtual ~ULiberaEffectComponent() override;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<ULiberaSpawnableAsset> Package;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Coordinates")
    FIntVector EffectAxes = FIntVector(2, 3, 1);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Coordinates", meta = (ClampMin = "0.000000001"))
    double HostUnitsPerMetre = 100;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Rendering")
    TArray<FLiberaSpawnableAssetBinding> AssetBindings;

    /** A lower limit for the live instances of one Spawnable Group (#376). 0 uses the runtime's own limit, the highest. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Limits", meta = (ClampMin = "0"))
    int32 MaxActivePerTemplate = 0;

    /** The bytes the live instances of one Spawnable Group may use (#376). 0 uses the runtime's own limit. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Limits", meta = (ClampMin = "0"))
    int64 MemoryBudgetBytesPerTemplate = 0;

    /** Why the last call or the effect failed, or what a Loading effect waits for. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FString LastError;

    /** #290 a Signal from the effect (an Output Signal; InstanceId is not 0 for one of a child instance). What
        SendSignal causes arrives with the next completed advance, never inside the call. */
    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaGameIoEvent OnSignal;

    /** #290 an Output Property has another value than in the advance before. */
    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaGameIoEvent OnPropertyChanged;

    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaError OnError;

    /** #290 once for each play, as its last event: after its Signals, and never from inside your own call. The effect may be
        played again or destroyed in it. An effect that repeats for ever does not send it by itself. Restart sends Stopped for the
        play that it ends. A component that is destroyed sends nothing. */
    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime")
    FOnLiberaFinished OnFinished;

    /** #290 what happens to this component when its effect is over; not when it plays again by then. For another actor than a
        Libera Effect use On Finished, or the actor's Auto Destroy When Finished. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    ELiberaWhenFinished WhenFinished = ELiberaWhenFinished::Nothing;

    virtual bool IsReadyForOwnerToAutoDestroy() const override { return IsOver() && !bPlayOpen; }

    /** C++ only: an instance was born or ended. */
    UPROPERTY()
    FOnLiberaSpawnableHostEvent OnHostEvent;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    bool bAutoPlay = true;

    /** How fast effect time runs: 1 as the engine, 0 stands still. Change it with SetTimeScale. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Time", meta = (ClampMin = "0.0"))
    double TimeScale = 1;

    /** Advances the effect's time by ratio x the engine's from the next frame (0 to 1000000). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Time")
    ELiberaRuntimeResult SetTimeScale(double ratio);

    /** #289 time source: advance by the world's real (undilated) delta instead of the game delta (Global Time
        Dilation x the owner's Custom Time Dilation), also while the game is paused. Off, the effect stands still while
        the game is paused (still drawn) unless Tick Even When Paused (Component Tick) is on. It may change while the effect plays. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetUseRealTime, Category = "Libera Runtime|Time")
    bool bUseRealTime = false;

    /** The time source, also of an effect that plays. While the game is paused only this call wakes one that was off. */
    UFUNCTION(BlueprintSetter)
    void SetUseRealTime(bool bOn);

    /** #416 (docs/design/game-seed.md): on, this placed effect plays with Seed, whatever Use Seed in the effect says: the same
        seed plays the same random values, CPU and GPU particles alike. It then takes none from Libera Random. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Random")
    bool bOverrideSeed = false;

    /** The instance seed with Override Seed (0 to 4294967295). Change it with SetSeed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Random", meta = (ClampMin = "0", ClampMax = "4294967295", EditCondition = "bOverrideSeed"))
    int64 Seed = 0;

    /** Sets Seed and turns Override Seed on. It reaches the playing effect too; particles already born keep their Seeds. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Random")
    ELiberaRuntimeResult SetSeed(int64 NewSeed);

    /** Turns Override Seed off: from the next Play the effect's own Use Seed counts again. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Random")
    ELiberaRuntimeResult ClearSeed();

    /** The instance seed of the play, also of a Shared or Truly Random one: with it in SetSeed that play repeats. Before the
        first Play, Seed or 0. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Random")
    int64 GetInstanceSeed() const;

    /** #424: what this component gives the effect's Input Properties to start with, in place of the package's Initial values. The
        Details panel shows every Input Property here, with the Initial value as the value to reset to. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Input Properties")
    TArray<FLiberaInitialProperty> InitialProperties;

    /** #424: what this component gives an Input Property to start with: 1 to 4 values as they are. It is saved with the component.
        The value of Set Property goes before it, and Clear Property goes back to it. A World
        Position and a Matrix have none. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetInitialPropertyValues(const FString& Name, const TArray<double>& Values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetInitialPropertyFloat(const FString& Name, double Value);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetInitialPropertyBool(const FString& Name, bool Value);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetInitialPropertyColor(const FString& Name, FLinearColor Color);

    /** #424: the Input Property starts with the package's Initial value again. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult ClearInitialProperty(const FString& Name);

    /** #289: this effect's game tags (the team's rules, e.g. Battle.Enemy), added to the asset's Game Tags when it
        starts playing. The Libera Game Tags functions act on effects by these tags. Applies from the next Play. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Game Tags")
    TArray<FString> GameTags;

    /** #135: skip building render data of renderer cards the engine did not draw for 2 frames (the simulation keeps
        running). Off = always build (debugging). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Rendering")
    bool bSkipUnseenDraws = true;

    /** #88: where this effect's CPU particle topologies are built. Applies from the next Play. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance")
    ELiberaTopologyBackendChoice TopologyBackend = ELiberaTopologyBackendChoice::ProjectDefault;

    /** The backend the playing effect was created with (Parent when nothing plays). */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Performance")
    ELiberaTopologyBackend GetTopologyBackendInUse() const;

    /** Play takes an instance that Prewarm has prepared, when there is one. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance")
    bool bUsePreparedHosts = true;

    /** #153: instances Prewarm prepares. The pool grows in chunks of this size while every one is in use, up to the
        profile's preparedHostPool (default 1024) and preparedPoolMemoryMiB. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance", meta = (ClampMin = "1", ClampMax = "65536"))
    int32 PreparedHostCapacity = 16;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Performance", meta = (ClampMin = "1", ClampMax = "16"))
    int32 PreparationWorkers = 4;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Performance")
    bool UsesPreparedStorage() const;

    /** Prepares PreparedHostCapacity instances of Package in this world, while the game loads. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Performance")
    ELiberaRuntimeResult Prewarm();

    /** Engine Mesh Point Sets (#103), baked from the bound Static Meshes whenever the effect plays in the editor (or
        with Bake Point Set Meshes). Cooked builds read these when a mesh has no CPU access. */
    UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Libera Runtime|Rendering")
    TArray<FLiberaPointSetMeshBake> PointSetMeshBakes;

    /** Engine Textures read by Point Texture nodes (#102), baked in the same way. Cooked builds read these. */
    UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Libera Runtime|Rendering")
    TArray<FLiberaPointSetTextureBake> PointSetTextureBakes;

#if WITH_EDITOR
    /** Plays the effect once to learn which Engine Meshes (#103) and Point Texture textures (#102) it needs, and bakes them. */
    UFUNCTION(CallInEditor, Category = "Libera Runtime|Rendering")
    void BakePointSetMeshes();
#endif

    /** Engine Spline Point Sets (#105): which Spline Components fill each slot. Splines are sent relative to this
        component's owner and resent whenever they change, so moving splines work. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Point Sets")
    TArray<FLiberaPointSetSplineSlot> SplineSlots;

    /** Bones and sockets (#165): the points of the effect's External Points slots. The same effect joins the hands of one
        character and the feet of another; only this list differs. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime|Point Sets")
    TArray<FLiberaBoneSlot> BoneSlots;

    /** Fills a slot with other bones or sockets (names with commas), also while the effect plays. Skeleton: the mesh they
        are on; None takes the one this effect is attached to, else the only one of the owner. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Point Sets")
    void SetBoneSlot(const FString& Slot, const FString& Bones, USkinnedMeshComponent* Skeleton = nullptr);

    /** External Points (#105): gives a slot the game's points (world positions; colors optional, one per point). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Point Sets")
    void SetPointSetPoints(const FString& Slot, const TArray<FVector>& Positions, const TArray<FLinearColor>& Colors);

    /** #144 stage 5: the effect's origin O (world position, engine units) for the next start, instead of the owner's
        position. Call it before Play; it applies to effects that read Owner Matrix (others keep O at the world origin)
        and stays until ClearEffectOrigin. Inside the effect positions are relative to O. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Placement")
    void SetEffectOrigin(FVector WorldPosition);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Placement")
    void ClearEffectOrigin();

    /** The camera that the effect faces and measures from, in place of the player's. Needed in a world without a player
        whose only view is a Scene Capture: give it a camera at the capture. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Libera FX|Playback")
    TObjectPtr<UCameraComponent> EffectCameraOverride;

    /** The light that the Scene Light card of this effect reads (#529), and that shines on the smoke and fire of its Fluid 3D. Empty:
        the level's brightest directional light. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Rendering")
    TObjectPtr<ADirectionalLight> SceneLight;

    /** #94: a view moving farther than this (metres) in one frame reports Cut (besides the player camera's own cuts). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Camera Views", meta = (ClampMin = "0"))
    double CameraCutDistance = 10;

    /** Shows the effect to chosen cameras only: the Render View that it draws into in place of Game, for example "Left". Cameras
        whose Libera Render Views component lists it, and cameras given with SetCameraView, draw it. Empty: as its author made it. What the
        author drew into another view stays there. Set it before Play; a playing effect keeps its view. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Camera Views")
    FString RenderView;

    /** #94: supplies the camera for a named view (None removes it). "Game" is the player's camera. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Camera Views")
    void SetCameraView(const FString& View, UCameraComponent* Camera);

    /** #128 Owner Discontinuity: the owner's root got another attach parent or socket since the last frame -> Kind -1. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity")
    bool bDetectReattach = true;

    /** #128: the owner moved farther than this (metres) in one frame -> Kind -2. 0 = off. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity", meta = (ClampMin = "0"))
    float TeleportDistance = 0;

    /** #128: the Game view reported a camera cut -> Kind -3, Previous / New = the camera before and after the cut. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera|Owner Discontinuity")
    bool bDetectCameraCut = true;

    /** #128: tells the effect its owner jumped from Previous to New (world transforms). Kind is the game's own value
        (negative values are clamped to 0). Published on the next frame; several reports in one frame keep the first
        Previous and the latest New and Kind. Effects without an Owner Discontinuity node ignore it. */
    UFUNCTION(BlueprintCallable, Category = "Libera|Owner Discontinuity")
    void ReportOwnerDiscontinuity(const FTransform& Previous, const FTransform& New, int32 Kind);

    /** #128: ReportOwnerDiscontinuity from the owner transform last published to the effect to the current one. */
    UFUNCTION(BlueprintCallable, Category = "Libera|Owner Discontinuity")
    void ReportOwnerJump(int32 Kind);

    /** #290 what the effect does now: Idle, Loading, Playing, Ending, Finished or Failed (LastError says why). */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime")
    ELiberaEffectState GetState() const;
    /** GetState() is Idle, Finished or Failed. Cheap in every frame: unlike GetState() it does not wait for the frame that
        other threads calculate. */
    bool IsOver() const;

    /** #290 Playing or Ending, paused or not. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime")
    bool IsPlaying() const;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime")
    bool IsPaused() const;

    /** #290 effect time in seconds: from 0 at Play, scaled by TimeScale. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime")
    double GetEffectTime() const;
    /** The seconds this play has been stepped by: without Time Scale, and not cut into the steps of a Fixed Step effect. */
    double GetSteppedSeconds() const;

    /** #352 the id of what plays now, as in its Signals and in On State Signal of Libera Globals; each Play has a new one.
        0: nothing plays. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime")
    int64 GetEffectId() const;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    ELiberaRuntimeResult LastResult = ELiberaRuntimeResult::NotReady;

    /** Another effect. What plays goes on; the next Restart, or Play when nothing plays, takes the new one. None stops it. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult SetPackage(ULiberaSpawnableAsset* newPackage);

    // The soft end: emission stops, Owner Destroy reaches the live instances, and once everything has ended On Destroy
    // fires and the effect is finished. Seconds (effect time) is the latest end from now, 0 = now; negative = no limit.
    // Stop is another operation: at once, without Owner Destroy or On Destroy.
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Finish(float seconds = -1.0f);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult ForceTerminateChild(FGuid containerId, int64 instanceId);

    // C++ only: the live connection, tools and tests address nodes by id.
    ELiberaRuntimeResult NotifyEndRequest(FGuid userSignalNodeId);

    ELiberaRuntimeResult NotifyChildEndRequest(FGuid containerId, int64 instanceId, FGuid userSignalNodeId);

    ELiberaRuntimeResult DispatchNodeSignal(FGuid nodeId);

    /** #290 sends an Input Signal that has no value to the effect; it runs now. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SendSignal(const FString& name) { return SendSignal(FLiberaNameRef(name)); }

    /** #196 fires an Input Signal that carries a value: 1, 2, 3, 4 or 16 values as they are (effect space, colours,
        numbers). Two firings in one frame each keep their own value. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SendSignalValues(const FString& name, const TArray<double>& values) { return SendSignalValues(FLiberaNameRef(name), values); }

    /** #196 fires a Float signal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SendSignalFloat(const FString& name, double value) { return SendSignalFloat(FLiberaNameRef(name), value); }

    /** #196 fires a Color signal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SendSignalColor(const FString& name, FLinearColor color) { return SendSignalColor(FLiberaNameRef(name), color); }

    /** #196 fires a Vector3 or World Position signal with a world location (cm): the effect reads metres, Y up. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SendSignalLocation(const FString& name, FVector location) { return SendSignalLocation(FLiberaNameRef(name), location); }

    /** #196 fires a Matrix signal with a transform, converted like the Owner Matrix. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SendSignalTransform(const FString& name, const FTransform& transform) { return SendSignalTransform(FLiberaNameRef(name), transform); }

    /** #196 fires a signal with a value in Unreal coordinates (cm, Z up), converted like SetPropertySpatial:
        3 values for Position, Vector and Direction; 16 (row-major) for Transform; 4 for Rotation; 1 to 4 for Length. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SendSignalSpatial(const FString& name, ELiberaSpatialValueKind kind,
        const TArray<double>& values) { return SendSignalSpatial(FLiberaNameRef(name), kind, values); }

    /** #290 calls the handler for each Output Signal of this name, of the effect or of an instance of its Spawnable Groups,
        before On Signal. It stays bound over Stop and Restart; the same handler twice is bound once. While the effect plays, a
        name it does not have is NodeNotFound; before that the name is checked when it starts, with a warning.
        Get Property Float (Event) and the like read the Output Properties of that moment. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult BindSignal(const FString& Name, const FLiberaSignalHandler& Handler);

    /** Ends a binding from the next event on. NodeNotFound: this handler is not bound to the name. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult UnbindSignal(const FString& Name, const FLiberaSignalHandler& Handler);

    /** Sets an Input Property to 1, 2, 3, 4 or 16 values as they are (effect space, colours, numbers). The playing effect reads it in
        its next step; one that does not play yet starts with it. The value stays over Stop, Restart and Play until Clear
        Property. It is not saved with the component. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetPropertyValues(const FString& name, const TArray<double>& values) { return SetPropertyValues(FLiberaNameRef(name), values); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetPropertyFloat(const FString& name, double value) { return SetPropertyFloat(FLiberaNameRef(name), value); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetPropertyBool(const FString& name, bool value) { return SetPropertyBool(FLiberaNameRef(name), value); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetPropertyColor(const FString& name, FLinearColor color) { return SetPropertyColor(FLiberaNameRef(name), color); }

    /** #290 reads a property by its name. An Input Property: the value that holds now, the game's or the effect's own. An
        Output Property: that of the last completed step. NotReady when nothing plays, NodeNotFound without such a name,
        InvalidValueType when it has another width than the type asked for. Values are in effect space. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult GetPropertyValues(const FString& name, TArray<double>& values) const { return GetPropertyValues(FLiberaNameRef(name), values); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult GetPropertyFloat(const FString& name, double& value) const { return GetPropertyFloat(FLiberaNameRef(name), value); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult GetPropertyBool(const FString& name, bool& value) const { return GetPropertyBool(FLiberaNameRef(name), value); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult GetPropertyColor(const FString& name, FLinearColor& color) const { return GetPropertyColor(FLiberaNameRef(name), color); }

    /** #290 a position as an Unreal world location (cm), as SetPropertyLocation takes it: the effect's origin is not added.
        A position relative to it, which the effect gives out as a Vector3, needs GetPropertyValues and EffectLocationToWorld. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult GetPropertyLocation(const FString& name, FVector& location) const { return GetPropertyLocation(FLiberaNameRef(name), location); }

    /** #290 a matrix as an Unreal world transform, as SetPropertyTransform takes it: the effect's origin is not added. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult GetPropertyTransform(const FString& name, FTransform& transform) const { return GetPropertyTransform(FLiberaNameRef(name), transform); }

    /** #290 from the next step an Input Property has the value it started with again (Initial Properties, else the package's), as if
        the game had never set it. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult ClearProperty(const FString& name) { return ClearProperty(FLiberaNameRef(name)); }

    /** #290 clears every property that the game set, for example when an actor goes back to a pool of the game. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult ClearProperties();

    /** #290 the Signals and Properties of Package, also when nothing plays. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    TArray<FLiberaGameIoPort> GetGameIoPorts() const;

    /** #162 a spatial Input Property in Unreal coordinates (cm, Z up), converted to the effect's metres and axes
        like the Owner Matrix. 3 values for Position, Vector and Direction; 16 (row-major) for Transform; 4 for Rotation;
        1 to 4 for Length. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetPropertySpatial(const FString& name, ELiberaSpatialValueKind kind,
        const TArray<double>& values) { return SetPropertySpatial(FLiberaNameRef(name), kind, values); }

    /** #162 a world location (cm) as a Position: the effect reads metres, Y up. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetPropertyLocation(const FString& name, FVector location) { return SetPropertyLocation(FLiberaNameRef(name), location); }

    /** #162 a transform as a Transform: converted like the Owner Matrix. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetPropertyTransform(const FString& name, const FTransform& transform) { return SetPropertyTransform(FLiberaNameRef(name), transform); }

    /** #162 an Output Property's values (effect space: metres, Y up, relative to the effect's origin; not a World
        Position's, which are absolute: GetPropertyLocation) in Unreal world
        coordinates (cm, Z up): Position and Transform get the origin back; Vector and Direction only turn (Vector
        scales), Rotation turns, Length scales. 3 values (16 row-major for Transform, 4 for Rotation, 1 to 4 for Length). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult ConvertEffectToWorld(ELiberaSpatialValueKind kind, const TArray<double>& effectValues,
        TArray<double>& worldValues) const;

    /** #162 an effect-space position from an Output Property as an Unreal world location (cm). */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Game I/O")
    FVector EffectLocationToWorld(FVector effectLocation) const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O")
    ELiberaRuntimeResult SetOwnerMatrix(const TArray<double>& values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult GetInstanceTarget(FGuid containerId, int64 instanceId, int64& generation);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, const TArray<double>& values) { return SetInstanceProperty(generation, containerId, instanceId, FLiberaNameRef(name), values); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, TArray<double>& values) { return GetInstanceProperty(generation, containerId, instanceId, FLiberaNameRef(name), values); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId, const FString& name) { return FireInstanceSignal(generation, containerId, instanceId, FLiberaNameRef(name)); }

    /** #196 an Instance Input Signal with a value, as it is (effect space, colours, numbers). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, const TArray<double>& values) { return FireInstanceSignalWithValues(generation, containerId, instanceId, FLiberaNameRef(name), values); }

    /** #196 an Instance Input Signal with a value in Unreal coordinates, converted like SendSignalSpatial. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Instance Game I/O")
    ELiberaRuntimeResult FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId,
        const FString& name, ELiberaSpatialValueKind kind, const TArray<double>& values) { return FireInstanceSpatialSignal(generation, containerId, instanceId, FLiberaNameRef(name), kind, values); }

    // #593, C++: the same calls with a FLiberaName, whose number was made before (docs/design/names.md). The calls with a text
    // end here too. The arrays may be any numbers in a row.
    ELiberaRuntimeResult SendSignal(FLiberaNameRef name);
    ELiberaRuntimeResult SendSignalValues(FLiberaNameRef name, TConstArrayView<double> values);
    ELiberaRuntimeResult SendSignalFloat(FLiberaNameRef name, double value);
    ELiberaRuntimeResult SendSignalColor(FLiberaNameRef name, FLinearColor color);
    ELiberaRuntimeResult SendSignalLocation(FLiberaNameRef name, FVector location);
    ELiberaRuntimeResult SendSignalTransform(FLiberaNameRef name, const FTransform& transform);
    ELiberaRuntimeResult SendSignalSpatial(FLiberaNameRef name, ELiberaSpatialValueKind kind,
        TConstArrayView<double> values);
    ELiberaRuntimeResult SetPropertyValues(FLiberaNameRef name, TConstArrayView<double> values);
    ELiberaRuntimeResult SetPropertyFloat(FLiberaNameRef name, double value);
    ELiberaRuntimeResult SetPropertyBool(FLiberaNameRef name, bool value);
    ELiberaRuntimeResult SetPropertyColor(FLiberaNameRef name, FLinearColor color);
    ELiberaRuntimeResult GetPropertyValues(FLiberaNameRef name, TArray<double>& values) const;
    ELiberaRuntimeResult GetPropertyFloat(FLiberaNameRef name, double& value) const;
    ELiberaRuntimeResult GetPropertyBool(FLiberaNameRef name, bool& value) const;
    ELiberaRuntimeResult GetPropertyColor(FLiberaNameRef name, FLinearColor& color) const;
    ELiberaRuntimeResult GetPropertyLocation(FLiberaNameRef name, FVector& location) const;
    ELiberaRuntimeResult GetPropertyTransform(FLiberaNameRef name, FTransform& transform) const;
    ELiberaRuntimeResult ClearProperty(FLiberaNameRef name);
    ELiberaRuntimeResult SetPropertySpatial(FLiberaNameRef name, ELiberaSpatialValueKind kind,
        TConstArrayView<double> values);
    ELiberaRuntimeResult SetPropertyLocation(FLiberaNameRef name, FVector location);
    ELiberaRuntimeResult SetPropertyTransform(FLiberaNameRef name, const FTransform& transform);
    ELiberaRuntimeResult SetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        FLiberaNameRef name, TConstArrayView<double> values);
    ELiberaRuntimeResult GetInstanceProperty(int64 generation, FGuid containerId, int64 instanceId,
        FLiberaNameRef name, TArray<double>& values);
    ELiberaRuntimeResult FireInstanceSignal(int64 generation, FGuid containerId, int64 instanceId, FLiberaNameRef name);
    ELiberaRuntimeResult FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId,
        FLiberaNameRef name, TConstArrayView<double> values);
    ELiberaRuntimeResult FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId,
        FLiberaNameRef name, ELiberaSpatialValueKind kind, TConstArrayView<double> values);
    ELiberaRuntimeResult Stop(FLiberaNameRef SignalName);

    // #250, C++ only: draws a fixed-step effect between its steps (the default) or at its last step, in this play and the next ones.
    ELiberaRuntimeResult SetRenderInterpolation(bool bOn);

    // C++ only: an Output Property that came with a Signal of this effect, while its handlers run.
    ELiberaRuntimeResult GetEventProperty(const FLiberaGameIoEvent& event, const FString& name, TArray<double>& values) const;
    ELiberaRuntimeResult GetEventPropertyInWorld(const FLiberaGameIoEvent& event, const FString& name, ELiberaSpatialValueKind kind,
        TArray<double>& world) const;
    // C++ only, for the tests and tools of LIBERA FX: what plays the package. It is there before the first Play too.
    FLiberaEffectPlay* GetPlay() const;
    FLiberaEffectPlay* FindPlay() const { return PackagePlayback.Get(); } // null before the first Play
    // C++ only: what plays now; null while nothing does.
    const liberafx::SpawnableHost* GetNativeHostForFields() const;

    // C++ only: a node's value by its id.
    ELiberaRuntimeResult ReadRootValue(FGuid nodeId, FVector4& value, int32& componentCount) const;
    /** #263: adds this effect's counters to Counters (see FLiberaEffectPlay::ReadStatisticsCounters). */
    bool ReadStatisticsCounters(TMap<FString, uint64>& Counters, uint32& SignalValuesPerFrame) const;
    void ReadGroupLimits(TArray<FLiberaGroupLimit>& Groups) const; // #376
    FString GetPreviewReport() const; // #445, #352
    bool bKeepsPreviewReport = false; // set by the editor connection
    bool bFollowsEditor = false; // set by the editor connection, which steps the effect to the editor's times: the engine's frames do not
    int32 PreviewQualityTier = -1; // #109, set by the editor connection: 0 Low to 4 Cinematic instead of the game's tier; -1: the game's
    TSharedPtr<FLiberaGpuDrawBoxLog, ESPMode::ThreadSafe> DrawBoxes; // #413, set by the editor connection
    /** #285: this effect's limits and costs (see FLiberaEffectPlay::GetStatistics), NotDrawn included. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Performance")
    bool GetStatistics(FLiberaEffectStatistics& Statistics) const;

    ELiberaRuntimeResult ReadChildValue(FGuid containerId, int64 instanceId, FGuid nodeId,
        FVector4& value, int32& componentCount) const;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Rendering")
    int32 GetRenderObjectCount() const;

    // #141: true while this effect plays a package the editor transferred for its asset (development builds).
    bool IsPlayingAssetOverride() const;

    void GetNativeRenderSubmissionStats(int32& logicalRenderObjects, int32& nativePrimitives,
        int32& opaqueBatches, int32& cpuParticleBatches, int32& liveCpuParticles,
        int32& allocatedInstanceCapacity, uint64& submittedBytes) const;

    void GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const;
    /** Every native scene primitive's draw order and bounds (#130, #133): inspection, tests and editor framing. */
    void GetNativePrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Rendering")
    int32 GetGpuInstanceCount() const;

    /** #290 plays from 0; goes on when paused; does nothing when it plays already (Restart starts it again). Ok while
        something it needs is not there yet: the state is Loading, and it starts by itself. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Play();

    /** #290 stops the effect and plays it from 0. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Restart();

    /** #209: adds a Libera Effect to AttachTo's actor, attached to AttachTo (at SocketName when given: a socket or a
        bone) at the relative Location and Rotation, and plays Package when bAutoPlay. Null without an actor. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime", meta = (DisplayName = "Spawn Libera Effect Attached"))
    static ULiberaEffectComponent* SpawnEffectAttached(ULiberaSpawnableAsset* EffectPackage, USceneComponent* AttachTo,
        FName SocketName = NAME_None, FVector Location = FVector::ZeroVector, FRotator Rotation = FRotator::ZeroRotator,
        bool bAutoPlayEffect = true);

    /** #574: adds a Libera Effect at a place in the world, for a hit or a footstep. It stays there and follows nobody; no actor is
        made for it. It belongs to OwnerActor and ends at once when that is destroyed. Without one it belongs to the level, and
        plays on when its caller is gone. When Finished = Destroy removes it after its end. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime",
        meta = (DisplayName = "Spawn Libera Effect at Location", WorldContext = "WorldContextObject", AdvancedDisplay = "OwnerActor"))
    static ULiberaEffectComponent* SpawnEffectAtLocation(const UObject* WorldContextObject, ULiberaSpawnableAsset* EffectPackage,
        FVector Location, FRotator Rotation = FRotator::ZeroRotator, bool bAutoPlayEffect = true, AActor* OwnerActor = nullptr);

    /** #290 effect time stands still, the effect is still drawn. Nothing happens when nothing plays. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult SetPaused(bool bPause);

    /** #290 at once, without Owner Destroy or On Destroy: nothing is left, GPU buffers too. With the name of an Input
        Signal the effect gets that Signal once and ends itself; an effect without such a Signal is stopped at once. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    ELiberaRuntimeResult Stop(const FString& SignalName = TEXT("")) { return Stop(FLiberaNameRef(SignalName)); }

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Debugger")
    ELiberaRuntimeResult AttachExecutionDebugger(const FString& invitation);

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Debugger")
    int64 GetPackageDebuggerGeneration() const;

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Debugger")
    ELiberaRuntimeResult AttachPackageDebugger(int64 generation, FGuid containerId, int64 instanceId,
        const FString& invitation);

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Libera Runtime|Debugger")
    void DetachExecutionDebugger();

#if WITH_EDITORONLY_DATA
    UPROPERTY(EditInstanceOnly, Transient, NonTransactional, Category = "Libera Runtime|Debugger")
    FString LocalDebuggerInvitation;
#endif

    UFUNCTION(CallInEditor, Category = "Libera Runtime|Debugger")
    void AttachLocalDebugger();

    ELiberaRuntimeResult SetNodeParameters(const liberafx::host::ParameterDeltaUpdate* updates,
        std::size_t updateCount);

    virtual void TickComponent(float deltaTime, ELevelTick tickType,
        FActorComponentTickFunction* tickFunction) override;
    virtual void BeginDestroy() override;
    static void AddReferencedObjects(UObject* self, FReferenceCollector& collector);
#if WITH_EDITOR
    void PostEditChangeProperty(FPropertyChangedEvent& event) override;
#endif

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type endPlayReason) override;
    virtual void OnUnregister() override;
    virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
    bool bSuppressPreviewDebugDraw = false;
    ELiberaRuntimeResult Start();
    ELiberaRuntimeResult StartPackage();
    FLiberaEffectPlay* EnsurePackagePlayback();
    friend class FLiberaEffectPlay;
    void EndPlayback(); // at once, and nobody is told
    void BeforeNewScene(UWorld* world);
    bool HearsSignals() const { return OnSignal.IsBound() || !SignalBindings.IsEmpty(); }
    void HearSignal(const FLiberaGameIoEvent& event);
    void HearFinished(ELiberaFinishReason reason, uint32 play, bool playsAgain);
    void CallSignalBindings(const FLiberaGameIoEvent& event);
    void CheckSignalBindings() const;
    struct FSignalBinding
    {
        FLiberaName Name;
        FLiberaSignalHandler Handler;
        bool Is(uint64 id, const FLiberaSignalHandler& handler) const { return Handler == handler && Name.GetId() == id; }
    };
    TArray<FSignalBinding> SignalBindings;
    TPimplPtr<FLiberaEffectPlay> PackagePlayback;
    // LiberaEffectGameValues.cpp
    bool TakesProperties() const;
    ELiberaRuntimeResult CheckCall(liberafx::GameCallKind What, FLiberaNameRef Name, TConstArrayView<double> Values,
        const TOptional<ELiberaSpatialValueKind>& Kind) const;
    ELiberaRuntimeResult AnswerCall(liberafx::GameCallKind What, FLiberaNameRef Name, TConstArrayView<double> Values,
        const TOptional<ELiberaSpatialValueKind>& Kind, ELiberaRuntimeResult Result);
    ELiberaRuntimeResult Send(FLiberaNameRef Name, TConstArrayView<double> Values, const TOptional<ELiberaSpatialValueKind>& Kind);
    FString ShownName() const; // for the log: the actor and its effect
    ELiberaRuntimeResult KeepGameValue(FLiberaNameRef Name, TConstArrayView<double> Values, TOptional<ELiberaSpatialValueKind> Kind);
    TArray<FLiberaGameValue> GameValues;
    TOptional<bool> RenderInterpolation; // what the game has said

    // LiberaEffectFinished.cpp
    ELiberaRuntimeResult StartChosen();
    // A play that cannot start for want of a package goes through the same player, so its error and its end are told in the same way.
    ELiberaRuntimeResult RefuseStart();
    bool bPlayOpen = false; // Play was called in the game, and its end is not told yet
    bool bHiddenByEnd = false;
    bool bStopping = false;
    bool bTicksForRealTime = false; // else Tick Even When Paused is the choice of the user
    bool bStartFailed = false; // Play failed before the package playback took over
};
