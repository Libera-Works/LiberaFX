// Per-frame update of every instance (StageUpdate).
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSceneLight.h"
#include "Transport/LiberaQualityContext.h"

bool FLiberaSpawnableRenderState::FImpl::StageUpdate(double time)
{
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_StageDraws);
    LiberaLodViews::BeginBuild(); // #249: the views drawn since the last update decide this build's LOD Fade groups
    if (bGpuAdmissionClosed)
    {
        return false;
    }
    if (!ReconcileGpuScopes())
    {
        return false;
    }
    BeginVisibilityFrame();
    // #262: each Spawnable instance's anchor follows its Instance Matrix (Live rows may move it every frame).
    for (const auto& instance : Instances)
        if (instance->Anchor) ReadAnchor(*instance);
    const auto playing = Owner.AccessHost();
    if (!playing) return Fail(TEXT("The effect cannot be read."), playing.Result);
    const auto finish = playing->finishState(); // #290
    auto gpuCount = 0;
    for (const auto& instance : Instances)
    {
        if (!ValidateGpuScope(*instance))
        {
            return false;
        }
        gpuCount += instance->Gpu.Num();
    }
    if (gpuCount != GpuScopes.Num())
    {
        return Fail(TEXT("The effect GPU registry contains an orphaned scope."));
    }
    for (auto& instance : Instances)
    {
        const auto pause = ReadPause(*instance); // #515
        if (pause.can) instance->Started = pause.start;
        const auto proceduralRests = pause.picture != 0 && pause.picture == instance->ProceduralPicture;
        instance->ProceduralPicture = pause.picture;
        if (instance->Procedural && !proceduralRests)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Procedural_Update);
            auto error = FString{};
            if (!instance->Procedural->Update([this, &instance](const liberafx::ribbon_adapter::Id& id,
                double* output, uint8& width) -> LiberaResult
                {
                    auto value = FVector4{}; auto count = int32{};
                    const auto result = Host(*instance).ReadValue(Guid(id), value, count);
                    if (result != ELiberaRuntimeResult::Ok || count < 1 || count > 4 || !Finite(value))
                    {
                        return result == ELiberaRuntimeResult::Ok ? LIBERA_INVALID_VALUE_TYPE : static_cast<LiberaResult>(result);
                    }
                    width = static_cast<uint8>(count);
                    for (auto i = 0; i < count; ++i)
                    {
                        output[i] = value[i];
                    }
                    return LIBERA_OK;
                },
                [this, &instance](std::uint32_t index, liberafx::point_set::PointSet& set)
                {
                    const auto host = Host(*instance);
                    return host && host->pointSet(host.Scope, index, set) == liberafx::Result::Ok; // #192; NotReady while it has no points
                }, time - instance->Started, error))
            {
                return Fail(error);
            }
        }
        instance->RibbonHistory.beginUpdate();
        for (auto planeIndex = 0; planeIndex < instance->Ribbons.Num(); ++planeIndex)
        {
            auto& plane = instance->Ribbons[planeIndex];
            if (pause.picture != 0 && pause.picture == plane->Picture) continue; // #515
            // Ribbon geometry is in effect world (its Draw Matrix, if any, is applied natively): the
            // effect basis maps it to host world, without the owner actor's transform.
            const auto transform = FTransform(Owner.EffectToWorldMatrix()); // #144 stage 5: relative to O
            auto error = FString{};
            const auto& planeDef = instance->Definition->Ribbons[planeIndex].Definition;
            const auto& lod = instance->Lod;
            const auto lodEntry = planeDef.placement.Slot.IsNone() ? planeDef.placement.LodEntry : liberafx::levels::kLbNoLevels;
            // #285: a ribbon that depends on the view has one strip per view while several views draw it, else one per LOD
            // Fade its views see when its material reads it (quality-lod.md §8.2.9). A slot is one texture for every view.
            // #254: a ribbon no view draws keeps its Trail history and topology but builds no strip.
            const auto materialFades = lodEntry != liberafx::levels::kLbNoLevels && lod && (planeDef.proceduralMaterial.IsEmpty()
                ? plane->ReadsLodFade() : instance->Procedural && instance->Procedural->ReadsLodFade(planeDef.proceduralMaterial));
            if (materialFades) LiberaLodViews::MarkFades(lod, lodEntry);
            // #487: one that is only out of view keeps its last strip, as the other cards do. A slot draws whatever is in it.
            const auto off = BudgetHidden() || !LiberaLodViews::Builds(lod, lodEntry);
            const auto seen = ShouldBuildDraw(*instance, planeDef.nodeId, 8u | (uint32(planeIndex) << 8), plane->LastDrawnTime(),
                !planeDef.placement.Slot.IsNone() || !plane->HasStrip(), lodEntry);
            const auto views = seen && planeDef.placement.Slot.IsNone() &&
                    NeedsViews(instance->Definition->Ribbons[planeIndex].ViewDependent)
                ? LiberaDrawViews::Of(Owner, planeDef.placement.ViewToken, lod, lodEntry) : TArray<LiberaDrawViews::FView>{};
            // The effect's camera override, the player camera or the editor viewport (or the view being built), with its
            // projection (#124).
            const auto readCamera = [&]() -> FLiberaRibbonCamera
            {
                auto out = FLiberaRibbonCamera{};
                auto location = FVector::ZeroVector;
                auto rotation = FQuat::Identity;
                auto lens = LiberaDefaultHostProjection();
                out.present = ReadRenderCamera(location, rotation, lens, instance->Definition->RenderView);
                const auto forward = rotation.GetForwardVector();
                for (auto lane = 0; lane < 3; ++lane)
                {
                    out.position[lane] = location[lane];
                    out.forward[lane] = forward[lane];
                }
                for (auto lane = 0; lane < 4; ++lane) out.projection[lane] = lens[lane];
                return out;
            };
            auto ribbonCamera = FLiberaRibbonCamera{};
            {
                const LiberaDrawViews::FScopedView view(views, 0);
                ribbonCamera = readCamera();
            }
            const auto build = liberafx::ribbon_adapter::stripBuild(planeDef.native, {off, ribbonCamera.present, !seen});
            const auto groups = liberafx::ribbon_adapter::stripGroups(build, static_cast<uint32>(views.Num()), materialFades,
                materialFades ? static_cast<uint32>(LiberaLodViews::FadeVariants(lod, lodEntry)) : 1u);
            plane->SetBuild(build);
            if (instance->Procedural && !planeDef.proceduralMaterial.IsEmpty())
                instance->Procedural->BindMaterial(planeDef.proceduralMaterial, plane->Material());
            plane->Finish = finish;
            const auto host = Host(*instance);
            if (!host)
                return Fail(FString::Printf(TEXT("Ribbon cannot read its effect: %d."), static_cast<int32>(host.Result)));
            if (!plane->Update(Owner, *host.Host, host.Scope, time - instance->Started, transform, ribbonCamera, instance->RibbonHistory, error))
            {
                return Fail(error);
            }
            if (!plane->UpdateGroups(Owner, transform, static_cast<int32>(groups.count), groups.perView, [&](int32 index, FLiberaRibbonGroup& group) -> bool
                {
                    const LiberaDrawViews::FScopedView view(views, index);
                    const LiberaLodViews::FScopedVariant variant(index);
                    group.Views = LiberaDrawViews::Filter();
                    if (groups.perView && index > 0) group.Camera = readCamera();
                    if (!groups.perView) group.FadeToken = LiberaLodViews::FadeToken(lod, lodEntry, index);
                    if (materialFades)
                    {
                        double fade[4];
                        LiberaLodViews::LodFade(lod, lodEntry, fade);
                        group.Fade = LiberaMaterialLodFade::Stored(fade);
                    }
                    return true;
                }, error))
                return error.IsEmpty() ? false : Fail(error);
            plane->Picture = seen && !off ? pause.picture : 0;
        }
        if (instance->Debug)
        {
            auto error = FString{};
            if (!instance->Debug->Update(1, Owner.EffectOrigin(), Owner.EffectCoordinateBasis(), error)) return Fail(error);
        }
        if (instance->CpuDraws.Num() != instance->Definition->CpuParticles.Num())
        {
            return Fail(TEXT("CPU particle batches do not match their definitions."));
        }
        ON_SCOPE_EXIT
        {
            LastMetaballFrom = {};
            LastMetaball = {};
        };
        for (auto systemIndex = 0; systemIndex < instance->Definition->CpuParticles.Num(); ++systemIndex)
        {
            const auto& system = instance->Definition->CpuParticles[systemIndex];
            auto particleCount = uint32{};
            const auto result = Owner.ReadCpuParticleCount(instance->Container, instance->Id, system.SystemId, particleCount);
            if (result != ELiberaRuntimeResult::Ok)
            {
                return Fail(TEXT("CPU particle count read failed with runtime result ") +
                    FString::FromInt(static_cast<int32>(result)) + TEXT("."));
            }
            auto& batch = instance->CpuDraws[systemIndex];
            // #135: the simulation ran; skip this card's render data when the engine has not drawn it for 2 frames.
            // Slot draws, and cards without a primitive yet, count as seen.
            auto hasPrimitive = false;
            LiberaCpuParticleRendering::ForEach(batch, [&hasPrimitive](const LiberaCpuParticleRendering::FBatch& part)
            {
                hasPrimitive |= part.Primitive.IsValid() || part.GpuSpritePrimitive.IsValid() || part.MetaballPrimitive.IsValid() ||
                    (part.BatchMember && part.BatchMember->DrawnBy); // #265
            });
            // #171 decals are engine components and #150 lights and #302 draws of the project are none that the renderer stamps: always build them.
            if (!ShouldBuildDraw(*instance, system.Id, system.Project ? 8 : system.Light ? 7 : system.bDecal ? 6 : system.bMetaball ? 3 : system.bModel ? 2 : 1,
                    LastRenderTime(batch), !system.TargetSlot.IsNone() || !hasPrimitive || system.bDecal,
                    // #236/#254: slot draws follow LOD themselves (DrawnAnywhere); a decal no view draws builds nothing.
                    !system.TargetSlot.IsNone() ? liberafx::levels::kLbNoLevels : system.Placement.LodEntry))
            {
                if (system.bDecal && batch.Decals) batch.Decals->Show(0, false); // #254 its decals are not drawn either
                batch.Light.Hide();
                batch.Picture = 0;
                if (batch.Project) batch.Project->Draw->Hide();
                continue;
            }
            if (system.Project)
            {
                if (!UpdateCpuProject(*instance, system, batch)) return false;
                continue;
            }
            // #515: its scope stands still: what was built last is what is drawn.
            if (pause.picture != 0 && pause.picture == batch.Picture)
                continue;
            batch.Picture = pause.picture;
            if (system.Light)
            {
                if (!UpdateCpuLight(*instance, system, batch)) return false;
                continue;
            }
            if (system.bDecal)
            {
                if (particleCount > 0 && NeedsViews(system.ViewDependent)) // #285
                    LiberaDrawViews::WarnDecal(Owner, system.Placement.ViewToken, instance->Lod, system.Placement.LodEntry);
                if (!UpdateCpuDecal(*instance, system, batch, static_cast<int32>(particleCount))) return false;
                continue;
            }
            // #249 (quality-lod.md §8.2.9): a draw whose material reads LOD Fade has one set of render data per group of views
            // that see the same value (one while they agree), drawn in its views only.
            // #285: a draw that depends on the view has one set per view instead while several views draw it (a slot is one
            // texture for every view).
            const auto views = system.TargetSlot.IsNone() && system.Placement.Slot.IsNone() && NeedsViews(system.ViewDependent)
                ? LiberaDrawViews::Of(Owner, system.Placement.ViewToken, instance->Lod, system.Placement.LodEntry)
                : TArray<LiberaDrawViews::FView>{};
            const auto perView = views.Num() > 1;
            const auto materialFades = system.Placement.Slot.IsNone() &&
                MaterialReadsLodFade(*instance, system.Placement.LodEntry, system, system.ModelDraw);
            if (materialFades) LiberaLodViews::MarkFades(instance->Lod, system.Placement.LodEntry);
            const auto variants = perView ? views.Num() : system.TargetSlot.IsNone()
                ? LiberaLodViews::FadeVariants(instance->Lod, system.Placement.LodEntry) : 1;
            if (batch.bPerView != perView) batch.FadeVariants.Reset();
            batch.bPerView = perView;
            PerViewPacked.Reset();
            if (batch.FadeVariants.Num() != variants - 1) batch.FadeVariants.SetNum(variants - 1);
            for (auto variant = 0; variant < variants; ++variant)
            {
                auto variantSystem = TOptional<FCpuParticleDraw>{};
                if (variants > 1 && !perView)
                {
                    variantSystem.Emplace(system);
                    variantSystem->Placement.FadeToken = LiberaLodViews::FadeToken(instance->Lod,
                        system.Placement.LodEntry, variant);
                }
                const LiberaDrawViews::FScopedView view(views, variant);
                if (variant > 0 && !batch.FadeVariants[variant - 1])
                {
                    batch.FadeVariants[variant - 1] = MakeUnique<LiberaCpuParticleRendering::FBatch>();
                    if (!SpawnCpuBatch(*instance, system, *batch.FadeVariants[variant - 1])) return false;
                }
                auto& drawn = variant == 0 ? batch : *batch.FadeVariants[variant - 1];
                const auto& drawnSystem = variantSystem ? *variantSystem : system;
                const LiberaLodViews::FScopedVariant scoped(variant);
                // A primitive made for another set of views serves this one from now on (new ones take the filter).
                if (drawn.Primitive) drawn.Primitive->SetViews(LiberaDrawViews::Filter());
                if (drawn.GpuSpritePrimitive) drawn.GpuSpritePrimitive->SetViews(LiberaDrawViews::Filter());
                if (drawn.MetaballPrimitive) drawn.MetaballPrimitive->SetViews(LiberaDrawViews::Filter());
                ON_SCOPE_EXIT
                {
                    // After the update: it may have made the primitive.
                    if (materialFades) SetMaterialLodFade(*instance, system.Placement.LodEntry, drawn);
                };
                if (system.bMetaball)
                {
                    // #300: the material holds nothing of a view, so every view's surface draws with the first one's.
                    if (variant > 0) drawn.MetaballMaterial = batch.MetaballMaterial;
                    if (!UpdateCpuMetaball(*instance, drawnSystem, drawn, static_cast<int32>(particleCount))) return false;
                    continue;
                }
                if (system.bModel)
                {
                    // #300: a model's materials hold nothing of a view, so every view's copy draws with the first one's.
                    if (variant > 0) drawn.ModelMaterials = batch.ModelMaterials;
                    if (!UpdateCpuModel(*instance, drawnSystem, drawn, static_cast<int32>(particleCount))) return false;
                    continue;
                }
                if (!system.SpriteMaterial.NotDrawn.IsEmpty()) continue; // #285: warned once, in the statistics
                // #300: so is a sprite's, except a Procedural Material's (the view's particle values are on it).
                if (variant > 0 && system.ProceduralMaterial.IsEmpty()) drawn.Material = batch.Material;
                if (!UpdateCpuSprite(*instance, drawnSystem, drawn, static_cast<int32>(particleCount))) return false;
            }
        }
        if (!Owner.GetOwner()) return Fail(TEXT("GPU presentation lost its actor owner."));
        // Unconnected Draw Matrix = identity: effect world is host world under the effect basis, not the owner actor.
        const auto ownerMatrix = FMatrix44f(Owner.EffectToHostMatrix().GetTransposed());
        const auto visible = Shown();
        if (instance->GpuRuntimeNodeIds.Num() != instance->Gpu.Num() ||
            instance->GpuRuntimeIsFluid.Num() != instance->Gpu.Num())
            return Fail(TEXT("GPU runtime identities do not match their prepared programs."));
        for (auto gpuIndex = 0; gpuIndex < instance->Gpu.Num(); ++gpuIndex)
        {
            auto& gpu = instance->Gpu[gpuIndex];
            if (!gpu.IsValid())
            {
                return Fail(TEXT("An owned GPU runtime was destroyed externally."));
            }
            // #231 (quality-lod.md §8.1): off at the tier or Feature Level: a GPU Particle set to Stop, or a fluid (#391).
            const auto stopped = IsGpuSystemStopped(*instance, instance->GpuRuntimeNodeIds[gpuIndex]);
            // #144 stage 5: unchanged for a host's life; a pooled host that is reused gets its new origin here.
            gpu->SetEffectOrigin(Owner.EffectOriginHost(), Owner.EffectOrigin());
            if (const auto* materials = instance->Definition->GpuProceduralMaterials.Find(instance->GpuRuntimeNodeIds[gpuIndex]))
            {
                for (const auto& material : *materials)
                {
                    auto binding = FLiberaProceduralMaterialBinding{};
                    if (!instance->Procedural || !instance->Procedural->GetMaterialBinding(material.Value, binding) || !gpu->SetProceduralMaterial(binding, material.Key))
                    {
                        return Fail(TEXT("Cannot bind GPU particle procedural material."));
                    }
                }
            }
            auto drawTransform = FMatrix44f::Identity;
            auto connected = false;
            if (!instance->GpuRuntimeIsFluid[gpuIndex] && gpu->Effect && !gpu->Effect->GetProgram()->topologyDraws.empty())
            {
                const auto& ribbons = gpu->Effect->GetProgram()->topologyDraws;
                for (auto topology = 0; topology < int32(ribbons.size()); ++topology) // #479
                {
                    const auto set = ribbons[topology].surfaceSet;
                    if (set < 0) continue;
                    auto edges = std::shared_ptr<const liberafx::point_set::SurfaceEdges>{};
                    const auto host = Host(*instance);
                    if (!host || host->cpuSurfaceEdges(host.Scope, static_cast<std::size_t>(set), edges) != liberafx::Result::Ok ||
                        !gpu->SetTopologySurface(topology, edges))
                        return Fail(TEXT("The surface of a GPU ribbon could not be read."));
                }
            }
            if (!ReadGpuDrawTransform(*instance->Definition, instance->GpuRuntimeNodeIds[gpuIndex],
                    instance->Container, instance->Id, drawTransform, connected))
                return Fail(TEXT("GPU draw Matrix binding is invalid."));
            if (instance->GpuRuntimeIsFluid[gpuIndex] && gpu->IsFluid3D())
            {
                if (!gpu->SetFluid3DPresentation(connected ? drawTransform : ownerMatrix, ownerMatrix, visible && !stopped,
                        LiberaFluidSceneLight(Owner, *gpu).GetPtrOrNull(), LiberaLightWorld(Owner), LiberaLightPlay(Owner)))
                    return Fail(gpu->LastError.IsEmpty()
                        ? TEXT("GPU Fluid 3D presentation transform is invalid.") : gpu->LastError);
            }
            else if (instance->GpuRuntimeIsFluid[gpuIndex])
            {
                const auto localToWorld = connected ? drawTransform : ownerMatrix;
                if (!gpu->SetFluidPresentation(localToWorld, visible && !stopped, &ownerMatrix))
                    return Fail(gpu->LastError.IsEmpty()
                        ? TEXT("GPU fluid presentation transform is invalid.") : gpu->LastError);
            }
            else if (!gpu->SetRenderBasis(Owner.EffectCoordinateBasis())) return Fail(gpu->LastError);
            // After its presentation: a fluid is a Field source where it stands. Until the next advance has asked for a source, the GPU does nothing for it.
            if (const auto host = Host(*instance); !host || gpu->PlaceSources(*host.Host, host.Scope, FLiberaNodeBytes(instance->GpuRuntimeNodeIds[gpuIndex])) !=
                    liberafx::Result::Ok)
                return Fail(TEXT("Cannot tell the effect which GPU particles or fluid it can read."));
        }
    }
    if (!GpuScopes.IsEmpty() && !MakeGpuFrame(*playing.Host)) return false;
    if (const auto published = playing->publishGpuSources(); published != liberafx::Result::Ok)
        return Fail(TEXT("Cannot hand GPU particles or a fluid to the effect."), ToLiberaResult(published));
    return true;
}
