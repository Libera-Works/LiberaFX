// #285 stage 2 (docs/design/render-graph-compute.md §1.1): a CPU Model Renderer drawn through the per-view GPU chain,
// as CPU sprites are (#151 fix 2b): the game thread packs the live particles, the GPU runs the draw's Render Graph, the
// sort and the model-instances kernel. The plugin never changes the user's materials, so the route follows them:
//   - every material already has the instanced-static-mesh usage: the compute-written instanced primitive (instanced-gpu);
//   - otherwise: the model's copies expanded into vertices (expanded-gpu; Render/LiberaGpuModelExpansion.h), the colour
//     as custom data in UV6 (xy) and UV7 (zw), never in the vertex colour.
// Without a GPU form (or with Libera.CpuModels.Gpu 0) the CPU path places the instances and the same rule picks the
// instanced primitive (instanced-cpu) or the expansion (expanded-cpu).
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/LbCoordinateBasis.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarLiberaCpuModelsGpu(TEXT("Libera.CpuModels.Gpu"), 1,
    TEXT("#285: CPU Model Renderers whose Render Graph lowered to a GPU program draw through the GPU chain (1, default) ")
    TEXT("or the CPU path (0: the reference the parity tests compare against)."));

namespace LiberaCpuGpuFrames
{
bool EffectToHostLanes(const liberafx::CoordinateBasis& basis, double lanes[16])
{
    static constexpr double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    FMemory::Memcpy(lanes, identity, sizeof(identity));
    return liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::CanonicalDrawTransform, true, lanes, 16, lanes) ==
        liberafx::Result::Ok;
}

// Whether a material can draw on an instanced primitive as it is: its base material has the instanced-static-mesh
// usage (the engine's default materials compile for every usage). Read only: the flag is never set here.
bool UsedWithInstances(const UMaterialInterface* material)
{
    const auto* base = material ? material->GetMaterial_Concurrent() : nullptr;
    return base && (base->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes) || base->IsDefaultMaterial());
}
}

