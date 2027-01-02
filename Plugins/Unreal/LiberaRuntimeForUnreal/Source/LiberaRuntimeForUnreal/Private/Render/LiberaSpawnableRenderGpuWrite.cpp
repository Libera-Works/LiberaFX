// GPU models, sprites and surfaces each frame: their LOD Fade groups and per-view copies (#249, #285) and the Render Graph
// written into the GPU Scene.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralScope.h"
#include "Gpu/LiberaGpuDrawBoxes.h"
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
        out.Surface = MakeGpuSurface(model, *runtime, world->Scene->GetFeatureLevel());
        out.SurfacePrimitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
        out.SurfacePrimitive->Placement = placement;
        const auto origin = FTransform(Owner.EffectOriginHost());
        if (!out.SurfacePrimitive->Create(Owner, material, origin, {}, out.Surface))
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
    out.Model->bVertexOffset = LiberaInstanceParameters::MovesVertices(model.Sprite.Parameters);
    out.Model->bSplitMirrored = !model.bSprite;
    const auto created = model.bSprite
        ? out.Model->CreateForCompute(Owner, mesh, overrides, runtime->GetStepInstanceCount(model.FlowId),
            model.SpriteFloats())
        : out.Model->CreateForCompute(Owner, mesh, overrides, runtime->GetParticleCapacity(),
            LiberaInstanceParameters::ExtraFloats(model.Sprite.Parameters, 0));
    return created || Fail(TEXT("Could not register a GPU primitive for a LOD Fade group."));
}

