// Per-frame update of every instance (StageUpdate).
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSceneLight.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"
#include "Transport/LiberaQualityContext.h"

bool FLiberaSpawnableRenderState::FImpl::StageUpdate(double time, bool boundaryOnly)
{
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_StageDraws);
    LiberaLodViews::BeginBuild(); // #249: the views drawn since the last update decide this build's LOD Fade groups
    if (bGpuFrameStaged)
    {
        return Fail(TEXT("A GPU frame is already staged; never retry the Host advance or stage."));
    }
    if (bGpuAdmissionClosed)
    {
        return false;
    }
    if (!ReconcileGpuScopes())
    {
        return false;
    }
    PendingGpuDispatches.Reset();
    BeginVisibilityFrame();
    // #262: each Spawnable instance's anchor follows its Instance Matrix (Live rows may move it every frame).
    for (const auto& instance : Instances)
        if (instance->Anchor) Owner.ReadInstanceAnchor(instance->Container, instance->Id, instance->Anchor->Position);
    // #146: the tier the host's quality nodes read: the game's (or the profile's default), else the project's default
    // tier baked into the package, else -1 (High).
    const auto qualityTier = Owner.HostQualityTier();
    const auto finish = Owner.HostFinishState(); // #290
    // #147: a fixed-step effect dispatches its GPU programs once per step the advance ran (StageFixedSteps).
    auto fixedSteps = int32{};
    const auto fixedStep = boundaryOnly ? 0.0 : Owner.ReadFixedStep(fixedSteps);
    if (fixedStep > 0 && !WatchFixedStepInputs()) return false;
    auto gpuCount = 0;
    for (const auto& instance : Instances)
    {
        if (!ValidateGpuScope(*instance))
        {
            return false;
        }
        gpuCount += instance->Gpu.Num();
        if (!instance->Gpu.IsEmpty() &&
            !LiberaGpuFrameBoundary::CanStage(time, instance->Previous, boundaryOnly))
        {
            return Fail(TEXT("GPU scope frame time is invalid or a nonadvancing boundary would advance it; no system advanced."));
        }
    }
    if (gpuCount != GpuScopes.Num())
    {
        return Fail(TEXT("The effect GPU registry contains an orphaned scope."));
    }
    // Core's rule (host::scopeEmissionWindow, #139): births are limited to the part of [previous, current] before
    // the host emission end; a step that starts at or after it neither samples emission inputs nor emits. Released
    // child scopes whose Stop is still queued are treated as already ended.
    for (auto& instance : Instances)
    {
        if (instance->Gpu.Num() == 0) continue;
        const auto endResult = Owner.ReadScopeEmissionWindow(instance->Container, instance->Id, instance->Previous,
            instance->Started, time, instance->bGpuEmissionOpen, instance->GpuEmissionSeconds);
        if (endResult != ELiberaRuntimeResult::Ok)
            return Fail(TEXT("GPU scope emission end could not be read."), endResult);
    }
    // Validate every dynamic rate before publishing or advancing any instance.
    for (auto& instance : Instances)
    {
        if (instance->GpuRuntimeNodeIds.Num() != instance->Gpu.Num())
            return Fail(TEXT("GPU runtime identities do not match their prepared programs."));
        for (auto gpuIndex = 0; gpuIndex < instance->Gpu.Num(); ++gpuIndex)
        {
            auto& gpu = instance->Gpu[gpuIndex];
            if (!gpu.IsValid()) return Fail(TEXT("An owned GPU runtime was destroyed externally."));
            if (!instance->bGpuEmissionOpen) continue;
            if (const auto* rate = instance->Definition->GpuSpawnRates.Find(instance->GpuRuntimeNodeIds[gpuIndex]))
            {
                auto value = FVector4{};
                auto width = int32{};
                const auto result = instance->Container.IsValid()
                    ? Owner.ReadChildValue(instance->Container, instance->Id, rate->Key, value, width)
                    : Owner.ReadRootValue(rate->Key, value, width);
                if (result != ELiberaRuntimeResult::Ok || width < 1 || width > 4 || rate->Value >= width)
                    return Fail(TEXT("GPU spawn rate source is invalid or could not be read."));
                const auto sampledRate = value[rate->Value];
                if (!FMath::IsFinite(sampledRate))
                    return Fail(TEXT("GPU spawn rate is not finite."), ELiberaRuntimeResult::NonFinite);
                if (sampledRate < 0 || sampledRate > 1000000)
                    return Fail(TEXT("GPU spawn rate is outside 0..1000000."), ELiberaRuntimeResult::InvalidArgument);
                if (!gpu->SetDynamicSpawnRate(sampledRate))
                    return Fail(gpu->LastError, ELiberaRuntimeResult::InvalidArgument);
            }
        }
    }
    for (auto& instance : Instances)
    {
        if (instance->Procedural)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Procedural_Update);
            auto error = FString{};
            if (!instance->Procedural->Update([this, &instance](const liberafx::ribbon_adapter::Id& id,
                double* output, uint8& width) -> LiberaResult
                {
                    auto value = FVector4{}; auto count = int32{};
                    const auto result = instance->Container.IsValid()
                        ? Owner.ReadChildValue(instance->Container, instance->Id, Guid(id), value, count)
                        : Owner.ReadRootValue(Guid(id), value, count);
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
                    const auto child = instance->Container.IsValid();
                    return Owner.ReadPointSet(instance->Container, child ? instance->Id : 0, index, set) == ELiberaRuntimeResult::Ok;
                }, time - instance->Started, error))
            {
                return Fail(error);
            }
        }
        instance->RibbonHistory.beginUpdate();
        for (auto planeIndex = 0; planeIndex < instance->Ribbons.Num(); ++planeIndex)
        {
            auto& plane = instance->Ribbons[planeIndex];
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
            const auto builds = ShouldBuildDraw(*instance, planeDef.nodeId, 8u | (uint32(planeIndex) << 8), plane->LastDrawnTime(),
                !planeDef.placement.Slot.IsNone() || !plane->HasStrip(), lodEntry);
            plane->SetBuildMesh(builds, !off);
            const auto views = builds && planeDef.placement.Slot.IsNone() &&
                    NeedsViews(instance->Definition->Ribbons[planeIndex].ViewDependent)
                ? LiberaDrawViews::Of(Owner, planeDef.placement.ViewToken, lod, lodEntry) : TArray<LiberaDrawViews::FView>{};
            const auto perView = views.Num() > 1;
            // The effect's camera override, the player camera or the editor viewport (or the view being built), with its
            // projection (#124).
            auto hasCamera = true;
            const auto readCamera = [&](FLiberaRibbonCamera& out) -> bool
            {
                auto rotation = FQuat::Identity;
                auto hostProjection = LiberaDefaultHostProjection();
                hasCamera = ReadRenderCamera(out.Location, rotation, hostProjection, instance->Definition->RenderView);
                if (!hasCamera) return true;
                out.Forward = rotation.GetForwardVector();
                const double lens[4]{hostProjection.X, hostProjection.Y, hostProjection.Z, hostProjection.W};
                return liberafx::renderProjectionFromHost(Owner.EffectCoordinateBasis(), lens, out.Projection) ==
                    liberafx::Result::Ok || Fail(TEXT("Invalid ribbon camera projection."));
            };
            auto ribbonCamera = FLiberaRibbonCamera{};
            {
                const LiberaDrawViews::FScopedView view(views, 0);
                if (!readCamera(ribbonCamera)) return false;
            }
            // #422: one that faces the camera builds no strip while there is none. Its Trail history and topology go on.
            if (!hasCamera && planeDef.native.options.facing == 1) plane->SetBuildMesh(false);
            if (instance->Procedural && !planeDef.proceduralMaterial.IsEmpty())
                instance->Procedural->BindMaterial(planeDef.proceduralMaterial, plane->Material());
            else if (instance->Procedural && !planeDef.proceduralTexture.IsEmpty())
                if (auto* procedural = instance->Procedural->GetResourceTexture(planeDef.proceduralTexture))
                    plane->SetTexture(procedural, FName(TEXT("Texture")));
            plane->Finish = finish;
            if (!plane->Update(time - instance->Started, transform, ribbonCamera,
                [this, &instance](const uint8* source, double* output, uint8& width) -> LiberaResult
                {
                    auto id = std::array<uint8, 16>{};
                    std::copy_n(source, id.size(), id.begin());
                    auto value = FVector4{};
                    auto count = int32{};
                    const auto result = instance->Container.IsValid()
                        ? Owner.ReadChildValue(instance->Container, instance->Id, Guid(id), value, count)
                        : Owner.ReadRootValue(Guid(id), value, count);
                    if (result != ELiberaRuntimeResult::Ok)
                    {
                        return static_cast<LiberaResult>(result);
                    }
                    if (count < 1 || count > 4 || !Finite(value))
                    {
                        return LIBERA_INVALID_VALUE_TYPE;
                    }
                    width = static_cast<uint8>(count);
                    for (auto lane = 0; lane < count; ++lane)
                    {
                        output[lane] = value[lane];
                    }
                    return LIBERA_OK;
                }, instance->RibbonHistory, error,
                [this, &instance, &plane](uint32 first, LiberaCpuParticleSnapshot* output, uint32 capacity, uint32& written) -> LiberaResult
                {
                    // W3-2: the live particles of the draw's CPU particle system, in the draw's scope.
                    static_assert(sizeof(LiberaCpuParticleSnapshot) == sizeof(liberafx::CpuParticleSnapshot));
                    auto count = SIZE_T{};
                    const auto scopeId = instance->Container.IsValid() ? instance->Id : 0;
                    auto* snapshots = reinterpret_cast<liberafx::CpuParticleSnapshot*>(output);
                    // W4: a Field topology reads what the Field captured instead of a system.
                    const auto result = plane->Field() >= 0
                        ? Owner.ReadCpuFieldBatch(instance->Container, scopeId, plane->Field(), first, snapshots, capacity, count)
                        : Owner.ReadCpuParticleBatch(instance->Container, scopeId, plane->ParticleSystem(), first, snapshots, nullptr, capacity, count);
                    written = static_cast<uint32>(count);
                    return static_cast<LiberaResult>(result);
                },
                [this, &instance, &planeDef](uint32 first, float* output, uint32 capacity, uint32& written) -> LiberaResult
                {
                    return static_cast<LiberaResult>(Owner.ReadRibbonParticleValues(instance->Container,
                        instance->Container.IsValid() ? instance->Id : 0, planeDef.native, first, output, capacity, written));
                },
                [this, &instance, &plane, &planeDef](std::vector<uint64_t>& pairs) -> LiberaResult
                {
                    const auto scopeId = instance->Container.IsValid() ? instance->Id : 0;
                    return static_cast<LiberaResult>(Owner.ReadCpuBrokenLinks(instance->Container, scopeId, plane->ParticleSystem(), plane->Field(),
                        planeDef.native.tear, pairs));
                },
                [this, &instance, &planeDef](std::shared_ptr<const liberafx::point_set::SurfaceEdges>& edges) -> LiberaResult
                {
                    return static_cast<LiberaResult>(Owner.ReadSurfaceEdges(instance->Container, instance->Container.IsValid() ? instance->Id : 0,
                        planeDef.native.surface, edges));
                }))
            {
                return Fail(error);
            }
            const auto groups = perView ? views.Num() : builds && materialFades ? LiberaLodViews::FadeVariants(lod, lodEntry) : 1;
            if (!plane->UpdateGroups(Owner, transform, groups, perView, [&](int32 index, FLiberaRibbonGroup& group) -> bool
                {
                    const LiberaDrawViews::FScopedView view(views, index);
                    const LiberaLodViews::FScopedVariant variant(index);
                    group.Views = LiberaDrawViews::Filter();
                    if (perView && index > 0 && !readCamera(group.Camera)) return false;
                    if (!perView) group.FadeToken = LiberaLodViews::FadeToken(lod, lodEntry, index);
                    if (materialFades)
                    {
                        double fade[4];
                        LiberaLodViews::LodFade(lod, lodEntry, fade);
                        group.Fade = LiberaMaterialLodFade::Stored(fade);
                    }
                    return true;
                }, error))
                return error.IsEmpty() ? false : Fail(error);
        }
        if (instance->Debug)
        {
            auto error = FString{};
            instance->Debug->SetOrigin(Owner.EffectOrigin());
            instance->Debug->SetBasis(Owner.EffectCoordinateBasis());
            if (!instance->Debug->Update(1, error)) return Fail(error);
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
            auto result = ELiberaRuntimeResult::Ok;
            result = Owner.ReadCpuParticleCount(instance->Container, instance->Id,
                system.SystemId, particleCount);
            if (result != ELiberaRuntimeResult::Ok)
            {
                return Fail(TEXT("CPU particle count read failed with runtime result ") +
                    FString::FromInt(static_cast<int32>(result)) + TEXT("."));
            }
            if (particleCount > 1000000)
            {
                return Fail(TEXT("CPU particle count exceeds the native system capacity limit."));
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
            // #171 decals are engine components, not primitives the renderer stamps: always build them.
            if (!ShouldBuildDraw(*instance, system.Id, system.bDecal ? 6 : system.bMetaball ? 3 : system.bModel ? 2 : 1,
                    LastRenderTime(batch), !system.TargetSlot.IsNone() || !hasPrimitive || system.bDecal,
                    // #236/#254: slot draws follow LOD themselves (DrawnAnywhere); a decal no view draws builds nothing.
                    !system.TargetSlot.IsNone() ? liberafx::levels::kLbNoLevels : system.Placement.LodEntry))
            {
                if (system.bDecal && batch.Decals) batch.Decals->Show(0, false); // #254 its decals are not drawn either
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
        auto delta = time - instance->Previous;
        if (!FMath::IsFinite(delta) || delta < 0 || delta > MAX_flt) return Fail(TEXT("Invalid GPU local time."));
        if (!PublishGpuPointSets(*instance)) return false;
        auto* ownerActor = Owner.GetOwner();
        auto* ownerRoot = ownerActor ? ownerActor->GetRootComponent() : nullptr;
        if (!ownerActor) return Fail(TEXT("GPU presentation lost its actor owner."));
        // Unconnected Draw Matrix = identity: effect world is host world under the effect basis, not the owner actor.
        const auto ownerMatrix = FMatrix44f(Owner.EffectToHostMatrix().GetTransposed());
        const auto visible = !ownerActor->IsHidden() && !BudgetHidden() && (!ownerRoot || ownerRoot->IsVisible());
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
            const auto stopped = Owner.IsGpuSystemStopped(instance->Container, instance->GpuRuntimeNodeIds[gpuIndex]);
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
            auto emitterMatrix = FMatrix44f::Identity;
            auto emitterConnected = false;
            if (!ReadGpuDrawTransform(*instance->Definition, instance->GpuRuntimeNodeIds[gpuIndex],
                    instance->Container, instance->Id, emitterMatrix, emitterConnected, true) ||
                !gpu->SetEmitterTransform(emitterMatrix))
                return Fail(TEXT("Emitter Matrix binding is invalid."));
            // #128: this frame's Owner Discontinuity rows (EffectValues; the no-discontinuity defaults when unbound).
            auto effectValues = FLiberaGpuEffectValues{};
            if (!ReadGpuEffectValues(*instance->Definition, instance->GpuRuntimeNodeIds[gpuIndex],
                    instance->Container, instance->Id, effectValues) || !gpu->SetEffectValues(effectValues))
                return Fail(gpu->LastError.IsEmpty() ? TEXT("GPU Owner Discontinuity binding is invalid.") : gpu->LastError);
            // #92: World Fields map a GPU particle system's simulation space by its Draw Matrix, as rendering.
            // Fluids already place their domain in effect world (DomainToEffect includes their Draw Matrix):
            // their header and Collect points stay identity.
            auto fieldMatrix = FMatrix44f::Identity;
            auto fieldConnected = false;
            if (!instance->GpuRuntimeIsFluid[gpuIndex] &&
                !ReadGpuDrawTransform(*instance->Definition, instance->GpuRuntimeNodeIds[gpuIndex],
                    instance->Container, instance->Id, fieldMatrix, fieldConnected, false, true))
                return Fail(TEXT("GPU draw Matrix binding is invalid."));
            double fieldDraw[16];
            for (auto row = 0; row < 4; ++row)
                for (auto column = 0; column < 4; ++column) fieldDraw[row * 4 + column] = fieldMatrix.M[row][column];
            // #92: GPU topologies are built in effect world; each Ribbon renderer's own Draw Matrix (when connected)
            // applies on top of the system's, which the runtime takes from its draw transform.
            if (!instance->GpuRuntimeIsFluid[gpuIndex] && gpu->Effect && !gpu->Effect->GetTopologyDraws().IsEmpty())
            {
                TArray<FMatrix44f> topologyDraws;
                for (const auto& draw : gpu->Effect->GetTopologyDraws())
                {
                    auto own = FMatrix44f::Identity;
                    for (auto row = 0; row < draw.DrawRows.Num() && draw.DrawRows.Num() == 4; ++row)
                    {
                        auto value = FVector4{};
                        auto width = int32{};
                        const auto read = instance->Container.IsValid()
                            ? Owner.ReadChildValue(instance->Container, instance->Id, draw.DrawRows[row], value, width)
                            : Owner.ReadRootValue(draw.DrawRows[row], value, width);
                        if (read != ELiberaRuntimeResult::Ok || width != 4 || !Finite(value))
                            return Fail(TEXT("GPU topology Draw Matrix row could not be read as a finite FloatX4."));
                        for (auto column = 0; column < 4; ++column) own.M[row][column] = static_cast<float>(value[column]);
                    }
                    topologyDraws.Add(own);
                }
                if (!gpu->SetTopologyDrawTransforms(topologyDraws))
                    return Fail(gpu->LastError.IsEmpty() ? TEXT("GPU topology Draw Matrix is invalid.") : gpu->LastError);
                for (auto topology = 0; topology < gpu->Effect->GetTopologyDraws().Num(); ++topology) // #479
                {
                    const auto set = gpu->Effect->GetTopologyDraws()[topology].SurfaceSet;
                    if (set < 0) continue;
                    auto edges = std::shared_ptr<const liberafx::point_set::SurfaceEdges>{};
                    if (Owner.ReadSurfaceEdges(instance->Container, instance->Container.IsValid() ? instance->Id : 0, set, edges) != ELiberaRuntimeResult::Ok ||
                        !gpu->SetTopologySurface(topology, edges))
                        return Fail(TEXT("The surface of a GPU ribbon could not be read."));
                }
            }
            {
                // W6-1: World Fields the GPU particles read, as of this frame's native advance.
                const uint32* words = nullptr;
                auto wordCount = int32{};
                if (Owner.ReadWorldFieldGpuData(instance->Container, instance->Container.IsValid() ? instance->Id : 0,
                        words, wordCount) != ELiberaRuntimeResult::Ok)
                    return Fail(TEXT("Cannot read the World Fields of GPU particles."));
                auto consumer = TArray<uint32>(words, wordCount);
                if (!consumer.IsEmpty() &&
                    !liberafx::world_field_pack::setConsumerMatrix(consumer.GetData(), consumer.Num(), fieldDraw))
                    return Fail(TEXT("GPU Draw Matrix cannot map World Fields (singular or not finite)."));
                gpu->SetWorldFieldData(consumer.GetData(), consumer.Num());
            }
            // #109: GPU Scalability reads the tier the CPU nodes read (#146: HostQualityTier).
            gpu->SetQualityTier(qualityTier);
            gpu->SetFinish(FVector2f(finish.shaderTime(), finish.shaderProgress()),
                finish.requested && !instance->Container.IsValid()); // a Spawnable instance is not ended by it
            if (const auto* fieldSource = gpu->GetFieldSource())
            {
                // W6-3: register the system (no points yet) so the next advance can tell whether a
                // Field collects its tags; reduce and read back only while one does.
                const auto& nodeId = instance->GpuRuntimeNodeIds[gpuIndex];
                uint32 key[6] = {instance->Container.A, instance->Container.B, instance->Container.C ^ uint32(instance->Id),
                    instance->Container.D ^ uint32(uint64(instance->Id) >> 32), nodeId.A ^ nodeId.C, nodeId.B ^ nodeId.D};
                const auto source = FCrc::MemCrc32(key, sizeof(key));
                GpuFieldSourcesSeen.Add(source);
                TArray<double> points;
                TArray<uint64> ids;
                auto latency = int32{};
                const auto registered = GpuFieldSources.Contains(source);
                const auto collected = registered && !stopped && Owner.IsGpuFieldSourceCollected(source);
                gpu->SetFieldReduceEnabled(collected);
                const auto fresh = gpu->ConsumeFieldPoints(points, ids, latency);
                // Points arrive a few frames late; nobody collecting clears them.
                const auto publish = !registered || (fresh && collected) ||
                    (!collected && GpuFieldSourcesWithPoints.Contains(source));
                if (publish)
                {
                    if (!collected) { points.Reset(); ids.Reset(); }
                    if (Owner.SetGpuFieldSource(source, fieldSource->Tags, points, ids) != ELiberaRuntimeResult::Ok)
                        return Fail(TEXT("Cannot hand GPU particles to the World Field."));
                    if (!registered && Owner.SetFieldSourceScope(liberafx::FieldSourceKind::GpuPoints, source, instance->Container,
                            instance->Container.IsValid() ? instance->Id : 0) != ELiberaRuntimeResult::Ok)
                        return Fail(TEXT("Cannot tell which effect GPU particles of the World Field belong to."));
                    GpuFieldSources.Add(source);
                    if (ids.IsEmpty()) GpuFieldSourcesWithPoints.Remove(source);
                    else GpuFieldSourcesWithPoints.Add(source);
                }
                if (Owner.SetGpuFieldSourceDrawMatrix(source, fieldDraw) != ELiberaRuntimeResult::Ok)
                    return Fail(TEXT("Cannot place GPU particles in the World Field."));
            }
            if (!instance->GpuRuntimeIsFluid[gpuIndex] && gpu->GetParticleFieldCount() > 0)
            {
                const auto& nodeId = instance->GpuRuntimeNodeIds[gpuIndex];
                const uint32 key[6] = {instance->Container.A, instance->Container.B, instance->Container.C ^ uint32(instance->Id),
                    instance->Container.D ^ uint32(uint64(instance->Id) >> 32), nodeId.A ^ nodeId.C, nodeId.B ^ nodeId.D};
                if (!PublishParticleFields(*instance, *gpu, key, fieldDraw, stopped)) return false;
            }
            if (!ReadGpuDrawTransform(*instance->Definition, instance->GpuRuntimeNodeIds[gpuIndex],
                    instance->Container, instance->Id, drawTransform, connected))
                return Fail(TEXT("GPU draw Matrix binding is invalid."));
            if (instance->GpuRuntimeIsFluid[gpuIndex] && gpu->IsFluid3D())
            {
                if (!gpu->SetFluid3DPresentation(connected ? drawTransform : ownerMatrix, ownerMatrix, visible && !stopped,
                        LiberaFluidSceneLight(Owner, *gpu).GetPtrOrNull()))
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
            else if (!gpu->SetRenderBasis(Owner.EffectCoordinateBasis()) ||
                !gpu->SetDrawTransform(connected ? drawTransform : ownerMatrix, true))
            {
                return Fail(gpu->LastError.IsEmpty()
                    ? TEXT("GPU draw Matrix binding is invalid.") : gpu->LastError);
            }
            // After its presentation: a fluid is registered as a Field source where it stands.
            if (gpu->GetFluidField())
            {
                const auto& nodeId = instance->GpuRuntimeNodeIds[gpuIndex];
                uint32 key[6] = {instance->Container.A, instance->Container.B, instance->Container.C ^ uint32(instance->Id),
                    instance->Container.D ^ uint32(uint64(instance->Id) >> 32), nodeId.A ^ nodeId.C, nodeId.B ^ nodeId.D};
                if (!PublishFluidField(*instance, *gpu, FCrc::MemCrc32(key, sizeof(key)), stopped)) return false;
            }
            // It is scheduled without simulation (no delta; a burst counter is consumed and dropped); its particles are cleared
            // once and it resumes empty, a fluid from its start.
            const auto stageStopped = [&]()
            {
                if (!boundaryOnly && !gpu->HoldStopped(static_cast<float>(delta)))
                    return Fail(gpu->LastError.IsEmpty() ? TEXT("A stopped GPU system could not be cleared.") : gpu->LastError);
                PendingGpuDispatches.Add(FLiberaScopedGpuDispatch{
                    {instance->Container, instance->Id, instance->GpuRuntimeNodeIds[gpuIndex]}, 0.f, 0.f, 0u, !boundaryOnly});
                return true;
            };
            if (fixedStep > 0 && fixedSteps > 0)
            {
                auto dispatch = FLiberaScopedGpuDispatch{
                    {instance->Container, instance->Id, instance->GpuRuntimeNodeIds[gpuIndex]},
                    static_cast<float>(delta), static_cast<float>(FMath::Min(delta, instance->GpuEmissionSeconds)), 0,
                    !instance->bGpuEmissionOpen};
                if (!StageFixedSteps(*instance, gpuIndex, fixedSteps, dispatch)) return false;
                if (stopped)
                {
                    if (!stageStopped()) return false;
                    continue;
                }
                PendingGpuDispatches.Add(MoveTemp(dispatch));
                continue;
            }
            auto triggeredBurst = uint32{0};
            const auto* burstPair = instance->bGpuEmissionOpen
                ? instance->Definition->GpuBurstTriggers.Find(instance->GpuRuntimeNodeIds[gpuIndex]) : nullptr;
            if (burstPair)
            {
                auto countVec = FVector4{}, valVec = FVector4{};
                auto countWidth = int32{}, valWidth = int32{};
                const auto r1 = instance->Container.IsValid()
                    ? Owner.ReadChildValue(instance->Container, instance->Id, burstPair->Key, countVec, countWidth)
                    : Owner.ReadRootValue(burstPair->Key, countVec, countWidth);
                const auto r2 = instance->Container.IsValid()
                    ? Owner.ReadChildValue(instance->Container, instance->Id, burstPair->Value, valVec, valWidth)
                    : Owner.ReadRootValue(burstPair->Value, valVec, valWidth);
                if (r1 != ELiberaRuntimeResult::Ok || r2 != ELiberaRuntimeResult::Ok ||
                    countWidth < 1 || countWidth > 4 || valWidth < 1 || valWidth > 4 ||
                    !FMath::IsFinite(countVec.X) || !FMath::IsFinite(valVec.X))
                {
                    return Fail(TEXT("GPU burst source is unreadable or non-finite in its own system scope."));
                }
                // A scoped Force copies the current frame without a Host
                // advance. An unseen/changed counter must neither spawn at
                // delta zero nor be consumed before the next normal frame.
                auto burstPlan = LiberaGpuFrameBoundary::FBurstPlan{};
                if (!LiberaGpuFrameBoundary::BuildBurst(countVec.X, valVec.X,
                    instance->GpuBurstCounters.FindRef(instance->GpuRuntimeNodeIds[gpuIndex]),
                    boundaryOnly, burstPlan))
                {
                    return Fail(TEXT("GPU burst source exceeds finite scheduling range."));
                }
                if (burstPlan.bConsumeCounter)
                {
                    instance->GpuBurstCounters.Add(instance->GpuRuntimeNodeIds[gpuIndex], burstPlan.Counter);
                }
                triggeredBurst = burstPlan.Burst;
            }
            if (stopped)
            {
                if (!stageStopped()) return false;
                continue;
            }
            PendingGpuDispatches.Add(FLiberaScopedGpuDispatch{
                {instance->Container, instance->Id, instance->GpuRuntimeNodeIds[gpuIndex]},
                static_cast<float>(delta), static_cast<float>(FMath::Min(delta, instance->GpuEmissionSeconds)),
                triggeredBurst, !boundaryOnly && !instance->bGpuEmissionOpen});
        }
        instance->PresentationRootTransform = FTransform::Identity;
        instance->bHasPresentationRootTransform = true;
        instance->Previous = time;
    }
    // All root/template instances and all system inputs/material/presentation
    // bindings have been resolved before the first simulation submission.
    // Renderer count never enters this scheduling table.
    for (const auto source : GpuFieldSources)
        if (!GpuFieldSourcesSeen.Contains(source))
            Owner.SetGpuFieldSource(source, {}, {}, {}); // the system's instance is gone
    GpuFieldSources = GpuFieldSources.Intersect(GpuFieldSourcesSeen);
    GpuFieldSourcesWithPoints = GpuFieldSourcesWithPoints.Intersect(GpuFieldSourcesSeen);
    GpuFieldSourcesSeen.Reset();
    for (const auto source : FluidFieldSources)
        if (!FluidFieldSourcesSeen.Contains(source))
            Owner.SetFluidFieldSource(source, {}, nullptr, nullptr, nullptr, nullptr, nullptr); // the fluid's instance is gone
    FluidFieldSources = FluidFieldSources.Intersect(FluidFieldSourcesSeen);
    FluidFieldSourcesWithFlow = FluidFieldSourcesWithFlow.Intersect(FluidFieldSourcesSeen);
    FluidFieldSourcesSeen.Reset();
    RetireParticleFieldSources();
    bGpuBoundaryOnlyStaged = boundaryOnly;
    if (!ValidatePendingGpuDispatches())
    {
        return false;
    }
    bGpuFrameStaged = true;
    return true;
}
