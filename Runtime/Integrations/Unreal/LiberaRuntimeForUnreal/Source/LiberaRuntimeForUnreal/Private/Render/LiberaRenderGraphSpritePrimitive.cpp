#include "LiberaRenderGraphSpritePrimitive.h"

#include "LiberaSpawnableComponent.h"
#include "DynamicMeshBuilder.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MaterialShared.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/ScopeLock.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"

namespace
{
struct FSpriteSlots
{
    int32 Position = -1, Right = -1, Up = -1, Size = -1, Color = -1;
    bool Valid() const { return Position >= 0 && Right >= 0 && Up >= 0 && Size >= 0 && Color >= 0; }
};

auto Slot(const liberafx::RenderGraphProgram& program, const char* id, uint8 width) -> int32
{
    const auto index = program.find(id);
    const auto* output = index >= 0 ? program.output(static_cast<std::size_t>(index)) : nullptr;
    return output && output->width == width ? static_cast<int32>(output->offset) : -1;
}

auto Vector(const double* value) -> FVector3f
{
    return FVector3f(static_cast<float>(value[0]), static_cast<float>(value[1]), static_cast<float>(value[2]));
}
}

class FLiberaRenderGraphSpriteSceneProxy final : public FPrimitiveSceneProxy
{
public:
    FLiberaRenderGraphSpriteSceneProxy(const FPrimitiveSceneProxyDesc& description, UMaterialInterface& material,
        std::unique_ptr<liberafx::RenderGraphEvaluator> evaluator, const liberafx::CoordinateBasis& basis,
        const FSpriteSlots& slots)
        : FPrimitiveSceneProxy(description), Evaluator(std::move(evaluator)), Basis(basis), Slots(slots)
    {
        MaterialProxy = material.GetRenderProxy();
#if UE_VERSION_OLDER_THAN(5, 7, 0)
        MaterialRelevance = material.GetRelevance_Concurrent(GetScene().GetFeatureLevel());
#else
        MaterialRelevance = material.GetRelevance_Concurrent(GetScene().GetShaderPlatform());
#endif
    }

    virtual SIZE_T GetTypeHash() const override
    {
        static auto unique = 0;
        return reinterpret_cast<SIZE_T>(&unique);
    }

    void SetFrame(FLiberaRenderGraphSpriteFrame&& frame)
    {
        FScopeLock lock(&Mutex);
        Frame = MoveTemp(frame);
        ContextDirty = true;
    }

    void SetOwnerVisible(bool visible) { bOwnerVisible.store(visible, std::memory_order_relaxed); }

    virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& views,
        const FSceneViewFamily&, uint32 visibility, FMeshElementCollector& collector) const override
    {
        if (!bOwnerVisible.load(std::memory_order_relaxed) || !MaterialProxy)
        {
            return;
        }
        FScopeLock lock(&Mutex);
        const auto count = Frame.Particles.Num();
        if (count == 0 || !Evaluator)
        {
            return;
        }
        const auto& program = Evaluator->program();
        const auto stride = static_cast<int32>(program.stride());
        if (ContextDirty)
        {
            if (Evaluator->setContext(Frame.Draw, Frame.DrawScale) != liberafx::Result::Ok)
            {
                return;
            }
            ContextDirty = false;
        }
        const auto origin = GetLocalToWorld().GetOrigin();
        for (auto viewIndex = 0; viewIndex < views.Num(); ++viewIndex)
        {
            if ((visibility & (1u << viewIndex)) == 0)
            {
                continue;
            }
            const auto* view = views[viewIndex];
            // Host camera transform with Unreal camera axes (X forward, Y right, Z up).
            const auto& inverseView = view->ViewMatrices.GetInvViewMatrix();
            const auto right = inverseView.GetUnitAxis(EAxis::X);
            const auto up = inverseView.GetUnitAxis(EAxis::Y);
            const auto forward = inverseView.GetUnitAxis(EAxis::Z);
            const auto location = view->ViewMatrices.GetViewOrigin();
            const double host[16]{
                forward.X, right.X, up.X, location.X,
                forward.Y, right.Y, up.Y, location.Y,
                forward.Z, right.Z, up.Z, location.Z,
                0, 0, 0, 1};
            double camera[16]{};
            if (liberafx::renderViewFromHost(Basis, host, camera) != liberafx::Result::Ok ||
                Evaluator->setView(camera) != liberafx::Result::Ok)
            {
                continue;
            }
            Outputs.SetNumUninitialized(count * stride, EAllowShrinking::No);
            if (Evaluator->evaluate(Frame.Particles.GetData(), static_cast<std::size_t>(count),
                    Frame.Custom.IsEmpty() ? nullptr : Frame.Custom.GetData(), static_cast<std::size_t>(Frame.CustomStride),
                    Outputs.GetData()) != liberafx::Result::Ok ||
                liberafx::convertRenderOutputsToHost(program, Basis, Outputs.GetData(), static_cast<std::size_t>(count)) !=
                    liberafx::Result::Ok)
            {
                continue;
            }
            auto builder = FDynamicMeshBuilder(view->GetFeatureLevel(), 4);
            builder.ReserveVertices(count * 4);
            builder.ReserveTriangles(count * 2);
            for (auto index = 0; index < count; ++index)
            {
                const auto* item = Outputs.GetData() + index * stride;
                auto center = FVector(item[Slots.Position], item[Slots.Position + 1], item[Slots.Position + 2]);
                auto axisX = Vector(item + Slots.Right);
                auto axisY = Vector(item + Slots.Up);
                auto width = static_cast<float>(item[Slots.Size]);
                auto height = static_cast<float>(item[Slots.Size + 1]);
                auto cell = FLiberaRenderGraphSpriteCell{};
                if (Frame.Cells.Num() == count)
                {
                    cell = Frame.Cells[index];
                    center += FVector(axisX * (width * cell.OffsetX) + axisY * (height * cell.OffsetY));
                    width *= cell.ScaleX;
                    height *= cell.ScaleY;
                    const auto cosine = FMath::Cos(cell.Rotation), sine = FMath::Sin(cell.Rotation);
                    const auto rotatedX = axisX * cosine + axisY * sine;
                    axisY = axisY * cosine - axisX * sine;
                    axisX = rotatedX;
                }
                const auto linear = FLinearColor(static_cast<float>(item[Slots.Color]), static_cast<float>(item[Slots.Color + 1]),
                    static_cast<float>(item[Slots.Color + 2]), static_cast<float>(item[Slots.Color + 3]));
                if (!FMath::IsFinite(center.X) || !FMath::IsFinite(center.Y) || !FMath::IsFinite(center.Z) ||
                    !FMath::IsFinite(width) || !FMath::IsFinite(height) || axisX.ContainsNaN() || axisY.ContainsNaN())
                {
                    continue;
                }
                const auto local = FVector3f(center - origin);
                const auto halfX = axisX * (width * 0.5f);
                const auto halfY = axisY * (height * 0.5f);
                auto normal = FVector3f::CrossProduct(axisY, axisX).GetSafeNormal();
                if (normal.IsNearlyZero()) normal = FVector3f::UnitZ();
                const auto tangent = axisX.GetSafeNormal();
                const auto color = linear.ToFColor(false);
                const FVector2f corners[4]{{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
                const FVector2f uvs[4]{{cell.U0, cell.V0}, {cell.U1, cell.V0}, {cell.U1, cell.V1}, {cell.U0, cell.V1}};
                auto first = int32{};
                for (auto corner = 0; corner < 4; ++corner)
                {
                    auto vertex = FDynamicMeshVertex(local + halfX * corners[corner].X + halfY * corners[corner].Y,
                        tangent, normal, uvs[corner], color);
                    // UV1.x particle index for procedural materials, UV2/UV3 linear HDR colour.
                    vertex.TextureCoordinate[1] = FVector2f(static_cast<float>(index), 0);
                    vertex.TextureCoordinate[2] = FVector2f(linear.R, linear.G);
                    vertex.TextureCoordinate[3] = FVector2f(linear.B, linear.A);
                    const auto added = builder.AddVertex(vertex);
                    if (corner == 0) first = added;
                }
                builder.AddTriangle(first, first + 1, first + 2);
                builder.AddTriangle(first, first + 2, first + 3);
            }
            builder.GetMesh(FTranslationMatrix(origin), MaterialProxy, SDPG_World, true, false, viewIndex, collector);
        }
    }

    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        auto relevance = FPrimitiveViewRelevance{};
        relevance.bDrawRelevance = IsShown(view) && bOwnerVisible.load(std::memory_order_relaxed);
        relevance.bDynamicRelevance = true;
        relevance.bRenderInMainPass = ShouldRenderInMainPass();
        relevance.bShadowRelevance = false;
        MaterialRelevance.SetPrimitiveViewRelevance(relevance);
        return relevance;
    }

    virtual uint32 GetMemoryFootprint() const override
    {
        return static_cast<uint32>(sizeof(*this) + GetAllocatedSize() + Frame.Particles.GetAllocatedSize() +
            Frame.Custom.GetAllocatedSize() + Frame.Cells.GetAllocatedSize() + Outputs.GetAllocatedSize());
    }

private:
    mutable FCriticalSection Mutex;
    mutable std::unique_ptr<liberafx::RenderGraphEvaluator> Evaluator;
    mutable TArray<double> Outputs;
    mutable bool ContextDirty = true;
    FLiberaRenderGraphSpriteFrame Frame;
    liberafx::CoordinateBasis Basis;
    FSpriteSlots Slots;
    const FMaterialRenderProxy* MaterialProxy = nullptr;
    FMaterialRelevance MaterialRelevance;
    std::atomic<bool> bOwnerVisible = true;
};

