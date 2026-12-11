// Instance spawn and opaque draw batches.
#include "LiberaSpawnableRenderStateImpl.h"

ULiberaGpuEffectRuntime* FLiberaSpawnableRenderState::FImpl::FindAncestorProducer(
    const FInstance& instance, const FGuid& producer, bool volume) const
{
    const auto* definition = instance.Definition;
    const auto* ancestor = definition ? definition->AncestorProducers.FindByPredicate(
        [&](const auto& item) { return item.NodeId == producer && item.bVolume == volume; }) : nullptr;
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
        count += instance->Draws.Num() + instance->CpuDraws.Num() + instance->Ribbons.Num() +
            (instance->Debug ? instance->Debug->Count() : 0);
    }
    if (count + (*definition)->Draws.Num() + (*definition)->CpuParticles.Num() +
        (*definition)->Ribbons.Num() +
        (Owner.IsPreviewDebugDrawSuppressed() ? 0 : static_cast<int32>((*definition)->DebugDraws.size())) > 4096 ||
        (*definition)->GpuBytes > ULiberaGpuEffectAsset::MaximumGpuBytes - GpuBytes)
        return Fail(TEXT("Active renderer or aggregate GPU memory budget exceeded."));
    auto actor = Owner.GetOwner();
    if (!actor || !actor->GetWorld()) return Fail(TEXT("Rendering requires a registered world owner."));
    auto instance = MakeUnique<FInstance>();
    instance->Container = container; instance->Id = id; instance->ParentInstance = parentInstance;
    instance->Started = instance->Previous = time;
    instance->Definition = definition->Get();
    auto* root = actor->GetRootComponent();
    // The presentation root is the host world origin: an unconnected Draw Matrix is identity, and the
    // owner actor's transform is never applied implicitly (wire Owner Matrix to follow the actor).
    instance->PresentationRootTransform = FTransform::Identity;
    instance->bHasPresentationRootTransform = true;
    const auto visible = !actor->IsHidden() && (!root || root->IsVisible());
    const auto ownerMatrix = FMatrix44f(Owner.EffectToHostMatrix().GetTransposed());
    instance->Procedural = MakeUnique<FLiberaProceduralScope>();
    auto proceduralError = FString{};
    if (!instance->Procedural->Create(Owner, instance->Definition->Procedural, proceduralError))
    {
        return Fail(proceduralError);
    }
    for (const auto& fluid : instance->Definition->FluidPrograms)
    {
        auto runtime = TStrongObjectPtr<ULiberaGpuEffectRuntime>(
            NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient));
        runtime->Initialize(actor);
        runtime->SetRenderViewToken(instance->Definition->RenderViewToken.PrimIDValue); // #128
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
        if (!gpu->SetFluid2D(fluid.Settings, fluid.SizeScale, localToWorld, visible, fluid.bAutomaticPlane, ownerMatrix) ||
            (fluid.FluidField.IsSource() && !gpu->SetFluidField(fluid.FluidField)) || !gpu->Play())
            return Fail(TEXT("GPU fluid instance creation failed: ") + gpu->LastError);
    }
    for (const auto& volume : instance->Definition->Fluid3DPrograms)
    {
        auto runtime = TStrongObjectPtr<ULiberaGpuEffectRuntime>(
            NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient));
        runtime->Initialize(actor);
        runtime->SetRenderViewToken(instance->Definition->RenderViewToken.PrimIDValue); // #128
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
            (volume.FluidField.IsSource() && !gpu->SetFluidField(volume.FluidField)) || !gpu->Play())
            return Fail(TEXT("GPU Fluid 3D instance creation failed: ") + gpu->LastError);
    }
    const auto resolveGenerated = [&](const FGeneratedDrawTexture& binding) -> UTexture*
    {
        const auto sourceIndex = instance->GpuRuntimeNodeIds.IndexOfByKey(binding.ProducerNodeId);
        return instance->Gpu.IsValidIndex(sourceIndex)
            ? instance->Gpu[sourceIndex]->GetFluidOutputTexture(binding.OutputId) : nullptr;
    };
    for (const auto& plane : instance->Definition->Ribbons)
    {
        auto renderer = TUniquePtr<FLiberaRibbonRenderer>{};
        auto error = FString{};
        // Effect world -> host world: the effect basis only.
        const auto transform = FTransform(Owner.EffectToHostMatrix());
        auto* texture = plane.Texture.Get();
        if (instance->Procedural &&
            (!plane.Definition.proceduralMaterial.IsEmpty() || !plane.Definition.proceduralTexture.IsEmpty()))
        {
            const auto& procId = !plane.Definition.proceduralMaterial.IsEmpty()
                ? plane.Definition.proceduralMaterial
                : plane.Definition.proceduralTexture;
            if (auto* procTexture = instance->Procedural->GetResourceTexture(procId))
            {
                texture = procTexture;
            }
        }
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
        if (!FLiberaRibbonRenderer::Create(Owner, plane.Definition,
            texture, plane.Material.Get(), transform,
            FName(TEXT("Texture")), renderer, error))
        {
            return Fail(error);
        }
        for (const auto& hostTex : plane.HostTextures)
        {
            renderer->SetTexture(hostTex.Value.Get(), hostTex.Key);
        }
        instance->Ribbons.Add(MoveTemp(renderer));
    }
    for (const auto& system : instance->Definition->CpuParticles)
    {
        auto& batch = instance->CpuDraws.AddDefaulted_GetRef();
        if (system.bMetaball)
        {
            if (!SpawnCpuMetaball(system, batch)) return false;
            // Fluid 2D generated textures bound to the Material pin's Engine Material.
            for (const auto& binding : instance->Definition->GeneratedDrawTextures)
            {
                if (binding.NodeId != system.Id || binding.bMainTexture) continue;
                auto* material = Cast<UMaterialInstanceDynamic>(batch.MetaballMaterial.Get());
                auto* texture = resolveGenerated(binding);
                if (!material || !texture || binding.Slot != 0) return Fail(TEXT("Generated metaball material texture is unavailable."));
                material->SetTextureParameterValueByInfo(binding.Parameter, texture);
            }
            continue;
        }
        if (system.bModel)
        {
            if (!SpawnCpuModel(system, batch)) return false;
            for (const auto& binding : instance->Definition->GeneratedDrawTextures)
            {
                if (binding.NodeId != system.Id || binding.bMainTexture) continue;
                auto* material = batch.ModelMaterials.IsValidIndex(binding.Slot)
                    ? Cast<UMaterialInstanceDynamic>(batch.ModelMaterials[binding.Slot].Get()) : nullptr;
                auto* texture = resolveGenerated(binding);
                if (!material || !texture) return Fail(TEXT("Generated model material texture is unavailable."));
                material->SetTextureParameterValueByInfo(binding.Parameter, texture);
            }
            continue;
        }
        if (!SpawnCpuSprite(system, batch)) return false;
    }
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
    for (const auto& draw : instance->Definition->Draws)
    {
        auto materialInstances = TArray<TStrongObjectPtr<UMaterialInstanceDynamic>>{};
        auto materialOverrides = TArray<TObjectPtr<UMaterialInterface>>{};
        materialInstances.Reserve(draw.Materials.Num());
        materialOverrides.Reserve(draw.Materials.Num());
        for (auto slot = 0; slot < draw.Materials.Num(); ++slot)
        {
            auto* material = UMaterialInstanceDynamic::Create(draw.Materials[slot].Get(), &Owner);
            if (!material)
            {
                return Fail(TEXT("Could not create a native Draw material instance."));
            }
            materialInstances.Emplace(material);
            materialOverrides.Add(material);
        }
        for (const auto& texture : draw.Textures)
            materialInstances[texture.Slot].Get()
                ->SetTextureParameterValueByInfo(texture.Parameter, texture.Texture.Get());
        for (const auto& binding : instance->Definition->GeneratedDrawTextures)
        {
            if (binding.NodeId != draw.Id)
            {
                continue;
            }
            auto* texture = resolveGenerated(binding);
            if (!texture || !materialInstances.IsValidIndex(binding.Slot))
            {
                return Fail(TEXT("Generated material texture source is unavailable."));
            }
            materialInstances[binding.Slot]->SetTextureParameterValueByInfo(binding.Parameter, texture);
        }
        auto primitive = MakeUnique<FLiberaNativeMeshPrimitive>();
        primitive->Placement = draw.Placement;
        if (!primitive->Create(Owner, draw.Mesh.Get(), MakeArrayView(materialOverrides),
            FTransform::Identity,
            0,
            draw.Id, container, id))
        {
            return Fail(TEXT("Could not register a native StaticMesh scene primitive."));
        }
        instance->DrawMaterials.Add(MoveTemp(materialInstances));
        instance->Draws.Add(MoveTemp(primitive));
        instance->DrawLocalTransforms.Add(FTransform::Identity);
    }
    for (auto gpuIndex = 0; gpuIndex < instance->Definition->Gpu.Num(); ++gpuIndex)
    {
        const auto& asset = instance->Definition->Gpu[gpuIndex];
        auto runtime = TStrongObjectPtr<ULiberaGpuEffectRuntime>(
            NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient));
        runtime->Initialize(actor);
        runtime->SetRenderViewToken(instance->Definition->RenderViewToken.PrimIDValue); // #128
        instance->Gpu.Add(MoveTemp(runtime));
        instance->GpuRuntimeNodeIds.Add(instance->Definition->GpuNodeIds[gpuIndex]);
        instance->GpuRuntimeIsFluid.Add(false);
        auto gpu = instance->Gpu.Last().Get();
        if (!gpu->SetEffect(asset.Get()) ||
            !gpu->ConfigureEmitter(Owner.GpuSpawnPerSecond, static_cast<int32>(seed), true))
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
                : FindAncestorProducer(*instance, producer, texture.GeneratedOutputId == TEXT("VolumeOutput"));
            if (!source || !gpu->BindGeneratedTexture(texture.Id, source, texture.GeneratedOutputId))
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

