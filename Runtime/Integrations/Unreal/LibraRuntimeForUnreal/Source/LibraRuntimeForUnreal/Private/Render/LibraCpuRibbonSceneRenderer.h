#pragma once

#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "RenderCommandFence.h"
#include "liberafx/internal/LbCpuRibbonCpuConsumerInternal.h"
#include "Render/LibraPrivateCpuRibbonScene.h"
#include <atomic>
#include <memory>

class ULibraSpawnableComponent;
class UMaterialInterface;
class FLibraNativeFlexiblePlanePrimitive;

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
    bool CreateColorPreview(ULibraSpawnableComponent& owner, UObject* source, UObject* project,
        const std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>& epoch,
        int32 vertexCapacity, int32 indexCapacity, FString& error);
#endif
    auto Advance(liberafx::topology::CpuRibbonCpuConsumer& consumer,
        const uint8 systemId[16], double widthScale, liberafx::topology::RibbonMode mode,
        const std::vector<liberafx::topology::RibbonProfileKey>& profileKeys,
        bool waveEnabled, liberafx::topology::RibbonWidthWave wave,
        const liberafx::DrawCommand& draw, const liberafx::topology::CpuRibbonFrameInputs& inputs,
        double at, double delta, const FMatrix& worldTransform, bool visible, bool& retryable) -> liberafx::Result;
    void SetVisible(bool visible);
    bool SetPresentation(const FMatrix& worldTransform, bool visible);
    bool GetPresentation(FTransform& transform, FBoxSphereBounds& bounds) const;
    bool HasMaterialFailure() const;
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
    };
    static bool Copy(void* context, const liberafx::topology::CpuRibbonCpuStamp& stamp,
        liberafx::RenderBatch batch) noexcept;
    TUniquePtr<FLibraNativeFlexiblePlanePrimitive> Primitive;
    FLibraPrivateCpuRibbonSceneHandle DirectScene;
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
};