bool FLiberaSpawnableRenderState::FImpl::CreateGpuProceduralModel(FInstance& instance, int32 index, UStaticMesh* mesh)
{
    const auto& model = instance.Definition->GpuModels[index];
    auto* runtime = GpuModelRuntime(instance, model.GpuIndex);
    // A mesh made again keeps its material: its own Engine Material (#380), or the master of the Procedural Materials.
    auto& materials = instance.GpuModelMaterials[index];
    if (!model.Draw.Materials.IsEmpty())
    {
        if (materials.IsEmpty() && !MakeModelMaterials(model.Draw, materials)) return false;
    }
    else if (auto* material = instance.GpuSpriteMaterials[index].IsValid() ? instance.GpuSpriteMaterials[index].Get()
        : MakeSpriteMaterial(model.Sprite, LiberaInstanceParameters::ModelValues(model.Sprite.Parameters), !model.ProceduralModel.IsEmpty()))
    {
        if (!model.ProceduralModel.IsEmpty() && instance.Procedural) instance.Procedural->BindModel(model.ProceduralModel, *material); // #351
        // One slot, or every slot of an Engine Model (#380).
        const auto slots = model.ProceduralModel.IsEmpty() && mesh ? FMath::Max(1, mesh->GetStaticMaterials().Num()) : 1;
        materials.Init(TStrongObjectPtr<UMaterialInterface>(material), slots);
        instance.GpuSpriteMaterials[index].Reset(material);
    }
    if (!runtime || materials.IsEmpty()) return Fail(TEXT("Could not create a GPU Procedural Model material."));
    auto overrides = TArray<TObjectPtr<UMaterialInterface>>{};
    for (const auto& material : materials) overrides.Add(material.Get());
    auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
    primitive->Placement = InstancePlacement(model.Placement, instance);
    primitive->bVertexOffset = LiberaInstanceParameters::MovesVertices(model.Sprite.Parameters);
    primitive->bSplitMirrored = true;
    if (!primitive->CreateForCompute(Owner, mesh, overrides, runtime->GetParticleCapacity(),
            LiberaInstanceParameters::ExtraFloats(model.Sprite.Parameters, 0)))
        return Fail(TEXT("Could not register a GPU Procedural Model primitive."));
    instance.GpuModels[index] = MoveTemp(primitive);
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
            return;
        }
        // No camera: the effect's own axes at its origin, as Core's frameView and the CPU sprites have it.
        for (auto axis = 0; axis < 3; ++axis)
        {
            const double effect[3]{axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0};
            double host[3]{};
            if (liberafx::convertCoordinates(Owner.EffectCoordinateBasis(), liberafx::SpatialValueKind::Direction, true, effect, 3, host) ==
                liberafx::Result::Ok) inverseView.SetAxis(axis, FVector(host[0], host[1], host[2]));
        }
        origin = Owner.EffectOriginHost();
    };
    const auto visible = Owner.GetOwner() && Shown();
    for (const auto& instance : Instances)
    {
        PlaceStripBoxes(*instance); // #413
        // #515: the scope stands still, and the entry was written for this picture.
        const auto picture = ReadPause(*instance).picture;
        const auto rests = [&](int32 index)
        {
            if (picture == 0 && instance->GpuPictures.IsEmpty()) return false;
            auto& written = instance->GpuPictures.FindOrAdd(index);
            return std::exchange(written, picture) == picture && picture != 0;
        };
        if (!instance->GpuModels.IsEmpty()) readCamera(instance->Definition->RenderView);
        for (auto index = 0; index < instance->GpuModels.Num(); ++index)
        {
            const auto& model = instance->Definition->GpuModels[index];
            const auto& primitive = instance->GpuModels[index];
            if (model.bDecal || model.bLight)
            {
                // #254 (quality-lod.md §8.1.5): no view draws the decals or lights: no Render Graph, no read-back, none shown.
                const auto id = instance->Definition->GpuNodeIds.IsValidIndex(model.GpuIndex)
                    ? instance->Definition->GpuNodeIds[model.GpuIndex] : FGuid{};
                if (!ShouldBuildDraw(*instance, id, 7u | (uint32(index) << 8), -1000.0f, true, model.Placement.LodEntry))
                {
                    if (const auto* pool = instance->GpuDecals.Find(index); pool && *pool) (*pool)->Show(0, false);
                    if (const auto* lights = instance->GpuLights.Find(index); lights && *lights) (*lights)->Hide();
                    instance->GpuPictures.Remove(index);
                    continue;
                }
                if (NeedsViews(model.ViewDependent)) // #285
                    LiberaDrawViews::WarnDecal(Owner, model.Placement.ViewToken, instance->Lod, model.Placement.LodEntry);
                if (auto* runtime = GpuModelRuntime(*instance, model.GpuIndex))
                {
                    const auto shown = visible && LiberaLodViews::DrawnAnywhere(instance->Lod, model.Placement.LodEntry); // #146/#185
                    if (model.bLight) UpdateGpuLights(*instance, index, *runtime, shown, inverseView, origin, projection);
                    else UpdateGpuDecals(*instance, index, *runtime, shown, inverseView, origin, projection);
                }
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
                if (!primitive) continue; // nothing to draw yet
            }
            if (!model.Sprite.ProceduralMaterial.IsEmpty() && instance->Procedural &&
                instance->GpuSpriteMaterials.IsValidIndex(index) && instance->GpuSpriteMaterials[index].IsValid())
            {
                auto* material = instance->GpuSpriteMaterials[index].Get();
                instance->Procedural->BindMaterial(model.Sprite.ProceduralMaterial, material);
                // #341: a GPU program that started again has a new texture.
                if (auto* runtime = model.bRibbonSurface ? GpuModelRuntime(*instance, model.GpuIndex) : nullptr)
                    if (auto* values = runtime->GetTopologyValues(model.TopologyIndex))
                        material->SetTextureParameterValue(TEXT("ParticleValues"), values);
            }
            // #133: Fixed bounds follow the owner, Camera bounds (#128) the drawing camera; the CPU never measures GPU geometry.
            if (primitive) primitive->RefreshBounds();
            const auto surface = model.bMetaball || model.bRibbonSurface;
            if (surface && instance->GpuMetaballs.IsValidIndex(index) && instance->GpuMetaballs[index])
                instance->GpuMetaballs[index]->RefreshBounds();
            // #647: hidden as the CPU draws are, each copy too.
            if (primitive) primitive->SetVisible(visible);
            if (surface && instance->GpuMetaballs.IsValidIndex(index) && instance->GpuMetaballs[index])
                instance->GpuMetaballs[index]->SetVisible(visible);
            if (const auto* copies = instance->GpuFadeVariants.Find(index))
                for (const auto& copy : *copies)
                {
                    if (copy.Model) copy.Model->SetVisible(visible);
                    if (copy.SurfacePrimitive) copy.SurfacePrimitive->SetVisible(visible);
                }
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
                {
                    instance->GpuPictures.Remove(index);
                    continue;
                }
                if (rests(index)) continue;
            }
            // #249 (quality-lod.md §8.2.9): a draw whose material reads LOD Fade has one primitive per group of views that see
            // the same value (the entry's own while they agree), drawn in its group's views only.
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
            const auto groups = perView ? views.Num()
                : materialFades ? LiberaLodViews::FadeVariants(instance->Lod, model.Placement.LodEntry) : 1;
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
                const auto write = [&](const TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>& target)
                {
                    if (model.bRibbonSurface)
                        runtime->WriteTopologySurface(target, model.TopologyIndex, inverseView, origin, projection);
                    else
                        runtime->WriteMetaballSurface(target, model.FlowId, inverseView, origin, projection);
                };
                if (runtime && instance->GpuMetaballSurfaces.IsValidIndex(index) && instance->GpuMetaballSurfaces[index])
                {
                    // Its vertices are relative to the instance origin, which the host has only after its first advance (and a
                    // pooled one gets anew).
                    const auto place = FTransform(Owner.EffectOriginHost());
                    if (instance->GpuMetaballs[index]) instance->GpuMetaballs[index]->MoveTo(place);
                    if (variants)
                        for (const auto& copy : *variants)
                            if (copy.SurfacePrimitive) copy.SurfacePrimitive->MoveTo(place);
                    build(0, instance->GpuMetaballs[index], [&] { write(instance->GpuMetaballSurfaces[index]); });
                    if (variants)
                        for (auto group = 0; group < variants->Num(); ++group)
                            build(group + 1, (*variants)[group].SurfacePrimitive, [&] { write((*variants)[group].Surface); });
                }
                continue;
            }
            if (!model.bSprite && !model.Draw.Materials.IsEmpty() && instance->GpuModelMaterials.IsValidIndex(index) &&
                !UpdateModelMaterialInputs(*instance, model.Draw, instance->GpuModelMaterials[index]))
            {
                continue;
            }
            if (auto* runtime = primitive ? GpuModelRuntime(*instance, model.GpuIndex) : nullptr)
            {
                build(0, primitive, [&]
                {
                    auto box = FLiberaGpuDrawBoxPlace{}; // #413
                    const auto measured = ModelBoxPlace(*instance, index, box);
                    primitive->bPutElsewhere = Owner.WasPutElsewhere(); // #573
                    primitive->WriteShares([&](auto& part, const auto& share)
                    {
                        runtime->WriteModelInstances(part.GetScene(), part.GetSceneDesc(),
                            model.FlowId, inverseView, origin, projection, model.WordChannel / 4, model.WordVectors,
                            measured && &part == primitive.Get() ? &box : nullptr, share);
                    });
                });
                if (variants)
                    for (auto group = 0; group < variants->Num(); ++group)
                        if (const auto& extra = (*variants)[group].Model)
                            build(group + 1, extra, [&]
                            {
                                extra->bPutElsewhere = Owner.WasPutElsewhere();
                                extra->WriteShares([&](auto& part, const auto& share)
                                {
                                    runtime->WriteModelInstances(part.GetScene(), part.GetSceneDesc(), model.FlowId, inverseView,
                                        origin, projection, model.WordChannel / 4, model.WordVectors, nullptr, share);
                                });
                            });
            }
        }
    }
}
