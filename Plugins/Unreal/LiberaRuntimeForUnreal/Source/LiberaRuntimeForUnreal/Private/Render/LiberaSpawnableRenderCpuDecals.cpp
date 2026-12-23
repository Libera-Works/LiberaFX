// #171 CPU Decal Renderer (docs/site/decal-renderer.md): evaluates the decal Render Graph (position, xAxis, yAxis,
// zAxis, size, color) per particle and places one UDecalComponent per particle. #175 the GPU Decal Renderer places its
// read-back rows the same way (UpdateGpuDecals). The Libera box projects along its
// -Y axis; an Unreal decal projects along its local +X and shows its picture with U along its local Z and V, which runs
// down the picture, along its local Y. #438: in every engine a picture's right side is the box's +X and its top the box's
// +Z, so the decal's Y is the box's -Z, its Z the box's X, and DecalSize is the half extents (depth, length, width).
// Color goes to the decal's Decal Color (alpha fades it in a material that reads it); Max angle has no Unreal decal
// setting and is ignored (docs/site/engine-differences.md).
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSharedMaterials.h"
#include "LiberaSpriteMaterials.h"
#include "MaterialDomain.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "Runtime/Launch/Resources/Version.h"

namespace LiberaCpuDecals
{
// A box without a volume (a size of 0, a dead slot's zero row) or not finite: it places no decal.
bool Empty(const double (&box)[16])
{
    const auto determinant = FMatrix(FPlane(box[0], box[4], box[8], 0), FPlane(box[1], box[5], box[9], 0),
        FPlane(box[2], box[6], box[10], 0), FPlane(0, 0, 0, 1)).Determinant();
    return !FMath::IsFinite(determinant) || FMath::Abs(determinant) < 1e-12;
}
}

bool FLiberaSpawnableRenderState::FImpl::ReadCpuDecal(const liberafx::draw::Draw& description, FCpuParticleDraw& draw)
{
    // Core checked the Render Graph's outputs, the framebuffer target and that the Material is an Engine Material.
    draw.Id = Guid(description.nodeId);
    draw.SystemId = Guid(description.systemNodeId);
    draw.RenderGraph = description.renderGraph;
    for (auto slot = 0; slot < 6; ++slot) draw.DecalSlots[slot] = description.renderSlots[slot];
    if (description.drawMatrix)
        for (const auto& row : *description.drawMatrix) draw.DrawRows.Add(Guid(row));
    if (!description.materials.empty())
    {
        if (!ReadEngineMaterial(description.materials, description.textures, description.inputs, false, draw.SpriteMaterial))
            return false;
        draw.Material.Reset(draw.SpriteMaterial.Materials[0].Get());
        draw.bCustomMaterial = true;
    }
    draw.bDecal = true;
    return true;
}

UMaterialInstanceDynamic* FLiberaSpawnableRenderState::FImpl::MakeDecalMaterial(const FCpuParticleDraw& system)
{
    // The Engine Material (a Deferred Decal material), or the shipped default decal material (Decal Color x shape). With
    // no Engine Material the shape is white: the whole box in the decal colour (#282: the engine adds no shape).
    auto error = FString{};
    auto* base = system.Material.IsValid() ? system.Material.Get() : LiberaSpriteMaterials::DefaultDecal(error);
    if (!base) base = UMaterial::GetDefaultMaterial(MD_DeferredDecal);
    auto* material = base ? UMaterialInstanceDynamic::Create(base, GetTransientPackage()) : nullptr;
    if (!material) return nullptr;
    if (!system.Material.IsValid()) material->SetTextureParameterValue(TEXT("Texture"), MakeWhiteTexture());
    for (const auto& input : system.SpriteMaterial.Inputs)
    {
        if (!input.bMaterial) continue;
        if (input.Kind == TEXT("scalar")) material->SetScalarParameterValueByInfo(input.Parameter, input.Defaults.X);
        else material->SetVectorParameterValueByInfo(input.Parameter,
            FLinearColor(input.Defaults.X, input.Defaults.Y, input.Defaults.Z, input.Defaults.W));
    }
    for (const auto& texture : system.SpriteMaterial.Textures)
        material->SetTextureParameterValueByInfo(texture.Parameter, texture.Texture.Get());
    return LiberaSharedMaterials::Share(material); // #300: nothing sets it later; the colour is the component's
}

