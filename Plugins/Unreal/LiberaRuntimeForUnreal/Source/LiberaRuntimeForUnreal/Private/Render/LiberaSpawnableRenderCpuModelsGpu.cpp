// #285 stage 2 (docs/design/render-graph-compute.md §1.1): a CPU Model Renderer drawn through the per-view GPU chain,
// as CPU sprites are (#151 fix 2b): the game thread packs the live particles, the GPU runs the draw's Render Graph, the
// sort and the model-instances kernel, into the compute-written instanced primitive (instanced-gpu); the colour is
// PerInstanceCustomData 0-3. Without a GPU form (or with Libera.CpuModels.Gpu 0) the CPU path places the instances
// (instanced-cpu). Instanced drawing needs "Used with Instanced Static Meshes" on every material; the editor sets it
// (EnsureUsedWithInstances), and where it cannot a material without it is not drawn and the warning names the material
// and the fix (CheckInstancedUsage).
#include "LiberaSpawnableRenderStateImpl.h"
#include "Gpu/LiberaGpuModelPlaces.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "HAL/IConsoleManager.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Misc/App.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaInstancedUsage, Log, All);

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
// usage (the engine's default materials compile for every usage). Read only.
bool UsedWithInstances(const UMaterialInterface* material)
{
    const auto* base = material ? material->GetMaterial_Concurrent() : nullptr;
    return base && (base->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes) || base->IsDefaultMaterial());
}

FString InstancedUsageFix(const UMaterialInterface* material, const TCHAR* what)
{
    const auto* base = material ? material->GetMaterial_Concurrent() : nullptr;
    const auto via = base && base != material ? FString::Printf(TEXT(" (its parent material %s)"), *GetPathNameSafe(base))
        : FString{};
    return FString::Printf(TEXT("a %s is not drawn: its material %s%s lacks \"Used with Instanced Static Meshes\". ")
        TEXT("Open %s, enable Usage > Used with Instanced Static Meshes and save it (the editor sets it when an effect ")
        TEXT("uses the material outside play in editor; a cooked game needs it saved)."), what, *GetPathNameSafe(material),
        *via, *GetNameSafe(base));
}

bool EnsureUsedWithInstances(const UMaterialInterface* material)
{
    if (UsedWithInstances(material)) return true;
    if (auto* editor = ILiberaEditorServices::Get()) editor->SetUsedWithInstances(material);
    return UsedWithInstances(material);
}
}

