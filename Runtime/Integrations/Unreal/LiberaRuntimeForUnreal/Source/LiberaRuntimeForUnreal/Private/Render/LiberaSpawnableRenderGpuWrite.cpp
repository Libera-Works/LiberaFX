// GPU models, sprites and surfaces each frame: their LOD Fade groups and per-view copies (#249, #285) and the Render Graph
// written into the GPU Scene.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralScope.h"
#include "Engine/StaticMesh.h"
#include "SceneInterface.h"

bool FLiberaSpawnableRenderState::FImpl::MaterialReadsLodFade(const FInstance& instance, int32 entry, const FCpuParticleDraw& system,
    const FDraw& model) const
{
    // A slot is one texture for every view and decals are not per view: both read fully shown (§8.2.8).
    if (!instance.Lod || entry == liberafx::levels::kLbNoLevels || !system.TargetSlot.IsNone() || system.bDecal) return false;
    if (!system.ProceduralMaterial.IsEmpty())
        return instance.Procedural && instance.Procedural->ReadsLodFade(system.ProceduralMaterial);
    const auto reads = [](const FDraw& draw)
    {
        return draw.Materials.ContainsByPredicate([](const TStrongObjectPtr<UMaterialInterface>& material)
            { return LiberaMaterialLodFade::Reads(material.Get()); });
    };
    return reads(system.SpriteMaterial) || reads(model);
}

void FLiberaSpawnableRenderState::FImpl::SetMaterialLodFade(const FInstance& instance, int32 entry,
    LiberaCpuParticleRendering::FBatch& drawn) const
{
    double fade[4];
    LiberaLodViews::LodFade(instance.Lod, entry, fade);
    const auto stored = LiberaMaterialLodFade::Stored(fade);
    LiberaCpuParticleRendering::ForEach(drawn, [&stored](LiberaCpuParticleRendering::FBatch& part)
    {
        if (part.Primitive) part.Primitive->SetLodFade(stored);
        if (part.GpuSpritePrimitive) part.GpuSpritePrimitive->SetLodFade(stored);
        if (part.MetaballPrimitive) part.MetaballPrimitive->SetLodFade(stored);
    });
}

bool FLiberaSpawnableRenderState::FImpl::CreateGpuFadeVariant(FInstance& instance, int32 index, int32 variant,
    FInstance::FGpuFadeVariant& out)
{
    const auto& model = instance.Definition->GpuModels[index];
    auto* runtime = GpuModelRuntime(instance, model.GpuIndex);
    if (!runtime) return Fail(TEXT("A GPU renderer lost its GPU program."));
    auto placement = InstancePlacement(model.Placement, instance);
    if (!placement.Views.IsSplit()) // #285: a copy per view is not a LOD Fade group
        placement.FadeToken = LiberaLodViews::FadeToken(instance.Lod, model.Placement.LodEntry, variant);
    if (model.bMetaball || model.bRibbonSurface)
    {
        auto* material = instance.GpuSpriteMaterials.IsValidIndex(index) ? instance.GpuSpriteMaterials[index].Get() : nullptr;
        auto* world = Owner.GetWorld();
        if (!material || !world || !world->Scene) return Fail(TEXT("Could not create a GPU surface for a LOD Fade group."));
        out.Surface = MakeShared<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>(world->Scene->GetFeatureLevel(),
            uint32(model.bRibbonSurface ? runtime->GetTopologySurfaceMaxVertices(model.TopologyIndex)
                : runtime->GetMetaballMaxVertices(model.FlowId)));
        out.SurfacePrimitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
        out.SurfacePrimitive->Placement = placement;
        const auto origin = FTransform(Owner.EffectOriginHost());
        if (!out.SurfacePrimitive->Create(Owner, material, origin, nullptr, {}, out.Surface))
            return Fail(TEXT("Could not register a GPU surface for a LOD Fade group."));
        out.SurfacePrimitive->SetLocalBounds(FBoxSphereBounds(FVector::ZeroVector, FVector(HALF_WORLD_MAX), HALF_WORLD_MAX));
        out.SurfacePrimitive->SetTransform(origin);
        return true;
    }
    auto overrides = TArray<TObjectPtr<UMaterialInterface>>{};
    if (instance.GpuModelMaterials.IsValidIndex(index))
        for (const auto& material : instance.GpuModelMaterials[index]) overrides.Add(material.Get());
    auto* mesh = model.bSprite ? model.Sprite.Mesh.Get()
        : !model.ProceduralModel.IsEmpty() && instance.GpuProceduralMeshes.IsValidIndex(index)
            ? instance.GpuProceduralMeshes[index].Get() : model.Draw.Mesh.Get();
    out.Model = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
    out.Model->Placement = placement;
    const auto created = model.bSprite
        ? out.Model->CreateForCompute(Owner, mesh, overrides, runtime->GetStepInstanceCount(model.FlowId),
            LiberaSpriteMaterials::kLbSystemChannels)
        : out.Model->CreateForCompute(Owner, mesh, overrides, runtime->GetParticleCapacity());
    return created || Fail(TEXT("Could not register a GPU primitive for a LOD Fade group."));
}

