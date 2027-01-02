#pragma once

#include "CoreMinimal.h"
#include "Components/LiberaEffectPlay.h"
#include "PrimitiveComponentId.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Renderer/LbCpuSpritePrepare.h"

class FLiberaEffectPlay;
class FLiberaGpuEffectRuntime;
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
    explicit FLiberaSpawnableRenderState(FLiberaEffectPlay& owner);
    ~FLiberaSpawnableRenderState();
    bool Prepare(const liberafx::host::EffectPlan& plan);
    bool Spawn(FGuid container, int64 instance, double time, uint64 seed, int64 parentInstance = 0);
    void Stop(FGuid container, int64 instance);
    // onlySteps: a picture of the same frame follows, which makes the surfaces and asks for the decal rows, both once a frame.
    bool Update(double time, bool rootFinished, bool onlySteps = false);
    // #256: this frame's render data that needs no engine object (game thread): CollectPrepared adds its draws, the caller
    // has Core prepare them, and FinishPrepared takes the results. Update takes the data, and drops what it does not take.
    void CollectPrepared(const liberafx::SpawnableHost& host, FLiberaPrepareDraws& draws);
    static void FinishPrepared(FLiberaPrepareDraws& draws);
    ELiberaRuntimeResult FailureResult() const;
    void UpdateOwnerPresentation();
    int32 DrawCount() const;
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
    // #647: the slots of models that nobody gave a material; Core has the sentence for the log.
    void ReportPlainSlots(liberafx::SpawnableHost& host) const;
    // #128: of the Render View a scope (FGuid() = the effect root) draws into; Game when the scope is unknown.
    FPrimitiveComponentId GetRenderViewToken(const FGuid& container) const;
    int32 GpuCount() const;
    // Tests: the GPU systems and fluids of the live scopes, as they began.
    void GetGpuRuntimes(TArray<FLiberaGpuEffectRuntime*>& runtimes) const;
    // #128 (LiberaSpawnableRenderVisibility.cpp): GPU particle slots of every GPU effect, and the bytes of their particles (added to both).
    void GpuCapacity(uint64& capacity, uint64& bytes) const;
    // #399: children of GPU Event Points that were not born since playback began (more in one step than the capacity).
    uint64 GpuEventSpawnDrops() const;
    // Tells the host which fluids the cap of the fluid pool left out since the last call, and which waited for the graphics card (#622).
    void ReportFluids(liberafx::SpawnableHost& host) const;
    void ClearPreviewDebugDraw();

private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};