namespace
{
struct FLiberaRenderGraphSpriteSceneProxyDesc final : FPrimitiveSceneProxyDesc
{
    UMaterialInterface* Material = nullptr;
    virtual void GetUsedMaterials(TArray<UMaterialInterface*>& outMaterials, bool) const override
    {
        if (Material) outMaterials.Add(Material);
    }
};
}

bool FLiberaRenderGraphSpritePrimitive::Create(ULiberaSpawnableComponent& owner, UMaterialInterface* material,
    std::shared_ptr<const liberafx::RenderGraphProgram> program, const liberafx::CoordinateBasis& basis, FString& error)
{
    check(IsInGameThread());
    auto* actor = owner.GetOwner();
    auto* world = actor ? actor->GetWorld() : nullptr;
    if (!actor || !world || !world->Scene || !material || !program)
    {
        error = TEXT("Render Graph Sprite primitive requires a world, a material and a Render Graph.");
        return false;
    }
    auto slots = FSpriteSlots{};
    slots.Position = Slot(*program, "position", 3);
    slots.Right = Slot(*program, "right", 3);
    slots.Up = Slot(*program, "up", 3);
    slots.Size = Slot(*program, "size", 2);
    slots.Color = Slot(*program, "color", 4);
    if (!slots.Valid())
    {
        error = TEXT("The renderer's Render Graph does not declare the Sprite outputs position, right, up, size and color.");
        return false;
    }
    auto evaluator = std::unique_ptr<liberafx::RenderGraphEvaluator>{};
    if (liberafx::RenderGraphEvaluator::create(program, evaluator) != liberafx::Result::Ok)
    {
        error = TEXT("Cannot create the Render Graph evaluator.");
        return false;
    }
    auto proxyDesc = FLiberaRenderGraphSpriteSceneProxyDesc{};
    proxyDesc.Scene = world->Scene;
    proxyDesc.World = world;
    proxyDesc.Owner = actor;
    proxyDesc.Component = &owner;
    // FPrimitiveSceneProxy reads it unconditionally (UE 5.7 asserts on null).
    proxyDesc.CustomPrimitiveData = &CustomPrimitiveData;
    proxyDesc.Material = material;
    proxyDesc.FeatureLevel = world->Scene->GetFeatureLevel();
    proxyDesc.Mobility = EComponentMobility::Movable;
    proxyDesc.CastShadow = false;
    proxyDesc.bCastDynamicShadow = false;
    proxyDesc.bCastStaticShadow = false;
    proxyDesc.bIsVisible = true;
    proxyDesc.bRenderInMainPass = true;
    Scene = world->Scene;
    OwnerObject.Reset(&owner);
    MaterialObject.Reset(material);
    const auto transform = FTransform(actor->GetActorLocation());
    const auto bounds = FBoxSphereBounds(FVector::ZeroVector, FVector(1), 1);
    SceneDesc.PrimitiveSceneData = &SceneData;
    SceneDesc.PrimitiveUObject = OwnerObject.Get();
    SceneDesc.Mobility = EComponentMobility::Movable;
    SceneDesc.RenderMatrix = transform.ToMatrixNoScale();
    SceneDesc.AttachmentRootPosition = transform.GetLocation();
    SceneDesc.LocalBounds = bounds;
    SceneDesc.Bounds = bounds.TransformBy(transform);
    WorldBounds = SceneDesc.Bounds;
    SceneData.SceneProxy = new FLiberaRenderGraphSpriteSceneProxy(proxyDesc, *material, std::move(evaluator), basis, slots);
    Scene->AddPrimitive(&SceneDesc);
    bAdded = true;
    return true;
}