bool FLiberaSpawnableRenderState::FImpl::CreateGpuProceduralModel(FInstance& instance, int32 index, UStaticMesh* mesh)
{
    const auto& model = instance.Definition->GpuModels[index];
    auto* runtime = GpuModelRuntime(instance, model.GpuIndex);
    auto* material = instance.GpuSpriteMaterials[index].IsValid() ? instance.GpuSpriteMaterials[index].Get()
        : MakeSpriteMaterial(model.Sprite);
    if (!runtime || !material) return Fail(TEXT("Could not create a GPU Procedural Model material."));
    auto overrides = TArray<TObjectPtr<UMaterialInterface>>{material};
    auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
    primitive->Placement = InstancePlacement(model.Placement, instance);
    if (!primitive->CreateForCompute(Owner, mesh, overrides, runtime->GetParticleCapacity()))
        return Fail(TEXT("Could not register a GPU Procedural Model primitive."));
    instance.GpuModels[index] = MoveTemp(primitive);
    instance.GpuModelMaterials[index] = {TStrongObjectPtr<UMaterialInterface>(material)};
    instance.GpuSpriteMaterials[index].Reset(material);
    if (instance.GpuProceduralMeshes.Num() <= index) instance.GpuProceduralMeshes.SetNum(index + 1);
    instance.GpuProceduralMeshes[index] = mesh;
    return true;
}