bool FLiberaSpawnableRenderState::FImpl::MakeCpuGpuFrame(const FInstance& instance, const FCpuParticleDraw& system,
    int32 count, FPreparedCpuSprite& packed, const double context[16], const double view[16], const double projection[4],
    FLiberaGpuCpuSpriteFrame& frame) const
{
    {
        // #388: the arrays that the render thread has read go back to the draw; everything else starts anew.
        auto particles = MoveTemp(frame.Particles);
        auto places = MoveTemp(frame.Places);
        frame = FLiberaGpuCpuSpriteFrame{};
        places.Reset();
        frame.Places = MoveTemp(places);
        frame.Particles = MoveTemp(packed.Particles);
        packed.Particles = MoveTemp(particles);
        packed.Particles.Reset();
    }
    frame.Count = count;
    frame.ParticleLayout = system.GpuProgram->particleLayout;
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
    ReadLiberaQualitySnapshot(GFrameCounter, quality, Owner.Effect().PreviewQualityTier);
    // The GPU constant is tier + 1, 0 when the game has not provided one (reads High, as on the CPU).
    frame.QualityTier = quality.availability == liberafx::HostQualityAvailability::Unprovided ? 0u
        : static_cast<uint32>(quality.tier) + 1u;
    const auto finish = Owner.HostFinishState(); // #290
    frame.Finish = FVector2f(finish.shaderTime(), finish.shaderProgress());
    if (system.RenderGraph->readsTime()) // #368, #562
    {
        const auto clock = Owner.HostScopeClock(instance.Container, instance.Id);
        frame.Time = float(clock.age);
        clock.shared(frame.Clock.data());
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadPlaces(const FInstance& instance, const FCpuParticleDraw& system,
    const LiberaCpuParticleRendering::FBatch& batch, int32 count, TArray<liberafx::CpuParticlePlace>& places) const
{
    places.Reset();
    if (!LiberaModelVelocity::IsAsked() || !FLiberaNativeInstancedMeshPrimitive::HasSolid(batch.ModelMaterials)) return false;
    places.SetNumUninitialized(count, EAllowShrinking::No);
    if (count == 0) return true;
    auto scope = liberafx::SpawnableScope{};
    if (instance.Container.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(instance.Container, scope.containerId);
        scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instance.Id);
    }
    uint8 id[16]{};
    LiberaNodeIdBytes(system.SystemId, id);
    const auto* host = Owner.RenderHost();
    auto written = std::size_t{};
    if (host && host->cpuParticlePlaces(scope, id, 0, static_cast<std::size_t>(count), places.GetData(), written) == liberafx::Result::Ok &&
        written == static_cast<std::size_t>(count)) return true;
    places.Reset();
    return false;
}

bool FLiberaSpawnableRenderState::FImpl::CheckInstancedUsage(FDraw& draw, const TCHAR* what)
{
    for (const auto& material : draw.Materials)
    {
        if (LiberaCpuGpuFrames::EnsureUsedWithInstances(material.Get())) continue;
        draw.NotDrawn = LiberaCpuGpuFrames::InstancedUsageFix(material.Get(), what);
        if (!NotDrawn.Contains(draw.NotDrawn))
        {
            NotDrawn.Add(draw.NotDrawn);
            UE_LOG(LogLiberaInstancedUsage, Warning, TEXT("LIBERA FX: %s: %s"), *Owner.Effect().GetPathName(), *draw.NotDrawn);
        }
        return false;
    }
    draw.NotDrawn.Reset();
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuModelOnGpu(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count, const double context[16], const double view[16],
    const double projection[4], bool visible)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuModel_Gpu);
    auto* host = Owner.RenderHost();
    if (!batch.ModelPacked) batch.ModelPacked = MakeShared<FPreparedCpuSprite>();
    auto& packed = *batch.ModelPacked;
    auto error = FString{};
    const auto& views = LiberaDrawViews::Filter(); // #285: the first view's read serves the others
    if (views.Index > 0 && PerViewPacked && PerViewPacked->Count == count) packed = *PerViewPacked;
    else if (!host || !PackCpuSprite(*host, instance, system, batch, count, context,
        instance.Procedural ? instance.Procedural->LocalTime() : 0.0f, packed, error))
        return Fail(error.IsEmpty() ? FString(TEXT("CPU model Render Graph input read failed.")) : error);
    if (views.IsSplit() && views.Index == 0) PerViewPacked = packed;
    // Graph-driven material inputs (an Engine Model's material pins): this instance's source values.
    if (!UpdateModelMaterialInputs(instance, system.ModelDraw, batch.ModelMaterials)) return false;
    batch.ModelFrame.Reset();
    if (batch.BatchMember) batch.BatchMember->Frame.Reset(); // the last frame is free as soon as the render thread has read it
    const auto frame = batch.KeptFrames.Take();
    if (!MakeCpuGpuFrame(instance, system, count, packed, context, view, projection, *frame))
        return Fail(TEXT("The CPU model coordinate basis cannot convert effect space."));
    const auto mesh = batch.ModelMesh->GetBounds(); // a Procedural Model's mesh is the batch's, not the definition's
    frame->MeshCentre = mesh.Origin;
    frame->MeshExtent = mesh.BoxExtent;
    if (ReadPlaces(instance, system, batch, count, frame->Places)) // #573
    {
        for (const auto& place : frame->Places) frame->PlaceRows = FMath::Max(frame->PlaceRows, place.slot + 1);
        frame->bPutElsewhere = Owner.WasPutElsewhere();
    }
    // The CPU path's primitive and instances are not drawn meanwhile.
    batch.Primitive.Reset();
    batch.Transforms.Reset();
    batch.Colors.Reset();
    batch.ModelFrame = frame;
    auto& sprites = *system.GpuSprites;
    // #394: models of many effects share one primitive and one run of the chain, as sprites do (#265). Not a Procedural Model: each
    // effect has a mesh of its own. Not a mesh with levels of detail: the engine picks one level for a whole primitive.
    // Not a sorted translucent model: a batch sorts the models of all its effects together, which overlapping effects would show.
    const auto placement = InstancePlacement(system.Placement, instance);
    const auto translucent = [&batch]
    {
        for (const auto& material : batch.ModelMaterials)
            if (!material || IsTranslucentBlendMode(material->GetBlendMode())) return true;
        return false;
    };
    if (system.ProceduralModel.IsEmpty() && batch.ModelMesh->GetNumLODs() == 1 && (system.SortMode == liberafx::ParticleSortMode::None || !translucent()) &&
        JoinsDrawBatch(system))
    {
        if (!batch.BatchMember) batch.BatchMember = MakeShared<FLiberaCpuSpriteBatchMember>();
        auto& member = *batch.BatchMember;
        member.bModel = true;
        member.bMirrored = batch.bMirrored;
        member.bProcedural = !system.ProceduralMaterial.IsEmpty();
        member.ModelMaterials = batch.ModelMaterials;
        member.Material.Reset(member.bProcedural ? Cast<UMaterialInstanceDynamic>(batch.ModelMaterials[0].Get()) : nullptr);
        member.Mesh.Reset(batch.ModelMesh.Get());
        member.ExtraFloats = LiberaInstanceParameters::ExtraFloats(system.Parameters, 0);
        SubmitToDrawBatch(system, batch.BatchMember.ToSharedRef(), frame, placement, visible, -1);
        batch.GpuSpritePrimitive.Reset();
        batch.GpuSpriteCapacity = 0;
        batch.ModelRoute = TEXT("instanced-gpu");
        return true;
    }
    batch.BatchMember.Reset();
    // Bounds (bounds.md): the position box grown by the models' measured reach; else the scene-wide box.
    auto margin = 0.0;
    const auto measured = frame->Positions.valid && sprites.ReachMargin(-1, margin);
    const auto bounds = measured
        ? FBoxSphereBounds(FBox(FVector(frame->Positions.min[0], frame->Positions.min[1], frame->Positions.min[2]) - FVector(margin),
            FVector(frame->Positions.max[0], frame->Positions.max[1], frame->Positions.max[2]) + FVector(margin)).ShiftBy(frame->HostOrigin))
        : FLiberaNativeInstancedMeshPrimitive::SceneWideBounds();
    const auto needed = FMath::Max(count, 1);
    if (!batch.GpuSpritePrimitive || batch.GpuSpriteCapacity < needed)
    {
        const auto capacity = LiberaCpuSpriteBatches::Capacity(needed);
        auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
        for (const auto& material : batch.ModelMaterials) materials.Add(material.Get());
        auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        created->Placement = placement;
        created->bVertexOffset = LiberaInstanceParameters::MovesVertices(system.Parameters);
        created->bSplitMirrored = true;
        batch.GpuSpritePrimitive.Reset();
        // Custom data 0-3: the Render Graph colour, as on the CPU path; #300: the material parameters from channel 16. No
        // float more without them: a material then gets the default of a parameter it reads, not an unwritten 0.
        if (!created->CreateForCompute(Owner, batch.ModelMesh.Get(), materials, capacity,
                LiberaInstanceParameters::ExtraFloats(system.Parameters, 0)))
            return Fail(TEXT("Could not create the CPU model GPU primitive."));
        batch.GpuSpritePrimitive = MoveTemp(created);
        batch.GpuSpriteCapacity = capacity;
    }
    auto& primitive = *batch.GpuSpritePrimitive;
    primitive.SetComputeBounds(bounds);
    primitive.SetVisible(visible);
    primitive.LiveInstanceCount = count;
    // False only while the new primitive has no scene proxy yet (new instances are hidden until the first write).
    if (batch.bMirrored) primitive.ExpectMirrored();
    if (const auto tables = frame->PlaceRows > 0 ? primitive.ReservePlaces(frame->PlaceRows) : 0u) // #573
    {
        liberafx::addPlaceEntries(batch.Places, tables, GFrameCounter, 0, nullptr, 0, nullptr, frame->bPutElsewhere);
        frame->PlaceMembers.Add(batch.Places);
    }
    primitive.WriteShares([&](auto& part, const auto& share)
        { sprites.Write(part.GetScene(), part.GetSceneDesc(), batch.GpuSpriteCapacity, frame, share); });
    batch.ModelRoute = TEXT("instanced-gpu");
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::CpuModelOnGpu(const FCpuParticleDraw& system)
{
    return system.GpuSprites && system.GpuProgram &&
        CVarLiberaCpuModelsGpu.GetValueOnGameThread() != 0;
}

void FLiberaSpawnableRenderState::GetNotDrawn(TArray<FString>& reasons) const
{
    reasons = Impl->NotDrawn;
}

void FLiberaSpawnableRenderState::GetUnmerged(TArray<FString>& reasons) const
{
    reasons = Impl->Unmerged;
}
