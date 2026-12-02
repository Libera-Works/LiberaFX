#pragma once

#include "CoreMinimal.h"

class ULibraSpawnableComponent;
class UMaterialInterface;
enum class ELibraRuntimeResult : uint8;
namespace liberafx { struct SpawnablePackage; struct CpuParticleSnapshot; }
namespace liberafx::topology::internal { struct CpuSpriteTopologyFrame; }

class FLibraSpawnableRenderState final
{
public:
    explicit FLibraSpawnableRenderState(ULibraSpawnableComponent& owner);
    ~FLibraSpawnableRenderState();
    bool Prepare(const liberafx::SpawnablePackage& package);
    // Only after strict LFSA16 scene/identity validation by the component.
    bool PreparePrivateCpuSpriteTopology(const liberafx::SpawnablePackage& package);
    // LFRD 16 shared Sprite only, after LibraValidateCpuRibbonSharedSpriteScene:
    // as above, but also admits the Sprite's own slot-0 material (which must
    // enable Used with Instanced Static Meshes). Texture stays builtin:white.
    bool PreparePrivateSharedCpuSprite(const liberafx::SpawnablePackage& package);
    bool UpdatePrivateCpuSpriteTopology(double time,
        const liberafx::topology::internal::CpuSpriteTopologyFrame& frame, FGuid systemId);
    bool PrivateCpuSpriteMaterialCurrent() const;
    // Internal shared-Ribbon path only, after strict Sprite scene validation,
    // PreparePrivateCpuSpriteTopology and root Spawn. Staging copies converted
    // instances into the existing batch but never submits a primitive.
    bool StagePrivateSharedCpuSprite(double time, const liberafx::CpuParticleSnapshot* particles,
        SIZE_T count, FGuid systemId, const FMatrix& worldTransform, bool visible);
    bool PublishPrivateSharedCpuSprite();
    bool PrivateSharedCpuSpriteCurrent() const;
    // Paused shared playback only: keeps the last published particle frame.
    // Camera, transform or visibility changes rebuild that same frame; a
    // material, resource, world or root-owner change fails closed.
    bool RefreshPausedPrivateSharedCpuSprite();
    // Shared path only, before the first Stage. Without it the shared Sprite
    // admits only an immutable cooked Game. With it, only a PIE world of the
    // explicitly enabled CPU Ribbon material preview; the modes never mix.
    void AllowPrivateSharedCpuSpritePiePreview();
    // The resolved root Sprite material, or null; for shader readiness checks.
    UMaterialInterface* GetPrivateCpuSpriteMaterial() const;
    bool UsesOwner(const ULibraSpawnableComponent* owner) const;
    void RetirePrivateSharedCpuSprites();
    // Resolution only: callers must independently prove the project/resource
    // mapping and material shader contract before publishing Ribbon work.
    bool ResolvePrivateRibbonMaterial(const FString& binding, UMaterialInterface*& material,
        UMaterialInterface* approvedMaterial = nullptr);
    bool Spawn(FGuid container, int64 instance, double time, uint64 seed);
    void Stop(FGuid container, int64 instance);
    bool Update(double time, bool rootFinished);
    ELibraRuntimeResult FailureResult() const;
    void UpdateOwnerPresentation();
    int32 DrawCount() const;
    int32 NativeDrawPrimitiveCount() const;
    void GetNativeRenderSubmissionStats(int32& logicalRenderObjects, int32& nativePrimitives,
        int32& opaqueBatches, int32& cpuParticleBatches, int32& liveCpuParticles,
        int32& allocatedInstanceCapacity, uint64& submittedBytes) const;
    void GetDrawSnapshots(TArray<FTransform>& transforms, TArray<FBoxSphereBounds>& bounds,
        TArray<FGuid>& drawIds, TArray<FGuid>& containerIds, TArray<int64>& instanceIds) const;
    int32 GpuCount() const;
    void ClearPreviewDebugDraw();

private:
    bool PrivateSharedCpuSpriteResourcesCurrent() const;
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};