bool FLiberaSpawnableRenderState::FImpl::PlaceDecal(FLiberaDecalPool& pool, int32 index, const double box[16],
    const FLinearColor& color, UMaterialInterface* material)
{
    double host[16];
    // #162: the box's columns are lengths in metres (axes times size), so the basis multiplies from the left only
    // (CanonicalDrawTransform); a conjugation would keep them as metre numbers and draw a 1 m decal 1 cm wide.
    if (liberafx::convertCoordinates(Owner.EffectCoordinateBasis(), liberafx::SpatialValueKind::CanonicalDrawTransform, true, box,
            16, host) != liberafx::Result::Ok)
        return false;
    const auto column = [&host](int32 c) { return FVector(host[c], host[4 + c], host[8 + c]); };
    const auto width = column(0), depth = column(1), length = column(2);
    const auto center = column(3) + Owner.EffectOriginHost(); // #144 stage 5: relative to O -> host world, in double
    auto* decal = pool.At(index, material);
    if (!decal) return false;
    if (depth.IsNearlyZero() || length.IsNearlyZero())
    {
        decal->SetVisibility(false);
        return true;
    }
    const auto rotation = FRotationMatrix::MakeFromXY(-depth, -length).ToQuat();
    decal->SetWorldLocationAndRotation(center, rotation);
    decal->DecalSize = FVector(depth.Size() * 0.5, length.Size() * 0.5, width.Size() * 0.5);
    decal->MarkRenderStateDirty();
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 3)
    decal->SetDecalColor(color);