// Each GPU model's and sprite's instances for this frame: its Render Graph for the render camera, written into the GPU Scene.
void FLiberaSpawnableRenderState::FImpl::WriteGpuModels()
{
    auto* world = Owner.GetWorld();
    auto inverseView = FMatrix::Identity;
    auto origin = FVector::ZeroVector;
    auto projection = LiberaDefaultHostProjection();
    // #128: each scope evaluates for the camera of its Render View.
    const auto readCamera = [&](FName view)
    {
        inverseView = FMatrix::Identity;
        origin = FVector::ZeroVector;
        projection = LiberaDefaultHostProjection();
        auto rotation = FQuat::Identity;
        if (ReadRenderCamera(origin, rotation, projection, view))
        {
            // Unreal view axes: X right, Y up, Z forward.
            const auto axes = FRotationMatrix(rotation.Rotator());
            inverseView = FMatrix(axes.GetUnitAxis(EAxis::Y), axes.GetUnitAxis(EAxis::Z), axes.GetUnitAxis(EAxis::X), origin);
        }
    };
    const auto time = world ? float(world->GetTimeSeconds()) : 0.0f;
    const auto* actor = Owner.GetOwner();
    const auto* root = actor ? actor->GetRootComponent() : nullptr;
    const auto visible = actor && !actor->IsHidden() && !BudgetHidden() && (!root || root->IsVisible());
    for (const auto& instance : Instances)
    {
        // #181: GPU ribbons with a Procedural Material sample its texture (white until the scope has one).
        for (const auto& texture : instance->Definition->GpuTopologyTextures)
            if (auto* runtime = GpuModelRuntime(*instance, texture.GpuIndex))
                runtime->SetTopologyTexture(texture.TopologyIndex, instance->Procedural
                    ? instance->Procedural->GetResourceTexture(texture.ProceduralMaterial) : nullptr);
        if (!instance->GpuModels.IsEmpty()) readCamera(instance->Definition->RenderView);
        // #249: GPU Render Graphs that read LOD Fade take part in the transition windows and get their draw's value.
        if (instance->Lod)
        {
            auto fade = FLiberaGpuLodFades{};
            for (const auto& model : instance->Definition->GpuModels)
                // Decals do not fade (engine decal components are not per view): they read fully shown (§8.2.8).
                if (auto* runtime = GpuModelRuntime(*instance, model.GpuIndex); runtime && !model.bDecal && runtime->ReadsLodFade(model.FlowId))
                {
                    LiberaLodViews::MarkFades(instance->Lod, model.Placement.LodEntry);
                    LiberaLodViews::GpuFades(instance->Lod, model.Placement.LodEntry, fade);
                    runtime->SetLodFade(model.FlowId, fade);
                }
            for (auto index = 0; index < instance->Gpu.Num(); ++index)
            {
                auto* runtime = instance->Gpu[index].Get();
                if (!runtime || (instance->GpuRuntimeIsFluid.IsValidIndex(index) && instance->GpuRuntimeIsFluid[index])) continue;
                for (auto topology = 0; topology < runtime->GetTopologyCount(); ++topology)
                    if (runtime->TopologyReadsLodFade(topology))
                    {
                        const auto entry = runtime->TopologyLodEntry(topology);
                        LiberaLodViews::MarkFades(instance->Lod, entry);
                        LiberaLodViews::GpuFades(instance->Lod, entry, fade);
                        runtime->SetTopologyLodFade(topology, fade);
                    }
            }
        }
        for (auto index = 0; index < instance->GpuModels.Num(); ++index)
        {
            const auto& model = instance->Definition->GpuModels[index];
            const auto& primitive = instance->GpuModels[index];
            if (model.bDecal)
            {
                // #254 (quality-lod.md §8.1.5): no view draws the decals: no Render Graph, no read-back, none shown.
                const auto id = instance->Definition->GpuNodeIds.IsValidIndex(model.GpuIndex)
                    ? instance->Definition->GpuNodeIds[model.GpuIndex] : FGuid{};
                if (!ShouldBuildDraw(*instance, id, 7u | (uint32(index) << 8), -1000.0f, true, model.Placement.LodEntry))
                {
                    if (const auto* pool = instance->GpuDecals.Find(index); pool && *pool) (*pool)->Show(0, false);
                    continue;
                }
                if (auto* runtime = GpuModelRuntime(*instance, model.GpuIndex))
                    UpdateGpuDecals(*instance, index, *runtime, visible &&
                        LiberaLodViews::DrawnAnywhere(instance->Lod, model.Placement.LodEntry), // #146/#185
                        inverseView, origin, projection, time);
                continue;
            }
            if (!primitive && !(model.bSprite ? model.Sprite.SpriteMaterial.NotDrawn : model.Draw.NotDrawn).IsEmpty())
                continue; // #285: not drawn (no instanced usage on its material)
            if (model.bSprite && !model.Sprite.TargetSlot.IsNone())
            {
                SubmitGpuSpriteTarget(*instance, index,
                    visible && LiberaLodViews::DrawnAnywhere(instance->Lod, model.Placement.LodEntry)); // #146/#185
                continue;
            }
            // #181: a Procedural Model whose triangles changed: its rebuilt mesh replaces the primitive.
            if (!model.ProceduralModel.IsEmpty() && instance->Procedural)
            {
                auto error = FString{};
                auto* mesh = instance->Procedural->GetModelMesh(model.ProceduralModel, error);
                if (mesh && (!instance->GpuProceduralMeshes.IsValidIndex(index) || instance->GpuProceduralMeshes[index].Get() != mesh))
                {
                    instance->GpuFadeVariants.Remove(index); // #249 recreated with the new mesh
                    if (!CreateGpuProceduralModel(*instance, index, mesh)) continue;
                }
            }
            if ((model.bSprite || model.bMetaball || !model.ProceduralModel.IsEmpty()) && !model.Sprite.ProceduralMaterial.IsEmpty() && instance->Procedural &&
                instance->GpuSpriteMaterials.IsValidIndex(index) && instance->GpuSpriteMaterials[index].IsValid())
            {
                auto* material = instance->GpuSpriteMaterials[index].Get();
                if (auto* texture = instance->Procedural->GetResourceTexture(model.Sprite.ProceduralMaterial))
                    material->SetTextureParameterValue(TEXT("Texture"), texture);
                instance->Procedural->BindMaterial(model.Sprite.ProceduralMaterial, material);
            }
            // #133: Fixed bounds follow the owner, Camera bounds (#128) the drawing camera; the CPU never measures GPU geometry.
            if (primitive) primitive->RefreshBounds();
            const auto surface = model.bMetaball || model.bRibbonSurface;
            if (surface && instance->GpuMetaballs.IsValidIndex(index) && instance->GpuMetaballs[index])
                instance->GpuMetaballs[index]->RefreshBounds();
            // #135: skip the Render Graph and instance writes of a card the engine has not drawn for 2 frames (the
            // simulation ran in Tick). Without Fixed bounds the primitive covers the world and is never culled.
            {
                const auto* drawn = surface && instance->GpuMetaballs.IsValidIndex(index)
                    ? instance->GpuMetaballs[index].Get() : nullptr;
                auto last = drawn ? drawn->GetLastDrawnTime()
                    : primitive ? primitive->GetLastDrawnTime() : -1000.0f;
                // The copies for the other views (#249, #285): one view may see the draw while the first does not.
                if (const auto* copies = instance->GpuFadeVariants.Find(index))
                    for (const auto& copy : *copies)
                        last = FMath::Max3(last, copy.Model ? copy.Model->GetLastDrawnTime() : last,
                            copy.SurfacePrimitive ? copy.SurfacePrimitive->GetLastDrawnTime() : last);
                const auto id = instance->Definition->GpuNodeIds.IsValidIndex(model.GpuIndex)
                    ? instance->Definition->GpuNodeIds[model.GpuIndex] : FGuid{};
                if (!ShouldBuildDraw(*instance, id, (model.bRibbonSurface ? 6u : model.bMetaball ? 5u : 4u) | (uint32(index) << 8), last,
                        !model.Placement.Slot.IsNone() || (!drawn && !primitive),
                        model.Placement.Slot.IsNone() ? model.Placement.LodEntry
                            : liberafx::levels::kLbNoLevels)) // #236/#254: slots follow LOD themselves
                    continue;
            }
            // #249 (quality-lod.md §8.2.8): one primitive per group of views that see the same LOD Fade (the entry's own
            // while they agree), each written with its group's value and drawn in its group's views only.
            auto* fadeRuntime = GpuModelRuntime(*instance, model.GpuIndex);
            const auto readsFade = fadeRuntime && (model.bRibbonSurface ? fadeRuntime->TopologyReadsLodFade(model.TopologyIndex)
                : fadeRuntime->ReadsLodFade(model.FlowId));
            const auto materialFades = model.Placement.Slot.IsNone() &&
                MaterialReadsLodFade(*instance, model.Placement.LodEntry, model.Sprite, model.Draw);
            if (materialFades) LiberaLodViews::MarkFades(instance->Lod, model.Placement.LodEntry);
            // #285: an entry that depends on the view gets one primitive per view instead while several views draw it,
            // each written with its view's camera and LOD Fade (a slot is one texture for every view).
            const auto views = NeedsViews(model.ViewDependent) && model.Placement.Slot.IsNone()
                ? LiberaDrawViews::Of(Owner, model.Placement.ViewToken, instance->Lod, model.Placement.LodEntry)
                : TArray<LiberaDrawViews::FView>{};
            const auto perView = views.Num() > 1;
            if (instance->GpuPerView.Contains(index) != perView)
            {
                instance->GpuFadeVariants.Remove(index);
                if (perView) instance->GpuPerView.Add(index);
                else instance->GpuPerView.Remove(index);
            }
            if (perView && readsFade)
            {
                auto fade = FLiberaGpuLodFades{};
                for (auto viewIndex = 0; viewIndex < views.Num(); ++viewIndex)
                {
                    const LiberaDrawViews::FScopedView view(views, viewIndex);
                    double value[4];
                    LiberaLodViews::LodFade(instance->Lod, model.Placement.LodEntry, value);
                    fade.Values.Add(FVector4f(value[0], value[1], value[2], 0));
                    fade.Views.Emplace(views[viewIndex].LodKey, viewIndex);
                }
                if (model.bRibbonSurface) fadeRuntime->SetTopologyLodFade(model.TopologyIndex, fade);
                else fadeRuntime->SetLodFade(model.FlowId, fade);
            }
            const auto groups = perView ? views.Num()
                : readsFade || materialFades ? LiberaLodViews::FadeVariants(instance->Lod, model.Placement.LodEntry) : 1;
            if (groups <= 1) instance->GpuFadeVariants.Remove(index);
            else
            {
                auto& variants = instance->GpuFadeVariants.FindOrAdd(index);
                if (variants.Num() > groups - 1) variants.SetNum(groups - 1);
                auto created = true;
                while (created && variants.Num() < groups - 1)
                {
                    const auto variant = variants.Num() + 1;
                    const LiberaDrawViews::FScopedView view(views, variant);
                    created = CreateGpuFadeVariant(*instance, index, variant, variants.AddDefaulted_GetRef());
                }
                if (!created)
                {
                    instance->GpuFadeVariants.Remove(index);
                    continue;
                }
            }
            const auto* variants = instance->GpuFadeVariants.Find(index);
            // Builds one group's data: its view's camera, bounds and filter while the entry is split per view.
            const auto build = [&](int32 group, const auto& drawnPrimitive, const auto& write)
            {
                const LiberaDrawViews::FScopedView view(views, group);
                if (perView) readCamera(instance->Definition->RenderView);
                if (drawnPrimitive)
                {
                    drawnPrimitive->SetViews(LiberaDrawViews::Filter());
                    if (group > 0 || perView) drawnPrimitive->RefreshBounds();
                    if (materialFades)
                    {
                        const LiberaLodViews::FScopedVariant variant(group);
                        double fade[4];
                        LiberaLodViews::LodFade(instance->Lod, model.Placement.LodEntry, fade);
                        drawnPrimitive->SetLodFade(LiberaMaterialLodFade::Stored(fade));
                    }
                }
                write();
            };
            // The next entry reads the scope's camera again.
            ON_SCOPE_EXIT { if (perView) readCamera(instance->Definition->RenderView); };
            if (surface)
            {
                auto* runtime = GpuModelRuntime(*instance, model.GpuIndex);
                const auto write = [&](const TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>& target, int32 group)
                {
                    if (model.bRibbonSurface)
                        runtime->WriteTopologySurface(target, model.TopologyIndex, inverseView, origin, projection, time, group);
                    else
                        runtime->WriteMetaballSurface(target, model.FlowId, inverseView, origin, projection, time, group);
                };
                if (runtime && instance->GpuMetaballSurfaces.IsValidIndex(index) && instance->GpuMetaballSurfaces[index])
                {
                    build(0, instance->GpuMetaballs[index], [&] { write(instance->GpuMetaballSurfaces[index], 0); });
                    if (variants)
                        for (auto group = 0; group < variants->Num(); ++group)
                            build(group + 1, (*variants)[group].SurfacePrimitive, [&] { write((*variants)[group].Surface, group + 1); });
                }
                continue;
            }
            if (!model.bSprite && model.ProceduralModel.IsEmpty() && instance->GpuModelMaterials.IsValidIndex(index) &&
                !UpdateModelMaterialInputs(*instance, model.Draw, instance->GpuModelMaterials[index]))
            {
                continue;
            }
            if (auto* runtime = primitive ? GpuModelRuntime(*instance, model.GpuIndex) : nullptr)
            {
                build(0, primitive, [&]
                {
                    runtime->WriteModelInstances(primitive->GetScene(), primitive->GetSceneDesc(),
                        model.FlowId, inverseView, origin, projection, time);
                });
                if (variants)
                    for (auto group = 0; group < variants->Num(); ++group)
                        if (const auto& extra = (*variants)[group].Model)
                            build(group + 1, extra, [&]
                            {
                                runtime->WriteModelInstances(extra->GetScene(), extra->GetSceneDesc(), model.FlowId, inverseView,
                                    origin, projection, time, group + 1);
                            });
            }
        }
    }
}
