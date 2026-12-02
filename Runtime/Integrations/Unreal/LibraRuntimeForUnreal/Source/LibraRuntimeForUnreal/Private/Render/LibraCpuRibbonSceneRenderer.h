#pragma once

#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "RenderCommandFence.h"
#include "liberafx/internal/LbCpuRibbonCpuConsumerInternal.h"
#include "Render/LibraPrivateCpuRibbonScene.h"
#include <array>
#include <atomic>
#include <memory>
#if WITH_EDITOR
#include "UObject/StrongObjectPtr.h"
class UProceduralMeshComponent;
#endif

class ULibraSpawnableComponent;
class UMaterialInterface;
class UWorld;
class FLibraNativeFlexiblePlanePrimitive;
class FLibraSpawnableRenderState;

// Private root-only scene adapter. This is not a package reader or a public
// capability. The caller owns the exclusive consumer and event delivery,
// verifies the descriptor, project and shader contract, and must ensure that
// draw.material identifies the same material supplied to Create.
class FLibraCpuRibbonSceneRenderer final
{
public:
    FLibraCpuRibbonSceneRenderer();
    ~FLibraCpuRibbonSceneRenderer();
    static bool IsSupportedDirectTransform(const FMatrix& matrix);
    bool Create(ULibraSpawnableComponent& owner, UMaterialInterface& material,
        const FTransform& worldTransform, int32 vertexCapacity, int32 indexCapacity);
    bool CreateDirect(ULibraSpawnableComponent& owner,
        const FLibraPrivateCpuRibbonMaterialApproval& approval,
        int32 vertexCapacity, int32 indexCapacity, FString& error);
#if WITH_EDITOR
    bool CreateMaterialPreview(ULibraSpawnableComponent& owner, UMaterialInterface& material,
        int32 vertexCapacity, int32 indexCapacity, FString& error);
    bool IsMaterialPreviewCurrent(const UMaterialInterface& material) const;
    bool CreateColorPreview(ULibraSpawnableComponent& owner, UObject* source, UObject* project,
        const std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>& epoch,
        int32 vertexCapacity, int32 indexCapacity, FString& error);
#endif
    auto Advance(liberafx::topology::CpuRibbonCpuConsumer& consumer,
        const uint8 systemId[16], double widthScale, liberafx::topology::RibbonMode mode,
        const std::vector<liberafx::topology::RibbonProfileKey>& profileKeys,
        bool waveEnabled, liberafx::topology::RibbonWidthWave wave,
        const liberafx::DrawCommand& draw, const liberafx::topology::CpuRibbonFrameInputs& inputs,
        double at, double delta, const FMatrix& worldTransform, bool visible, bool& retryable,
        FLibraSpawnableRenderState* sharedSprite = nullptr) -> liberafx::Result;
    void SetVisible(bool visible);
    bool SetPresentation(const FMatrix& worldTransform, bool visible);
    bool GetPresentation(FTransform& transform, FBoxSphereBounds& bounds) const;
    bool HasMaterialFailure() const;
    bool SharedBindingCurrent(const FLibraSpawnableRenderState& sprite) const;
    FString GetDirectError() const;
    void Remove();
    // Destructive failure/failed-start cleanup, not a substitute for normal
    // Stop event delivery. Removes future scene admission before Core teardown.
    auto Discard(liberafx::topology::CpuRibbonCpuConsumer& consumer,
        liberafx::Result& shutdownResult) -> liberafx::Result;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FLibraCpuRibbonSceneCopyTest;
#endif
    struct FSlot final
    {
        TArray<FDynamicMeshVertex> Vertices;
        // Full linear RGBA/UV0 for the separate material pass. The original
        // FDynamicMeshVertex copy is 8-bit and is not its shader input.
        TArray<liberafx::RenderVertex> MaterialVertices;
        // Direct scene accepts this format. Its lifetime ends only after
        // SubmitPrivateCpuRibbonScene has made its independent immutable copy.
        TArray<FLibraPrivateCpuRibbonSceneVertex> DirectVertices;
        FBox DirectBounds{ForceInit};
        TArray<uint32> Indices;
        FRenderCommandFence UploadFence;
        int32 VertexCapacity = 0;
        int32 IndexCapacity = 0;
        bool Direct = false;
        // PIE material preview: only MaterialVertices feed the UE mesh, so the
        // legacy FDynamicMeshVertex copy (normalized basis, 8-bit color) is
        // not built. Validation is unchanged.
        bool MaterialOnly = false;
        liberafx::topology::CpuRibbonCpuStamp Stamp{};
    };
    static bool Copy(void* context, const liberafx::topology::CpuRibbonCpuStamp& stamp,
        liberafx::RenderBatch batch) noexcept;
#if WITH_EDITOR
    enum class EPreviewMeshWrite : uint8
    {
        Rejected,
        Empty,
        Updated,
        Rebuilt
    };
    // Reused conversion arrays for the UE mesh calls, which copy their inputs.
    // Reset per frame; only capacity survives, never content or topology.
    struct FPreviewScratch final
    {
        TArray<FVector> Positions;
        TArray<FLinearColor> Colors;
        TArray<FVector2D> Uvs;
        TArray<int32> Triangles;
    };
    static EPreviewMeshWrite UpdateMaterialPreviewMesh(UProceduralMeshComponent& mesh, const FSlot& slot,
        const FTransform& transform, bool visible);
    static EPreviewMeshWrite UpdateMaterialPreviewMesh(UProceduralMeshComponent& mesh, const FSlot& slot,
        const FTransform& transform, bool visible, FPreviewScratch& scratch);
    FPreviewScratch PreviewScratch;
#endif
    TUniquePtr<FLibraNativeFlexiblePlanePrimitive> Primitive;
#if WITH_EDITOR
    TStrongObjectPtr<UProceduralMeshComponent> PreviewMesh;
#endif
    FLibraPrivateCpuRibbonSceneHandle DirectScene;
    TWeakObjectPtr<ULibraSpawnableComponent> SharedOwner;
    TWeakObjectPtr<UWorld> SharedWorld;
    FMatrix DirectTransform = FMatrix::Identity;
    FBoxSphereBounds DirectLocalBounds{ForceInit};
    FBoxSphereBounds DirectBounds{ForceInit};
    bool DirectVisible = false;
    bool DirectHasFrame = false;
    uint64 DirectSerial = 0;
    FString DirectError;
    std::shared_ptr<std::atomic<bool>> MaterialFailure;
    FSlot Slots[2];
    int32 NextSlot = 0;
    // Shared Sprite copy target, written for [0, count) every frame. A member
    // avoids default-constructing all 256 snapshots on the stack per frame.
    std::array<liberafx::CpuParticleSnapshot, 256> SharedParticles{};
};