#endif
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuDecal(const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    auto* actor = Owner.GetOwner();
    if (!actor) return Fail(TEXT("A CPU decal renderer has no actor."));
    auto* material = MakeDecalMaterial(system);
    if (!material) return Fail(TEXT("Could not create a decal material."));
    batch.Material.Reset(material);
    auto evaluator = std::unique_ptr<liberafx::RenderGraphEvaluator>{};
    if (!system.RenderGraph || liberafx::RenderGraphEvaluator::create(system.RenderGraph, evaluator) != liberafx::Result::Ok)
        return Fail(TEXT("Could not create the CPU decal Render Graph evaluator."));
    batch.ModelEvaluator = std::move(evaluator);
    batch.Decals = MakeUnique<FLiberaDecalPool>(*actor);
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuDecal(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    auto* actor = Owner.GetOwner();
    auto* root = actor ? actor->GetRootComponent() : nullptr;
    if (!actor || !batch.ModelEvaluator || !batch.Decals) return Fail(TEXT("A CPU decal batch lost its actor or evaluator."));
    // Simulation space -> host world: the authored Draw Matrix (identity when unconnected), as for models.
    auto drawWorld = Owner.EffectToWorldMatrix();
    if (!system.DrawRows.IsEmpty())
    {
        for (auto row = 0; row < 4; ++row)
        {
            FVector4 value;
            auto width = int32{};
            const auto read = instance.Container.IsValid()
                ? Owner.ReadChildValue(instance.Container, instance.Id, system.DrawRows[row], value, width)
                : Owner.ReadRootValue(system.DrawRows[row], value, width);
            if (read != ELiberaRuntimeResult::Ok || width != 4 || !Finite(value))
                return Fail(TEXT("Could not read CPU decal Draw Matrix."));
            for (auto column = 0; column < 4; ++column) drawWorld.M[column][row] = value[column];
        }
        drawWorld = drawWorld * Owner.EffectToWorldMatrix();
    }
    const auto effectDraw = drawWorld * Owner.EffectToWorldMatrix().Inverse();
    double context[16];
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) context[row * 4 + column] = effectDraw.M[column][row];
    // #162 one rule in every engine (Unity, Godot, GPU): Render Particle Size carries the renderer's Draw scale only,
    // never the owner's or the Draw Matrix's scale.
    auto& evaluator = *batch.ModelEvaluator;
    if (evaluator.setContext(context, 1.0) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU decal Draw Matrix."));
    auto view = std::array<double, 16>{};
    auto projection = std::array<double, 4>{};
    if (!ReadRenderGraphView(view.data(), projection.data(), instance.Definition->RenderView) ||
        evaluator.setView(view.data(), projection.data()) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU decal Render View."));
    // #249: decals do not fade in Unreal: engine decal components cannot be hidden per view, so a decal reads LOD Fade
    // as fully shown and switches at once at a LOD border (quality-lod.md §8.2.8, engine differences).
    if (SetLiberaRenderGraphQuality(evaluator, Owner, instance.Container, instance.Id) != liberafx::Result::Ok) return Fail(TEXT("Could not set the CPU decal quality tier."));
    const auto& program = evaluator.program();
    const auto customStride = static_cast<int32>(program.customSlotCount());
    const auto stride = static_cast<int32>(program.stride());
    auto particles = TArray<liberafx::RenderParticle>{};
    auto custom = TArray<double>{};
    auto outputs = TArray<double>{};
    particles.SetNumUninitialized(count);
    custom.SetNumZeroed(count * customStride);
    outputs.SetNumUninitialized(count * stride);
    for (auto offset = 0; offset < count; offset += 256)
    {
        const auto chunk = FMath::Min(256, count - offset);
        SIZE_T written = 0;
        if (Owner.ReadCpuParticleRender(instance.Container, instance.Id, system.SystemId, offset, particles.GetData() + offset,
                chunk, written, customStride ? custom.GetData() + offset * customStride : nullptr, customStride) !=
                ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk))
            return Fail(TEXT("CPU decal Render Graph input read failed."));
    }
    if (count > 0 && evaluator.evaluate(particles.GetData(), static_cast<std::size_t>(count),
            customStride ? custom.GetData() : nullptr, static_cast<std::size_t>(customStride), outputs.GetData()) != liberafx::Result::Ok)
        return Fail(TEXT("CPU decal Render Graph evaluation failed."));
    // #146/#185: engine decals cannot be hidden per view; they draw while some view draws their LOD entry.
    const auto visible = (!root || root->IsVisible()) && !actor->IsHidden() && !BudgetHidden() &&
        LiberaLodViews::DrawnAnywhere(instance.Lod, system.Placement.LodEntry);
    const auto* slots = system.DecalSlots;
    auto* material = batch.Material.Get();
    auto shown = 0;
    for (auto index = 0; index < count; ++index)
    {
        const auto* row = outputs.GetData() + index * stride;
        // The box in effect space: columns are the axes times the size (metres), then the center.
        double box[16]{};
        for (auto axis = 0; axis < 3; ++axis)
            for (auto lane = 0; lane < 3; ++lane) box[lane * 4 + axis] = row[slots[1 + axis] + lane] * row[slots[4] + axis];
        for (auto lane = 0; lane < 3; ++lane) box[lane * 4 + 3] = row[slots[0] + lane];
        box[15] = 1;
        if (LiberaCpuDecals::Empty(box)) continue;
        if (!PlaceDecal(*batch.Decals, shown, box, FLinearColor(row[slots[5]], row[slots[5] + 1], row[slots[5] + 2], row[slots[5] + 3]),
                material))
            return Fail(TEXT("CPU decal transform is not finite, or an engine decal could not be created."));
        ++shown;
    }
    batch.Decals->Show(shown, visible);
    return true;
}

void FLiberaSpawnableRenderState::FImpl::UpdateGpuDecals(FInstance& instance, int32 index, ULiberaGpuEffectRuntime& runtime,
    bool visible, const FMatrix& inverseView, const FVector& origin, const FVector4d& projection, float time)
{
    const auto& model = instance.Definition->GpuModels[index];
    const auto* found = instance.GpuDecals.Find(index);
    auto* pool = found ? found->Get() : nullptr;
    if (!pool) return;
    // The newest rows that arrived (effect world, the Draw Matrix applied on the GPU); a dead slot's zero row places nothing.
    auto rows = TArray<float>{};
    auto stride = 0;
    int32 slots[6];
    if (runtime.ConsumeDecalRows(model.FlowId, rows, stride, slots) && stride > 0)
    {
        auto* material = instance.GpuModelMaterials.IsValidIndex(index) && !instance.GpuModelMaterials[index].IsEmpty()
            ? instance.GpuModelMaterials[index][0].Get() : nullptr;
        auto shown = 0;
        for (auto offset = 0; offset + stride <= rows.Num(); offset += stride)
        {
            const auto* row = rows.GetData() + offset;
            double box[16]{};
            for (auto axis = 0; axis < 3; ++axis)
                for (auto lane = 0; lane < 3; ++lane) box[lane * 4 + axis] = double(row[slots[1 + axis] + lane]) * row[slots[4] + axis];
            for (auto lane = 0; lane < 3; ++lane) box[lane * 4 + 3] = row[slots[0] + lane];
            box[15] = 1;
            if (LiberaCpuDecals::Empty(box)) continue;
            if (!PlaceDecal(*pool, shown, box, FLinearColor(row[slots[5]], row[slots[5] + 1], row[slots[5] + 2], row[slots[5] + 3]),
                    material))
                continue;
            ++shown;
        }
        instance.GpuDecalCounts.FindOrAdd(index) = shown;
    }
    pool->Show(instance.GpuDecalCounts.FindRef(index), visible);
    runtime.RequestDecalRows(model.FlowId, inverseView, origin, projection, time);
}
