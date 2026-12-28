// Instance spawn: renderers, GPU runtimes and their generated textures.
#include "LiberaSpawnableRenderStateImpl.h"
#include "Transport/LiberaNativeState.h"
#include "LiberaSceneLight.h"
#include "LiberaSharedMaterials.h"

ULiberaGpuEffectRuntime* FLiberaSpawnableRenderState::FImpl::FindAncestorProducer(
    const FInstance& instance, const FGuid& producer) const
{
    const auto* definition = instance.Definition;
    const auto* ancestor = definition ? definition->AncestorProducers.FindByPredicate(
        [&](const auto& item) { return item.NodeId == producer && !item.bVolume; }) : nullptr;
    if (!ancestor) return nullptr;
    // Walk the parent chain: parent container + the spawning parent instance (0 = the root).
    auto container = definition->ParentContainer;
    auto parentId = instance.ParentInstance;
    for (auto depth = 0; depth < 129; ++depth)
    {
        const auto* parent = Instances.FindByPredicate([&](const auto& item) { return item->Container == container && item->Id == parentId; });
        if (!parent) return nullptr;
        if (container == ancestor->Container)
        {
            const auto index = (*parent)->GpuRuntimeNodeIds.IndexOfByKey(producer);
            return (*parent)->Gpu.IsValidIndex(index) && (*parent)->GpuRuntimeIsFluid[index] ? (*parent)->Gpu[index].Get() : nullptr;
        }
        if (!container.IsValid() || !(*parent)->Definition) return nullptr;
        parentId = (*parent)->ParentInstance;
        container = (*parent)->Definition->ParentContainer;
    }
    return nullptr;
}

