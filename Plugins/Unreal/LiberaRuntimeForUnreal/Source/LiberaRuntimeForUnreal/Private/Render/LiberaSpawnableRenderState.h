#pragma once

#include "CoreMinimal.h"
#include "Components/LiberaSpawnableComponent.h"
#include "PrimitiveComponentId.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Renderer/LbCpuSpritePrepare.h"

class ULiberaSpawnableComponent;
class UMaterialInterface;
enum class ELiberaRuntimeResult : uint8;
namespace liberafx { struct SpawnablePackage; struct CpuParticleSnapshot; }

// #394: the draws whose particles Core reads and packs on the game's threads while the game thread waits, and where each
// one's results go (FPreparedCpuSprite). The pointers are good until the preparation ends; Reset keeps the memory.
struct FLiberaPrepareDraws
{
    TArray<liberafx::CpuSpritePrepareDraw> Draws;
    TArray<void*> Targets;
    void Reset()
    {
        Draws.Reset();
        Targets.Reset();
    }
};

class LIBERARUNTIMEFORUNREAL_API FLiberaSpawnableRenderState final
{
public:
    explicit FLiberaSpawnableRenderState(ULiberaSpawnableComponent& owner);
    ~FLiberaSpawnableRenderState();
    bool Prepare(const liberafx::host::EffectPlan& plan);
    // Only after the schema19 CPU entries and full-package authority have
    // been validated. Scenes contain GPU bindings only; CPU draws belong to
    // the CPU particle renderer, never a second generic renderer.
    bool PrepareMixedGpu(const liberafx::host::EffectPlan& plan);
    // One serialized mixed-effect boundary, after its ONLY Host advance
    // (or a reserved, time-nonadvancing scoped Force):
    // apply all lifecycle events, Stage all GPU inputs, publish the prepared
    // CPU copies, then Issue. No lifecycle/presentation changes between the
    // last two calls. Any failure requires removal of BOTH render paths.
    // boundaryOnly requires every surviving GPU scope's previous time to
    // equal effectTime. It validates/presents, but never consumes burst
    // counters, clears queued bursts or issues simulation.
    bool StageGpuFrame(double effectTime, bool rootFinished, bool boundaryOnly = false);
    bool IssueGpuFrame();
    bool GpuAdmissionCurrent() const;
    // Serialized Host boundary only (also while paused), before user event
    // callbacks. Retires only child scopes that the SAME Host generation
    // reports absent; finite emission end alone never retires live history.
    // No Host advance, event consumption or GPU dispatch.
    bool ReconcileGpuScopes();
    bool Spawn(FGuid container, int64 instance, double time, uint64 seed, int64 parentInstance = 0);
    void Stop(FGuid container, int64 instance);
    bool Update(double time, bool rootFinished);
    // #256: this frame's render data that needs no engine object (game thread): CollectPrepared adds its draws, the caller
    // has Core prepare them, and FinishPrepared takes the results. Update takes the data, and drops what it does not take.
    // DiscardPrepared drops it (the host advanced again).
    void CollectPrepared(const liberafx::SpawnableHost& host, FLiberaPrepareDraws& draws);
    static void FinishPrepared(FLiberaPrepareDraws& draws);
    void DiscardPrepared();
    ELiberaRuntimeResult FailureResult() const;
    void UpdateOwnerPresentation();
    int32 DrawCount() const;
    uint64 RetainedBytes() const; // #394: the graphics memory of the live instances, against their limit
    void GetNativeRenderSubmissionStats(int32& logicalRenderObjects, int32& nativePrimitives,
        int32& opaqueBatches, int32& cpuParticleBatches, int32& liveCpuParticles,
        int32& allocatedInstanceCapacity, uint64& submittedBytes) const;
    static uint64 MetaballBuilds; // #499 (tests): CPU metaball surfaces that Core built, in all effects (game thread)
    void GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const;
    // #88 (tests): every particle-topology Ribbon renderer's vertices (as floats, in draw order) and where they were built.
    void GetTopologyRibbons(TArray<float>& vertices, int64& computeUpdates, int64& cpuUpdates, int32& lastFallback) const;
    // #130 / #133 (LiberaSpawnableRenderPlacement.cpp): every scene primitive's sort keys and bounds.
    void GetPrimitiveSortInfo(TArray<FLiberaNativePrimitiveSortInfo>& primitives) const;
    // #135 (LiberaSpawnableRenderVisibility.cpp): render data builds and skips summed over every renderer card.
    void GetDrawVisibility(int64& built, int64& skipped, int32& skippingDraws) const;
    // #285 (LiberaSpawnableRenderCpuModelsGpu.cpp): the renderers not drawn and why (a material lacks the
    // instanced-static-mesh usage), one message per material.
    void GetNotDrawn(TArray<FString>& reasons) const;
    void GetUnmerged(TArray<FString>& reasons) const; // #300
    // #493: the materials of the live scopes whose shaders the editor still compiles; what they draw is not seen yet.
    void GetCompilingMaterials(TArray<UMaterialInterface*>& materials) const;
    // #302 (LiberaSpawnableRenderProject.cpp): the project renderers this effect names and nobody registered.
    void GetMissingRenderers(TArray<FString>& names) const;
    // After a scope started (FGuid() = the effect root): counts its draws that were left out; the root also warns, once per
    // renderer name and run.
    void CountMissingRenderers(const FGuid& container, liberafx::SpawnableHost& host) const;
    // #128: the Render View a scope (FGuid() = the effect root) draws into; Game when the scope is unknown.
    FName GetRenderView(const FGuid& container) const;
    FPrimitiveComponentId GetRenderViewToken(const FGuid& container) const;
    int32 GpuCount() const;
    // #128 (LiberaSpawnableRenderVisibility.cpp): GPU particle slots of every GPU effect, and the bytes of their particles (added to both).
    void GpuCapacity(uint64& capacity, uint64& bytes) const;
    // #399: children of GPU Event Points that were not born since playback began (more in one step than the capacity).
    uint64 GpuEventSpawnDrops() const;
    void ClearPreviewDebugDraw();

private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};