// Owns both render states around one already-prepared exclusive Core consumer.
// The caller must exclusively serialize all Consumer operations through this
// owner (except event/time reads at the documented boundary), and validate the
// package, renderer identities, resource bindings and current authority at
// every frame and while paused. This is not a package reader or exposed feature.
class FLibraCpuRibbonSpriteConsumer final
{
public:
    FLibraCpuRibbonSpriteConsumer(std::shared_ptr<liberafx::topology::CpuRibbonCpuConsumer> consumer,
        TUniquePtr<FLibraCpuRibbonSceneRenderer> ribbon, TUniquePtr<FLibraSpawnableRenderState> sprite);
    ~FLibraCpuRibbonSpriteConsumer();
    auto Advance(const uint8 systemId[16], double widthScale, liberafx::topology::RibbonMode mode,
        const std::vector<liberafx::topology::RibbonProfileKey>& profileKeys,
        bool waveEnabled, liberafx::topology::RibbonWidthWave wave, const liberafx::DrawCommand& draw,
        const liberafx::topology::CpuRibbonFrameInputs& inputs, double at, double delta,
        const FMatrix& worldTransform, bool visible, bool& retryable) -> liberafx::Result;
    // After the first successful frame, call while paused as well as running.
    // A changed presentation, resource
    // or asynchronous Ribbon failure retires both; no visual atomicity is implied.
    auto ValidateCurrent() -> liberafx::Result;
    const FString& GetError() const { return LastError; }
    // Both scene objects are retired before Host stop or root force is attempted,
    // including Busy/failure. Retry with the same action and drain Host events.
    auto Stop(bool force = false) -> liberafx::Result;
private:
    std::shared_ptr<liberafx::topology::CpuRibbonCpuConsumer> Consumer;
    TUniquePtr<FLibraCpuRibbonSceneRenderer> Ribbon;
    TUniquePtr<FLibraSpawnableRenderState> Sprite;
    bool Stopped = false;
    bool HasFrame = false;
    FString LastError;
};