bool FLiberaSpawnableRenderState::FImpl::MakeCpuGpuFrame(const FInstance& instance, const FCpuParticleDraw& system,
    int32 count, FPreparedCpuSprite& packed, const double context[16], const double view[16], const double projection[4],
    FLiberaGpuCpuSpriteFrame& frame) const
{
    frame.Count = count;
    frame.Particles = MoveTemp(packed.Particles);
    frame.Custom = MoveTemp(packed.Custom);
    // The CPU evaluator's view and draw context, and effect space to host (the basis) and the instance origin.
    double lanes[16];
    if (!LiberaCpuGpuFrames::EffectToHostLanes(Owner.EffectCoordinateBasis(), lanes)) return false;
    for (auto row = 0; row < 4; ++row)
    {
        for (auto column = 0; column < 4; ++column)
        {
            frame.View.M[row][column] = static_cast<float>(view[row * 4 + column]);
            frame.Draw.M[row][column] = static_cast<float>(context[row * 4 + column]);
            frame.EffectToHost.M[row][column] = static_cast<float>(lanes[row * 4 + column]);
        }
    }
    frame.HostOrigin = Owner.EffectOriginHost();
    if (packed.bBounds)
    {
        frame.Positions = packed.Positions;
        if (system.Mesh.IsValid())
        {
            const auto mesh = system.Mesh->GetBounds();
            frame.MeshCentre = mesh.Origin;
            frame.MeshExtent = mesh.BoxExtent;
        }
    }
    frame.Projection = FVector4f(static_cast<float>(projection[0]), static_cast<float>(projection[1]),
        static_cast<float>(projection[2]), static_cast<float>(projection[3]));
    frame.SizeScale = system.DrawScale;
    auto quality = liberafx::HostQualitySnapshot{};
    ReadLiberaQualitySnapshot(GFrameCounter, quality);
    // The GPU constant is tier + 1, 0 when the game has not provided one (reads High, as on the CPU).
    frame.QualityTier = quality.availability == liberafx::HostQualityAvailability::Unprovided ? 0u
        : static_cast<uint32>(quality.tier) + 1u;
    double lodFade[4];
    LiberaLodViews::LodFade(instance.Lod, system.Placement.LodEntry, lodFade); // #249
    frame.LodFade = FVector4f(1 - static_cast<float>(lodFade[0]), 1 - static_cast<float>(lodFade[1]),
        static_cast<float>(lodFade[2]), 0);
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReserveModelExpansion(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    const auto needed = FMath::Max(count, 1);
    if (batch.ModelExpansion && batch.ExpandedPrimitive && batch.ModelExpansion->GetCapacity() >= needed) return true;
    batch.ExpandedPrimitive.Reset();
    batch.ModelExpansion.Reset();
    auto reason = FString{};
    auto expansion = FLiberaGpuModelExpansion::Create(system.Mesh.Get(), LiberaCpuSpriteBatches::Capacity(needed), reason);
    if (!expansion)
        return Fail(FString::Printf(TEXT("The CPU model %s cannot be drawn: its materials lack \"Used with Instanced Static ")
            TEXT("Meshes\" and the mesh cannot be expanded into vertices instead (%s). Enable that usage on its materials, ")
            TEXT("or Allow CPU Access on %s."), *GetPathNameSafe(system.Mesh.Get()), *reason, *GetNameSafe(system.Mesh.Get())));
    if (expansion->CustomChannel() < 0)
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: a CPU model uses all 8 UV channels; its expanded copies carry no ")
            TEXT("custom data (UV6/UV7)."));
    auto materials = TArray<UMaterialInterface*>{};
    for (const auto& material : batch.ModelMaterials) materials.Add(material.Get());
    auto created = MakeUnique<FLiberaNativeExpandedModelPrimitive>();
    created->Placement = InstancePlacement(system.Placement, instance);
    if (!created->Create(Owner, expansion.ToSharedRef(), materials, Owner.EffectOriginHost()))
        return Fail(TEXT("Could not create the CPU model expansion primitive."));
    batch.ModelExpansion = MoveTemp(expansion);
    batch.ExpandedPrimitive = MoveTemp(created);
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuModelOnGpu(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count, const double context[16], const double view[16],
    const double projection[4], bool visible)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuModel_Gpu);
    auto* host = Owner.RenderHost();
    auto packed = FPreparedCpuSprite{};
    auto error = FString{};
    if (!host || !PackCpuSprite(*host, instance, system, batch, count, context, packed, error))
        return Fail(error.IsEmpty() ? FString(TEXT("CPU model Render Graph input read failed.")) : error);
    // Graph-driven material inputs (an Engine Model's material pins): this instance's source values.
    if (!UpdateModelMaterialInputs(instance, system.ModelDraw, batch.ModelMaterials)) return false;
    auto frame = MakeShared<FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>();
    if (!MakeCpuGpuFrame(instance, system, count, packed, context, view, projection, *frame))
        return Fail(TEXT("The CPU model coordinate basis cannot convert effect space."));
    // The CPU path's primitive and instances are not drawn meanwhile.
    batch.Primitive.Reset();
    batch.Transforms.Reset();
    batch.Colors.Reset();
    batch.ModelFrame = frame;
    auto& sprites = *system.GpuSprites;
    // Bounds (bounds.md): the position box grown by the models' measured reach; else the scene-wide box.
    auto margin = 0.0;
    const auto measured = frame->Positions.valid && sprites.ReachMargin(-1, margin);
    const auto bounds = measured
        ? FBoxSphereBounds(FBox(FVector(frame->Positions.min[0], frame->Positions.min[1], frame->Positions.min[2]) - FVector(margin),
            FVector(frame->Positions.max[0], frame->Positions.max[1], frame->Positions.max[2]) + FVector(margin)).ShiftBy(frame->HostOrigin))
        : FLiberaNativeInstancedMeshPrimitive::SceneWideBounds();
    if (batch.bModelInstanced)
    {
        batch.ExpandedPrimitive.Reset();
        batch.ModelExpansion.Reset();
        const auto needed = FMath::Max(count, 1);
        if (!batch.GpuSpritePrimitive || batch.GpuSpriteCapacity < needed)
        {
            const auto capacity = LiberaCpuSpriteBatches::Capacity(needed);
            auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
            for (const auto& material : batch.ModelMaterials) materials.Add(material.Get());
            auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            created->Placement = InstancePlacement(system.Placement, instance);
            batch.GpuSpritePrimitive.Reset();
            // Custom data 0-3: the Render Graph colour, as on the CPU path.
            if (!created->CreateForCompute(Owner, system.Mesh.Get(), materials, capacity, 4))
                return Fail(TEXT("Could not create the CPU model GPU primitive."));
            batch.GpuSpritePrimitive = MoveTemp(created);
            batch.GpuSpriteCapacity = capacity;
        }
        auto& primitive = *batch.GpuSpritePrimitive;
        primitive.SetComputeBounds(bounds);
        primitive.SetVisible(visible);
        primitive.LiveInstanceCount = count;
        // False only while the new primitive has no scene proxy yet (its zero-scale instances draw nothing).
        sprites.Write(primitive.GetScene(), primitive.GetSceneDesc(), batch.GpuSpriteCapacity, frame);
        batch.ModelRoute = TEXT("instanced-gpu");
        return true;
    }
    batch.GpuSpritePrimitive.Reset();
    batch.GpuSpriteCapacity = 0;
    if (!ReserveModelExpansion(instance, system, batch, count)) return false;
    batch.ExpandedPrimitive->SetBounds(bounds, frame->HostOrigin);
    batch.ExpandedPrimitive->SetVisible(visible);
    sprites.WriteExpanded(batch.ModelExpansion.ToSharedRef(), frame);
    batch.ModelRoute = TEXT("expanded-gpu");
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::PresentCpuModelExpanded(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, bool visible)
{
    batch.Primitive.Reset();
    batch.GpuSpritePrimitive.Reset();
    batch.GpuSpriteCapacity = 0;
    batch.ModelFrame.Reset();
    const auto count = batch.Transforms.Num();
    if (!ReserveModelExpansion(instance, system, batch, count)) return false;
    // Rows relative to the effect origin (as the GPU chain writes them), then the colour.
    const auto origin = Owner.EffectOriginHost();
    auto rows = TArray<FVector4f>{};
    rows.SetNumUninitialized(count * 4);
    auto box = FBox(ForceInit);
    const auto meshBox = system.Mesh.IsValid() ? system.Mesh->GetBoundingBox() : FBox(FVector::ZeroVector, FVector::ZeroVector);
    for (auto index = 0; index < count; ++index)
    {
        const auto matrix = batch.Transforms[index].ToMatrixWithScale();
        const auto translation = matrix.GetOrigin() - origin;
        for (auto row = 0; row < 3; ++row)
            rows[index * 4 + row] = FVector4f(float(matrix.M[0][row]), float(matrix.M[1][row]), float(matrix.M[2][row]),
                float(translation[row]));
        const auto& color = batch.Colors[index];
        rows[index * 4 + 3] = FVector4f(color.R, color.G, color.B, color.A);
        box += meshBox.TransformBy(matrix);
    }
    batch.ExpandedPrimitive->SetBounds(box.IsValid ? FBoxSphereBounds(box) : FBoxSphereBounds(origin, FVector::ZeroVector, 0), origin);
    batch.ExpandedPrimitive->SetVisible(visible);
    batch.ModelExpansion->WriteRows(MoveTemp(rows), count);
    batch.ModelRoute = TEXT("expanded-cpu");
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::CpuModelOnGpu(const FCpuParticleDraw& system)
{
    return system.GpuSprites && system.GpuProgram && system.ProceduralModel.IsEmpty() &&
        CVarLiberaCpuModelsGpu.GetValueOnGameThread() != 0;
}