void FLiberaRenderGraphSpritePrimitive::Submit(FLiberaRenderGraphSpriteFrame&& frame, const FBox& worldBounds)
{
    check(IsInGameThread());
    auto* proxy = static_cast<FLiberaRenderGraphSpriteSceneProxy*>(SceneDesc.GetSceneProxy());
    if (!bAdded || !Scene || !proxy)
    {
        return;
    }
    LiveCount = frame.Particles.Num();
    SubmittedBytes = uint64(frame.Particles.Num()) * sizeof(liberafx::RenderParticle) +
        uint64(frame.Custom.Num()) * sizeof(double) + uint64(frame.Cells.Num()) * sizeof(FLiberaRenderGraphSpriteCell);
    const auto box = worldBounds.IsValid ? worldBounds : FBox(FVector::ZeroVector, FVector::ZeroVector);
    const auto center = box.GetCenter();
    const auto local = FBoxSphereBounds(box.ShiftBy(-center));
    SceneDesc.RenderMatrix = FTranslationMatrix(center);
    SceneDesc.AttachmentRootPosition = center;
    SceneDesc.LocalBounds = local;
    SceneDesc.Bounds = local.TransformBy(FTransform(center));
    WorldBounds = SceneDesc.Bounds;
    Scene->UpdatePrimitiveTransform(&SceneDesc);
    auto moved = MakeUnique<FLiberaRenderGraphSpriteFrame>(MoveTemp(frame));
    ENQUEUE_RENDER_COMMAND(LiberaRenderGraphSpriteFrame)(
        [proxy, moved = MoveTemp(moved)](FRHICommandListImmediate&) mutable
        {
            proxy->SetFrame(MoveTemp(*moved));
        });
}

void FLiberaRenderGraphSpritePrimitive::SetVisible(bool visible)
{
    check(IsInGameThread());
    if (auto* proxy = static_cast<FLiberaRenderGraphSpriteSceneProxy*>(SceneDesc.GetSceneProxy()))
    {
        proxy->SetOwnerVisible(visible);
    }
}

void FLiberaRenderGraphSpritePrimitive::Remove()
{
    check(IsInGameThread());
    if (bAdded && Scene)
    {
        Scene->RemovePrimitive(&SceneDesc);
        Scene->ReleasePrimitive(&SceneDesc);
        bAdded = false;
        bRemovalPending = true;
        RemovalFence.BeginFence();
    }
}

FLiberaRenderGraphSpritePrimitive::~FLiberaRenderGraphSpritePrimitive()
{
    check(IsInGameThread());
    Remove();
    if (bRemovalPending)
    {
        RemovalFence.Wait();
    }
}