bool FLiberaSpawnableRenderState::FImpl::Spawn(FGuid container, int64 id, double time, uint64 seed, int64 parentInstance)
{
    if (bGpuFrameStaged)
    {
        return Fail(TEXT("GPU scope creation between mixed frame stage and issue is unsupported."));
    }
    if (bGpuAdmissionClosed)
    {
        return false; // A failed effect cannot reopen one system alone.
    }
    auto definition = Definitions.Find(container);
    if (!definition) return Fail(TEXT("Spawn references an unknown rendering template."));
    auto count = 0;
    for (const auto& instance : Instances)
    {
        if (instance->Container == container && instance->Id == id)
            return Fail(TEXT("Duplicate engine instance identity."));
        count += instance->CpuDraws.Num() + instance->Ribbons.Num() +
            (instance->Debug ? instance->Debug->Count() : 0);
    }
    if (count + (*definition)->CpuParticles.Num() +
        (*definition)->Ribbons.Num() +
        (Owner.IsPreviewDebugDrawSuppressed() ? 0 : static_cast<int32>((*definition)->DebugDraws.size())) > 4096)
        return Fail(TEXT("More than 4096 renderers would be active in one effect."));
    if (!liberafx::fitsEffectMemory(RetainedBytes(), (*definition)->GpuBytes)) return FailMemory((*definition)->GpuBytes);
    auto actor = Owner.GetOwner();
    if (!actor || !actor->GetWorld()) return Fail(TEXT("Rendering requires a registered world owner."));
    auto instance = MakeUnique<FInstance>();
    instance->Container = container; instance->Id = id; instance->ParentInstance = parentInstance;
    instance->Started = instance->Previous = time;
    instance->Definition = definition->Get();
    // #262 (instance-matrix.md): every instance has its own LOD scope; a Spawnable instance measures, sorts and centres
    // its bounds at its Instance Matrix position (the root at the owner's).
    if (container.IsValid())
    {
        instance->Anchor = MakeShared<FLiberaInstanceAnchor>();
        Owner.ReadInstanceAnchor(container, id, instance->Anchor->Position);
    }
    if (const auto& lod = instance->Definition->Lod)
    {
        instance->Lod = LiberaLodViews::Register(&Owner, lod->UnitsPerMetre, *lod->Levels);
        if (instance->Lod) instance->Lod->Anchor = instance->Anchor;
    }
    auto* root = actor->GetRootComponent();
    // The presentation root is the host world origin: an unconnected Draw Matrix is identity, and the
    // owner actor's transform is never applied implicitly (wire Owner Matrix to follow the actor).
    instance->PresentationRootTransform = FTransform::Identity;
    instance->bHasPresentationRootTransform = true;
    const auto visible = !actor->IsHidden() && !BudgetHidden() && (!root || root->IsVisible());
    const auto ownerMatrix = FMatrix44f(Owner.EffectToHostMatrix().GetTransposed());
    instance->Procedural = MakeUnique<FLiberaProceduralScope>();
    auto proceduralError = FString{};
    if (!instance->Procedural->Create(Owner, instance->Definition->Procedural, proceduralError))
    {
        return Fail(proceduralError);
    }
    // #394: what other instances of the effect hold already is there once.
    instance->Procedural->Acquire(Retained);
    instance->Procedural->SetFluidPictures([this, made = instance.Get()](const FGuid& producer, liberafx::draw::TextureOutput output) -> UTexture*
    {
        using liberafx::gpu_payload::GeneratedOutput;
        const auto index = made->GpuRuntimeNodeIds.IndexOfByKey(producer);
        if (!made->Gpu.IsValidIndex(index) || Owner.IsGpuSystemStopped(made->Container, producer)) return nullptr;
        return made->Gpu[index]->GetFluidOutputTexture(output == liberafx::draw::TextureOutput::FluidDye ? GeneratedOutput::Dye : GeneratedOutput::Field);
    });
    instance->Retained = &Retained;
    if (!liberafx::fitsEffectMemory(RetainedBytes(), instance->Definition->GpuBytes)) return FailMemory(instance->Definition->GpuBytes);
    const auto addFluid = [&](const FFluidProgram& fluid) -> bool
    {
        auto runtime = TStrongObjectPtr<ULiberaGpuEffectRuntime>(
            NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient));
        runtime->Initialize(actor);
        runtime->SetRenderViewToken(instance->Definition->RenderViewToken.PrimIDValue); // #128
        runtime->SetLodTokens(LiberaSpawnableRender::LodTokenValues(instance->Lod)); // #146/#185
        runtime->SetEffectOrigin(Owner.EffectOriginHost(), Owner.EffectOrigin()); // #144 stage 5
        instance->Gpu.Add(MoveTemp(runtime));
        instance->GpuRuntimeNodeIds.Add(fluid.NodeId);
        instance->GpuRuntimeIsFluid.Add(true);
        auto gpu = instance->Gpu.Last().Get();
        auto drawTransform = FMatrix44f::Identity;
        auto connected = false;
        if (container.IsValid() &&
            !ReadGpuDrawTransform(*instance->Definition, fluid.NodeId, container, id,
                drawTransform, connected))
        {
            return Fail(TEXT("GPU fluid Matrix binding is invalid."));
        }
        const auto localToWorld = connected ? drawTransform : ownerMatrix;
        if (!gpu->SetFluid2D(fluid.Settings, fluid.SizeScale, localToWorld, visible, fluid.bAutomaticPlane, ownerMatrix, fluid.Texture.Get()) ||
            (fluid.FluidField.IsSource() && !gpu->SetFluidField(fluid.FluidField)) || !gpu->Play())
            return Fail(TEXT("GPU fluid instance creation failed: ") + gpu->LastError);
        return true;
    };
    const auto addVolume = [&](const FFluid3DProgram& volume) -> bool
    {
        auto runtime = TStrongObjectPtr<ULiberaGpuEffectRuntime>(
            NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient));
        runtime->Initialize(actor);
        runtime->SetRenderViewToken(instance->Definition->RenderViewToken.PrimIDValue); // #128
        runtime->SetLodTokens(LiberaSpawnableRender::LodTokenValues(instance->Lod)); // #146/#185
        runtime->SetEffectOrigin(Owner.EffectOriginHost(), Owner.EffectOrigin()); // #144 stage 5
        instance->Gpu.Add(MoveTemp(runtime));
        instance->GpuRuntimeNodeIds.Add(volume.NodeId);
        instance->GpuRuntimeIsFluid.Add(true);
        auto gpu = instance->Gpu.Last().Get();
        auto drawTransform = FMatrix44f::Identity;
        auto connected = false;
        if (container.IsValid() &&
            !ReadGpuDrawTransform(*instance->Definition, volume.NodeId, container, id, drawTransform, connected))
            return Fail(TEXT("GPU Fluid 3D Matrix binding is invalid."));
        if (!gpu->SetFluid3D(volume.Settings, connected ? drawTransform : ownerMatrix, ownerMatrix, visible,
                volume.FieldSource.IsSource() ? &volume.FieldSource : nullptr) ||
            (volume.FluidField.IsSource() && !gpu->SetFluidField(volume.FluidField)) ||
            (!volume.SurfaceEvents.IsEmpty() && !gpu->SetFluidSurfaceEvents(volume.SurfaceEvents, static_cast<uint32>(seed))) ||
            !gpu->SetFluid3DPresentation(connected ? drawTransform : ownerMatrix, ownerMatrix, visible,
                LiberaFluidSceneLight(Owner, volume.Settings).GetPtrOrNull()) || !gpu->Play())
            return Fail(TEXT("GPU Fluid 3D instance creation failed: ") + gpu->LastError);
        return true;
    };
    // Runtimes step in this order: each fluid after those that push it, whether they are flat or not.
    auto lastStep = 0u;
    for (const auto& fluid : instance->Definition->FluidPrograms) lastStep = FMath::Max(lastStep, fluid.Settings.stepOrder);
    for (const auto& volume : instance->Definition->Fluid3DPrograms) lastStep = FMath::Max(lastStep, volume.Settings.stepOrder);
    for (auto step = 0u; step <= lastStep; ++step)
    {
        for (const auto& fluid : instance->Definition->FluidPrograms)
            if (fluid.Settings.stepOrder == step && !addFluid(fluid)) return false;
        for (const auto& volume : instance->Definition->Fluid3DPrograms)
            if (volume.Settings.stepOrder == step && !addVolume(volume)) return false;
    }
    const auto resolveGenerated = [&](const FGeneratedDrawTexture& binding) -> UTexture*
    {
        const auto sourceIndex = instance->GpuRuntimeNodeIds.IndexOfByKey(binding.ProducerNodeId);
        return instance->Gpu.IsValidIndex(sourceIndex)
            ? instance->Gpu[sourceIndex]->GetFluidOutputTexture(binding.Output) : nullptr;
    };
    for (const auto& plane : instance->Definition->Ribbons)
    {
        auto renderer = TUniquePtr<FLiberaRibbonRenderer>{};
        auto error = FString{};
        // Effect world -> host world: the effect basis only.
        const auto transform = FTransform(Owner.EffectToWorldMatrix()); // #144 stage 5: relative to O
        auto* texture = plane.Texture.Get();
        if (instance->Procedural && !plane.Definition.proceduralTexture.IsEmpty())
            if (auto* procedural = instance->Procedural->GetResourceTexture(plane.Definition.proceduralTexture)) texture = procedural;
        for (const auto& binding : instance->Definition->GeneratedDrawTextures)
        {
            if (binding.NodeId == plane.Definition.nodeId && binding.bMainTexture)
            {
                texture = resolveGenerated(binding);
            }
        }
        if (!texture && plane.Definition.hostMaterialPath.IsEmpty())
        {
            return Fail(TEXT("Generated Ribbon texture is unavailable."));
        }
        auto ribbon = plane.Definition; // #262: drawn with this instance's LOD tokens and anchor
        ribbon.placement = InstancePlacement(plane.Definition.placement, *instance);
        if (!FLiberaRibbonRenderer::Create(Owner, ribbon,
            texture, plane.Material.Get(), transform,
            FName(TEXT("Texture")), renderer, error))
        {
            return Fail(error);
        }
        if (instance->Procedural) instance->Procedural->BindMaterial(plane.Definition.proceduralMaterial, renderer->Material());
        for (const auto& hostTex : plane.HostTextures)
        {
            renderer->SetTexture(hostTex.Value.Get(), hostTex.Key);
        }
        instance->Ribbons.Add(MoveTemp(renderer));
    }
    for (const auto& system : instance->Definition->CpuParticles)
        if (!SpawnCpuBatch(*instance, system, instance->CpuDraws.AddDefaulted_GetRef())) return false;
    if (!instance->Definition->DebugDraws.empty() && !Owner.IsPreviewDebugDrawSuppressed())
    {
        instance->Debug = MakeUnique<FLiberaDebugDrawScope>();
        auto error = FString{};
        if (!instance->Debug->Configure(instance->Definition->DebugDraws, *actor,
            [this, container, id](FGuid source, FVector4& value, int32& width)
            {
                return container.IsValid() ? Owner.ReadChildValue(container, id, source, value, width) :
                    Owner.ReadRootValue(source, value, width);
            }, [this](const FString& identity)
            { return Resolve<UStaticMesh>(identity, ELiberaPackageResourceKind::Model); }, 1, error))
            return Fail(error);
    }
    for (auto gpuIndex = 0; gpuIndex < instance->Definition->Gpu.Num(); ++gpuIndex)
    {
        const auto& asset = instance->Definition->Gpu[gpuIndex];
        auto runtime = TStrongObjectPtr<ULiberaGpuEffectRuntime>(
            NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient));
        runtime->Initialize(actor);
        runtime->SetRenderViewToken(instance->Definition->RenderViewToken.PrimIDValue); // #128
        runtime->SetLodTokens(LiberaSpawnableRender::LodTokenValues(instance->Lod)); // #146/#185
        runtime->SetEffectOrigin(Owner.EffectOriginHost(), Owner.EffectOrigin()); // #144 stage 5
        instance->Gpu.Add(MoveTemp(runtime));
        instance->GpuRuntimeNodeIds.Add(instance->Definition->GpuNodeIds[gpuIndex]);
        instance->GpuRuntimeIsFluid.Add(false);
        auto gpu = instance->Gpu.Last().Get();
        auto systemSeed = static_cast<uint32>(seed);
        if (const auto* host = Owner.GetNativeHostForFields())
        {
            uint8 systemId[16];
            LiberaNodeIdBytes(instance->Definition->GpuNodeIds[gpuIndex], systemId);
            systemSeed = host->systemSeed(systemId, systemSeed); // #416: unless the system has a setting of its own, the same
        }
        gpu->SetEventSpawnDrops(EventSpawnDrops); // #399
        if (!gpu->SetEffect(asset.Get()) ||
            !gpu->ConfigureEmitter(Owner.GpuSpawnPerSecond, static_cast<int32>(systemSeed), true))
            return Fail(TEXT("GPU instance creation failed: ") + gpu->LastError);
        for (const auto& texture : asset->GetTextures())
        {
            if (!texture.IsGenerated())
            {
                continue;
            }
            FGuid producer;
            if (!FGuid::Parse(texture.GeneratedProducerNodeId, producer))
            {
                return Fail(TEXT("Generated texture producer identity is invalid."));
            }
            const auto producerIndex = instance->GpuRuntimeNodeIds.IndexOfByKey(producer);
            auto* source = instance->Gpu.IsValidIndex(producerIndex) && instance->GpuRuntimeIsFluid[producerIndex]
                ? instance->Gpu[producerIndex].Get()
                : FindAncestorProducer(*instance, producer);
            if (!source || !gpu->BindGeneratedTexture(texture.Id, source, texture.GetGeneratedOutput()))
            {
                return Fail(TEXT("Generated texture producer is not active in this scope or an ancestor scope."));
            }
        }
        auto drawTransform = FMatrix44f::Identity;
        auto connected = false;
        // Root values become available during the initial native advance.
        if (container.IsValid() &&
            !ReadGpuDrawTransform(*instance->Definition, instance->Definition->GpuNodeIds[gpuIndex],
                container, id, drawTransform, connected))
        {
            return Fail(TEXT("GPU draw Matrix binding is invalid."));
        }
        // Render Graphs evaluate in effect space; the basis converts view and outputs.
        if (!gpu->SetRenderBasis(Owner.EffectCoordinateBasis()) ||
            !gpu->SetDrawTransform(connected ? drawTransform : ownerMatrix, true))
        {
            return Fail(gpu->LastError.IsEmpty()
                ? TEXT("GPU draw Matrix binding is invalid.") : gpu->LastError);
        }
        if (container.IsValid())
        {
            auto emitterMatrix = FMatrix44f::Identity;
            auto emitterConnected = false;
            if (!ReadGpuDrawTransform(*instance->Definition, instance->Definition->GpuNodeIds[gpuIndex],
                container, id, emitterMatrix, emitterConnected, true) || !gpu->SetEmitterTransform(emitterMatrix))
                return Fail(TEXT("Emitter Matrix binding is invalid."));
            auto effectValues = FLiberaGpuEffectValues{};
            if (!ReadGpuEffectValues(*instance->Definition, instance->Definition->GpuNodeIds[gpuIndex], container, id,
                    effectValues) || !gpu->SetEffectValues(effectValues))
                return Fail(TEXT("GPU Owner Discontinuity binding is invalid."));
        }
        if (!gpu->Play())
            return Fail(TEXT("GPU instance creation failed: ") + gpu->LastError);
    }
    if (!SpawnGpuModels(*instance))
    {
        return false;
    }
    if (!RegisterGpuScope(*instance))
    {
        return false; // Local instance destructor stops every staged runtime.
    }
    GpuBytes += instance->Definition->GpuBytes;
    Instances.Add(MoveTemp(instance));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuBatch(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    const auto resolveGenerated = [&](const FGeneratedDrawTexture& binding) -> UTexture*
    {
        const auto sourceIndex = instance.GpuRuntimeNodeIds.IndexOfByKey(binding.ProducerNodeId);
        return instance.Gpu.IsValidIndex(sourceIndex)
            ? instance.Gpu[sourceIndex]->GetFluidOutputTexture(binding.Output) : nullptr;
    };
    if (system.Light) return SpawnCpuLight(system, batch);
    if (system.bDecal || system.bMetaball)
    {
        if (system.bDecal ? !SpawnCpuDecal(system, batch) : !SpawnCpuMetaball(system, batch)) return false;
        // Fluid 2D generated textures bound to the Material pin's Engine Material.
        for (const auto& binding : instance.Definition->GeneratedDrawTextures)
        {
            if (binding.NodeId != system.Id || binding.bMainTexture) continue;
            auto* material = system.bDecal ? batch.Material.Get() : Cast<UMaterialInstanceDynamic>(batch.MetaballMaterial.Get());
            auto* texture = resolveGenerated(binding);
            if (!material || !texture || binding.Slot != 0) return Fail(TEXT("Generated metaball or decal material texture is unavailable."));
            material = LiberaSharedMaterials::Own(material, Owner); // #300: this effect's own texture
            if (!material) return Fail(TEXT("Could not create a CPU metaball or decal material."));
            if (system.bDecal) batch.Material.Reset(material);
            else batch.MetaballMaterial.Reset(material);
            material->SetTextureParameterValueByInfo(binding.Parameter, texture);
        }
        return true;
    }
    if (system.bModel)
    {
        if (!SpawnCpuModel(system, batch)) return false;
        for (const auto& binding : instance.Definition->GeneratedDrawTextures)
        {
            if (binding.NodeId != system.Id || binding.bMainTexture) continue;
            auto* material = batch.ModelMaterials.IsValidIndex(binding.Slot)
                ? Cast<UMaterialInstanceDynamic>(batch.ModelMaterials[binding.Slot].Get()) : nullptr;
            auto* texture = resolveGenerated(binding);
            if (!material || !texture) return Fail(TEXT("Generated model material texture is unavailable."));
            material = LiberaSharedMaterials::Own(material, Owner); // #300: this effect's own texture
            if (!material) return Fail(TEXT("Could not create a CPU model material."));
            batch.ModelMaterials[binding.Slot].Reset(material);
            material->SetTextureParameterValueByInfo(binding.Parameter, texture);
        }
        return true;
    }
    return SpawnCpuSprite(system, batch);
}