bool FLiberaSpawnableRenderState::FImpl::UpdateOpaqueDrawBatches(FInstance* instance)
{
    auto* actor = Owner.GetOwner();
    auto* root = actor ? actor->GetRootComponent() : nullptr;
    if (!actor)
    {
        return Fail(TEXT("Opaque Draw batching lost its actor owner."));
    }
    // Draw poses are already in host world: the batch frame is the world origin, not the owner actor.
    const auto rootTransform = FTransform::Identity;
    const auto visible = !actor->IsHidden() && (!root || root->IsVisible());
    auto groups = TMap<FString, TArray<int32>>{};
    for (auto drawIndex = 0; drawIndex < instance->Definition->Draws.Num(); ++drawIndex)
    {
        const auto& draw = instance->Definition->Draws[drawIndex];
        if (draw.bOpaqueBatchCandidate)
        {
            const auto worldTransform = instance->DrawLocalTransforms[drawIndex] * rootTransform;
            if (LiberaOpaqueBatching::HasSafePositiveInstanceTransform(worldTransform, rootTransform))
            {
                groups.FindOrAdd(DrawBatchKey(draw)).Add(drawIndex);
            }
        }
    }

    auto previousBatches = MoveTemp(instance->DrawBatches);
    auto nextBatches = TArray<FDrawBatch>{};
    auto batchedDraws = TSet<int32>{};
    for (const auto& entry : groups)
    {
        if (entry.Value.Num() < 2)
        {
            continue;
        }
        auto batch = FDrawBatch{};
        auto existingIndex = previousBatches.IndexOfByPredicate(
            [&](const auto& item) { return item.Key == entry.Key; });
        const auto isNewBatch = existingIndex == INDEX_NONE;
        if (existingIndex != INDEX_NONE)
        {
            batch = MoveTemp(previousBatches[existingIndex]);
            previousBatches[existingIndex].Key.Reset();
        }
        else
        {
            batch.Primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        }
        batch.Key = entry.Key;
        batch.DrawIndices = entry.Value;
        batch.Transforms.Reset();
        batch.CustomData.Reset();
        batch.Transforms.Reserve(entry.Value.Num());
        batch.CustomData.Reserve(entry.Value.Num());
        for (const auto drawIndex : entry.Value)
        {
            batch.Transforms.Add(instance->DrawLocalTransforms[drawIndex] * rootTransform);
            batch.CustomData.Add(FLinearColor::Transparent);
            batchedDraws.Add(drawIndex);
            instance->Draws[drawIndex].Reset();
        }
        auto submitted = false;
        if (isNewBatch)
        {
            const auto representative = entry.Value[0];
            auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
            materials.Reserve(instance->DrawMaterials[representative].Num());
            for (const auto& material : instance->DrawMaterials[representative])
            {
                materials.Add(material.Get());
            }
            submitted = batch.Primitive->CreateWithInstances(Owner,
                instance->Definition->Draws[representative].Mesh.Get(),
                MakeArrayView(materials), MakeArrayView(batch.Transforms),
                MakeArrayView(batch.CustomData), rootTransform);
        }
        else
        {
            submitted = batch.Primitive.IsValid() &&
                batch.Primitive->Update(batch.Transforms, batch.CustomData, rootTransform);
        }
        if (!submitted)
        {
            return Fail(TEXT("Could not update a compatible opaque StaticMesh batch."));
        }
        batch.Primitive->SetVisible(visible);
        nextBatches.Add(MoveTemp(batch));
    }

    for (auto drawIndex = 0; drawIndex < instance->Definition->Draws.Num(); ++drawIndex)
    {
        if (batchedDraws.Contains(drawIndex))
        {
            continue;
        }
        const auto& draw = instance->Definition->Draws[drawIndex];
        if (!instance->Draws[drawIndex])
        {
            auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
            materials.Reserve(instance->DrawMaterials[drawIndex].Num());
            for (const auto& material : instance->DrawMaterials[drawIndex])
            {
                materials.Add(material.Get());
            }
            instance->Draws[drawIndex] = MakeUnique<FLiberaNativeMeshPrimitive>();
            instance->Draws[drawIndex]->Placement = draw.Placement;
            if (!instance->Draws[drawIndex]->Create(Owner, draw.Mesh.Get(),
                MakeArrayView(materials), instance->DrawLocalTransforms[drawIndex] * rootTransform,
                0,
                draw.Id, instance->Container, instance->Id))
            {
                return Fail(TEXT("Could not restore a native primitive for an unbatched Draw."));
            }
        }
        else
        {
            instance->Draws[drawIndex]->SetTransform(instance->DrawLocalTransforms[drawIndex] * rootTransform);
        }
        instance->Draws[drawIndex]->SetVisible(visible);
    }
    instance->DrawBatches = MoveTemp(nextBatches);
    return true;
}
