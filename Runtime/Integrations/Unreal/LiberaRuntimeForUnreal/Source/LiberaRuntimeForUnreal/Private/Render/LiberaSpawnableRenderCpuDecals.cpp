// #171 CPU Decal Renderer (docs/site/decal-renderer.md): evaluates the decal Render Graph (position, xAxis, yAxis,
// zAxis, size, color) per particle and places one UDecalComponent per particle. The Libera box projects along its
// -Y axis; an Unreal decal projects along its local +X, so its X is the box's -Y and DecalSize is the half extents
// (depth, width, length). Color goes to the decal's Decal Color (alpha fades it in a material that reads it); Max
// angle has no Unreal decal setting and is ignored (docs/site/engine-differences.md).
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/LbCoordinateBasis.h"
#include "Runtime/Launch/Resources/Version.h"

bool FLiberaSpawnableRenderState::FImpl::ReadCpuDecal(const liberafx::draw::Draw& description, FCpuParticleDraw& draw)
{
    // Core checked the Render Graph's outputs, the framebuffer target and that the Material is an Engine Material.
    draw.Id = Guid(description.nodeId);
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

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuDecal(const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    auto* actor = Owner.GetOwner();
    if (!actor) return Fail(TEXT("A CPU decal renderer has no actor."));
    // The Engine Material (a Deferred Decal material), or the engine's default decal material.
    auto* base = system.Material.IsValid() ? system.Material.Get() : UMaterial::GetDefaultMaterial(MD_DeferredDecal);
    auto* material = base ? UMaterialInstanceDynamic::Create(base, &Owner) : nullptr;
    if (!material) return Fail(TEXT("Could not create a decal material."));
    for (const auto& input : system.SpriteMaterial.Inputs)
    {
        if (!input.bMaterial) continue;
        if (input.Kind == TEXT("scalar")) material->SetScalarParameterValueByInfo(input.Parameter, input.Defaults.X);
        else material->SetVectorParameterValueByInfo(input.Parameter,
            FLinearColor(input.Defaults.X, input.Defaults.Y, input.Defaults.Z, input.Defaults.W));
    }
    for (const auto& texture : system.SpriteMaterial.Textures)
        material->SetTextureParameterValueByInfo(texture.Parameter, texture.Texture.Get());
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
    const auto basis = Owner.EffectCoordinateBasis();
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
    if (SetLiberaRenderGraphQuality(evaluator) != liberafx::Result::Ok) return Fail(TEXT("Could not set the CPU decal quality tier."));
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
        if (Owner.ReadCpuParticleRender(instance.Container, instance.Id, system.Id, offset, particles.GetData() + offset,
                chunk, written, customStride ? custom.GetData() + offset * customStride : nullptr, customStride) !=
                ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk))
            return Fail(TEXT("CPU decal Render Graph input read failed."));
    }
    if (count > 0 && evaluator.evaluate(particles.GetData(), static_cast<std::size_t>(count),
            customStride ? custom.GetData() : nullptr, static_cast<std::size_t>(customStride), outputs.GetData()) != liberafx::Result::Ok)
        return Fail(TEXT("CPU decal Render Graph evaluation failed."));
    const auto visible = (!root || root->IsVisible()) && !actor->IsHidden();
    const auto hostOrigin = Owner.EffectOriginHost();
    const auto* slots = system.DecalSlots;
    auto* material = batch.Material.Get();
    for (auto index = 0; index < count; ++index)
    {
        const auto* row = outputs.GetData() + index * stride;
        // The box in effect space: columns are the axes times the size (metres), then the center.
        double box[16]{};
        for (auto axis = 0; axis < 3; ++axis)
            for (auto lane = 0; lane < 3; ++lane) box[lane * 4 + axis] = row[slots[1 + axis] + lane] * row[slots[4] + axis];
        for (auto lane = 0; lane < 3; ++lane) box[lane * 4 + 3] = row[slots[0] + lane];
        box[15] = 1;
        double host[16];
        // #162: the box's columns are lengths in metres (axes times size), so the basis multiplies from the left only
        // (CanonicalDrawTransform); a conjugation would keep them as metre numbers and draw a 1 m decal 1 cm wide.
        if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::CanonicalDrawTransform, true, box, 16, host) !=
            liberafx::Result::Ok)
            return Fail(TEXT("CPU decal transform is not finite."));
        const auto column = [&host](int32 c) { return FVector(host[c], host[4 + c], host[8 + c]); };
        const auto width = column(0), depth = column(1), length = column(2);
        const auto center = column(3) + hostOrigin; // #144 stage 5: relative to O -> host world, in double
        auto* decal = batch.Decals->At(index, material);
        if (!decal) return Fail(TEXT("Could not create an engine decal."));
        if (depth.IsNearlyZero() || width.IsNearlyZero())
        {
            decal->SetVisibility(false);
            continue;
        }
        // Unreal projects along local +X: the box's -Y. Local Y follows the box's width (X).
        const auto rotation = FRotationMatrix::MakeFromXY(-depth, width).ToQuat();
        decal->SetWorldLocationAndRotation(center, rotation);
        decal->DecalSize = FVector(depth.Size() * 0.5, width.Size() * 0.5, length.Size() * 0.5);
        decal->MarkRenderStateDirty();
        const auto color = FLinearColor(row[slots[5]], row[slots[5] + 1], row[slots[5] + 2], row[slots[5] + 3]);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 3)
        decal->SetDecalColor(color);
#endif
    }
    batch.Decals->Show(count, visible);
    return true;
}
