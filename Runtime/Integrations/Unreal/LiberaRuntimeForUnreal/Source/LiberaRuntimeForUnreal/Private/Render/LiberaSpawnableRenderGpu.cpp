// GPU programs and their scopes: reading, admission, registration and retirement.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "SceneInterface.h"

bool FLiberaSpawnableRenderState::FImpl::ValidateGpuScope(const FInstance& instance, bool registered)
{
    if (GpuHostGeneration && GpuHostGeneration != Owner.GetRenderHostGeneration())
    {
        return Fail(TEXT("GPU scope belongs to a replaced Host generation."));
    }
    if (!instance.Definition || instance.Gpu.Num() != instance.GpuRuntimeNodeIds.Num() ||
        instance.Gpu.Num() != instance.GpuRuntimeIsFluid.Num() ||
        instance.Gpu.Num() != instance.Definition->Gpu.Num() + instance.Definition->FluidPrograms.Num() +
            instance.Definition->Fluid3DPrograms.Num())
    {
        return Fail(TEXT("GPU scope does not match its complete prepared system table."));
    }
    auto seen = TSet<FGuid>{};
    for (auto index = 0; index < instance.Gpu.Num(); ++index)
    {
        const auto system = instance.GpuRuntimeNodeIds[index];
        const auto key = FLiberaScopedGpuKey{instance.Container, instance.Id, system};
        const auto runtime = instance.Gpu[index].Get();
        const auto existing = GpuScopes.Find(key);
        const auto particle = instance.Definition->GpuNodeIds.IndexOfByKey(system);
        const auto volume = instance.Definition->Fluid3DPrograms.ContainsByPredicate(
            [&](const auto& entry) { return entry.NodeId == system; });
        const auto fluid = volume || instance.Definition->FluidPrograms.ContainsByPredicate(
            [&](const auto& entry) { return entry.NodeId == system; });
        if (!key.IsValid() || !IsValid(runtime) || !runtime->bIsPlaying || seen.Contains(system) ||
            fluid != instance.GpuRuntimeIsFluid[index] ||
            runtime->IsFluid2D() != (fluid && !volume) || runtime->IsFluid3D() != volume ||
            (fluid ? particle != INDEX_NONE || runtime->Effect != nullptr :
                !instance.Definition->Gpu.IsValidIndex(particle) ||
                    runtime->Effect.Get() != instance.Definition->Gpu[particle].Get()) ||
            (registered ? !existing || *existing != runtime : existing != nullptr))
        {
            return Fail(TEXT("GPU runtime stopped, changed key/type/source or aliases another scope: ") + key.Describe());
        }
        seen.Add(system);
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::RegisterGpuScope(const FInstance& instance)
{
    if (!instance.Gpu.IsEmpty() || bMixedGpuOnly)
    {
        const auto generation = Owner.GetRenderHostGeneration();
        if (!generation || (GpuHostGeneration && GpuHostGeneration != generation))
        {
            return Fail(TEXT("GPU runtime cannot register across Host generations."));
        }
        GpuHostGeneration = generation;
    }
    // Validate the WHOLE new scope before exposing any of its keys.
    if (!ValidateGpuScope(instance, false))
    {
        return false;
    }
    for (auto index = 0; index < instance.Gpu.Num(); ++index)
    {
        GpuScopes.Add(FLiberaScopedGpuKey{instance.Container, instance.Id, instance.GpuRuntimeNodeIds[index]},
            instance.Gpu[index].Get());
    }
    PendingGpuDispatches.Reserve(GpuScopes.Num());
    return true;
}

void FLiberaSpawnableRenderState::FImpl::RetireScope(FGuid container, int64 instance)
{
    for (auto index = Instances.Num() - 1; index >= 0; --index)
    {
        if (Instances[index]->Container != container || Instances[index]->Id != instance)
        {
            continue;
        }
        for (const auto system : Instances[index]->GpuRuntimeNodeIds)
        {
            GpuScopes.Remove(FLiberaScopedGpuKey{container, instance, system});
        }
        PendingGpuDispatches.RemoveAll([&](const auto& dispatch)
        {
            return dispatch.Key.Container == container && dispatch.Key.Instance == instance;
        });
        GpuBytes -= Instances[index]->Definition->GpuBytes;
        // FInstance stops its own runtimes. Their scope/admission closes
        // now; actual GPU producer/source/consumer fences still own all
        // admitted physical storage and material pins until retirement.
        Instances.RemoveAt(index);
    }
}

bool FLiberaSpawnableRenderState::FImpl::ReconcileGpuScopes()
{
    check(IsInGameThread());
    if (bGpuAdmissionClosed)
    {
        return false;
    }
    if (bGpuFrameStaged)
    {
        return Fail(TEXT("GPU retirement must precede mixed frame staging, not alter a staged plan."));
    }
    if (!GpuHostGeneration)
    {
        return (GpuScopes.IsEmpty() && !bMixedGpuOnly) ||
            Fail(TEXT("GPU scope reconciliation requires its registered Host generation."));
    }
    auto scopes = TArray<LiberaGpuScopeRetirement::FScope>{};
    for (const auto& instance : Instances)
    {
        if (bMixedGpuOnly || !instance->Gpu.IsEmpty())
        {
            scopes.Add({instance->Container, instance->Id});
        }
    }
    auto retired = TArray<LiberaGpuScopeRetirement::FScope>{};
    auto result = ELiberaRuntimeResult::Ok;
    auto error = FString{};
    if (!LiberaGpuScopeRetirement::Build(scopes, GpuHostGeneration,
        [&]() { return Owner.GetRenderHostGeneration(); },
        [&](const auto& scope, double& endTime)
        {
            return Owner.ReadScopeEmissionEnd(scope.Container, scope.Instance, endTime);
        }, retired, result, error))
    {
        return Fail(error, result);
    }
    for (const auto& scope : retired)
    {
        RetireScope(scope.Container, scope.Instance);
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpu(const std::vector<std::uint8_t>& snapshots, const std::vector<std::uint8_t>& bytes,
    FDefinition& definition, FGuid container)
{
    auto expectedParticles = TSet<FGuid>{};
    auto expectedFluids = TSet<FGuid>{};
    auto expectedVolumes = TSet<FGuid>{};
    auto allExpected = TSet<FGuid>{};
    if (!snapshots.empty())
    {
        auto nodes = TArray<TSharedPtr<FJsonValue>>{};
        auto reader = TJsonReaderFactory<>::Create(Text(snapshots));
        if (!FJsonSerializer::Deserialize(reader, nodes) || nodes.Num() > 16)
            return Fail(TEXT("Invalid GPU snapshots or more than 16 emitters per scope."));
        for (const auto& node : nodes)
        {
            auto id = FString{};
            auto kind = FString{};
            auto guid = FGuid{};
            if (!node || node->Type != EJson::Object || !node->AsObject()->TryGetStringField(TEXT("id"), id) ||
                !node->AsObject()->TryGetStringField(TEXT("kind"), kind) || !LiberaIsGpuSnapshotKind(kind) ||
                !FGuid::Parse(id, guid) || !guid.IsValid() || allExpected.Contains(guid))
                return Fail(TEXT("Invalid GPU container identity."));
            allExpected.Add(guid);
            // The node kind classifies (#82); a top-level gpuState marker is the older form.
            auto isFluid = kind == TEXT("Fluid2D");
            const auto isVolume = kind == TEXT("Fluid3D");
            const TSharedPtr<FJsonObject>* gpuState = nullptr;
            if (node->AsObject()->HasField(TEXT("gpuState")))
            {
                if (!node->AsObject()->TryGetObjectField(TEXT("gpuState"), gpuState) ||
                    !gpuState->IsValid())
                    return Fail(TEXT("Invalid GPU container state metadata."));
                if ((*gpuState)->HasField(TEXT("fluid2D")))
                {
                    const auto* marker = (*gpuState)->Values.Find(TEXT("fluid2D"));
                    if (!marker || !marker->IsValid() ||
                        !((*marker)->Type == EJson::Object ||
                            ((*marker)->Type == EJson::Boolean && (*marker)->AsBool())))
                        return Fail(TEXT("gpuState.fluid2D must be true or a fluid-state object."));
                    if (isVolume) return Fail(TEXT("GPU container kind does not match its fluid marker."));
                    isFluid = true;
                }
                if ((*gpuState)->HasField(TEXT("fluid3D")))
                {
                    const TSharedPtr<FJsonObject>* marker = nullptr;
                    if (!isVolume || !(*gpuState)->TryGetObjectField(TEXT("fluid3D"), marker) || !marker->IsValid())
                        return Fail(TEXT("gpuState.fluid3D must be a fluid-state object on a Fluid3D node."));
                }
            }
            if (isVolume)
            {
                expectedVolumes.Add(guid);
                continue;
            }
            (isFluid ? expectedFluids : expectedParticles).Add(guid);
        }
    }
    const auto markedFluids = expectedFluids;
    if (bytes.empty())
        return (allExpected.IsEmpty() && definition.GpuDrawTransforms.IsEmpty() &&
            definition.GpuEmitterTransforms.IsEmpty() && definition.GpuEmitterPositions.IsEmpty() &&
            definition.GpuSpawnRates.IsEmpty() && definition.GpuBurstTriggers.IsEmpty() && definition.GpuDiscontinuity.IsEmpty()) ||
            Fail(TEXT("GPU containers or input bindings have no executable program manifest in this scope; re-export the source graph."));
    auto root = TSharedPtr<FJsonObject>{};
    auto reader = TJsonReaderFactory<>::Create(Text(bytes));
    auto version = int32{};
    const TArray<TSharedPtr<FJsonValue>>* programs = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* fluids = nullptr;
    if (!FJsonSerializer::Deserialize(reader, root) || !root || !Integer(root, TEXT("version"), version) ||
        version != 1 || !root->TryGetArrayField(TEXT("programs"), programs))
    {
        return Fail(TEXT("GPU program manifest must use version 4 and match its containers."));
    }
    if (root->HasField(TEXT("ribbonPrograms")))
    {
        return Fail(TEXT("The experimental GPU Ribbon payload is no longer supported; re-export the source graph."),
            ELiberaRuntimeResult::UnsupportedBinary);
    }
    auto emptyFluids = TArray<TSharedPtr<FJsonValue>>{};
    if (root->HasField(TEXT("fluidPrograms")))
    {
        if (!root->TryGetArrayField(TEXT("fluidPrograms"), fluids))
            return Fail(TEXT("fluidPrograms must be an array when present."));
    }
    else
    {
        if (!expectedFluids.IsEmpty())
            return Fail(TEXT("GPU snapshots contain Fluid2D nodes but the manifest has no fluidPrograms."));
        fluids = &emptyFluids;
    }
    auto emptyVolumes = TArray<TSharedPtr<FJsonValue>>{};
    const TArray<TSharedPtr<FJsonValue>>* volumes = &emptyVolumes;
    if (root->HasField(TEXT("fluid3DPrograms")) && !root->TryGetArrayField(TEXT("fluid3DPrograms"), volumes))
        return Fail(TEXT("fluid3DPrograms must be an array when present."));
    if (volumes->Num() != expectedVolumes.Num())
        return Fail(TEXT("gpuState.fluid3D markers do not match Fluid3DPrograms entries."));
    if (programs->Num() + fluids->Num() + volumes->Num() > 16)
        return Fail(TEXT("GPU manifest exceeds the 16-program scope limit."));
    {
        auto manifestFluidIds = TSet<FGuid>{};
        for (const auto& item : *fluids)
        {
            auto object = item.IsValid() && item->Type == EJson::Object ? item->AsObject() : nullptr;
            auto id = FString{};
            auto guid = FGuid{};
            if (!object || !object->TryGetStringField(TEXT("nodeId"), id) ||
                !FGuid::Parse(id, guid) || !allExpected.Contains(guid) || manifestFluidIds.Contains(guid))
                return Fail(TEXT("FluidPrograms contains an invalid, duplicate, or unmatched nodeId."));
            manifestFluidIds.Add(guid);
        }
        if (markedFluids.IsEmpty())
        {
            for (const auto& guid : manifestFluidIds)
            {
                if (!expectedParticles.Remove(guid))
                    return Fail(TEXT("FluidPrograms nodeId is already classified as a particle."));
                expectedFluids.Add(guid);
            }
        }
        else
        {
            if (markedFluids.Num() != manifestFluidIds.Num())
                return Fail(TEXT("gpuState.fluid2D markers do not match FluidPrograms entries."));
            for (const auto& guid : manifestFluidIds)
                if (!markedFluids.Contains(guid))
                    return Fail(TEXT("gpuState.fluid2D markers do not match FluidPrograms entries."));
        }
        if (fluids->Num() != expectedFluids.Num() || programs->Num() != expectedParticles.Num())
            return Fail(TEXT("GPU manifest does not match its container snapshots."));
    }
    for (const auto& item : *programs)
    {
        auto object = item.IsValid() && item->Type == EJson::Object ? item->AsObject() : nullptr;
        auto id = FString{};
        auto guid = FGuid{};
        const TSharedPtr<FJsonObject>* delivery = nullptr;
        if (!object || !object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, guid) ||
            !expectedParticles.Remove(guid) || !object->TryGetObjectField(TEXT("delivery"), delivery))
            return Fail(TEXT("Invalid executable GPU identity."));
        if (GUsingNullRHI) return Fail(TEXT("GPU execution requires a real SM5 graphics device, not NullRHI."));
        const TArray<TSharedPtr<FJsonValue>>* rendererBindings = nullptr;
        if ((*delivery)->TryGetArrayField(TEXT("rendererBindings"), rendererBindings))
        {
            for (const auto& value : *rendererBindings)
            {
                auto materialId = FString{};
                auto flowId = FString{};
                if (value.IsValid() && value->Type == EJson::Object && value->AsObject()->TryGetStringField(TEXT("proceduralMaterial"), materialId))
                {
                    if (!value->AsObject()->TryGetStringField(TEXT("flowId"), flowId) || flowId.IsEmpty())
                        return Fail(TEXT("GPU procedural material requires a renderer flow ID."));
                    definition.GpuProceduralMaterials.FindOrAdd(guid).Add(flowId, materialId);
                }
            }
        }
        const TSharedPtr<FJsonObject>* paths = nullptr;
        if (!(*delivery)->TryGetObjectField(TEXT("resourceAssetPaths"), paths))
            return Fail(TEXT("GPU resource bindings are missing."));
        for (auto& entry : (*paths)->Values)
        {
            auto identity = FString{};
            if (!entry.Value || !entry.Value->TryGetString(identity))
                return Fail(TEXT("Invalid GPU resource identity."));
            if (identity == TEXT("builtin:white") || identity == TEXT("builtin:sceneDepth")) continue;
            auto texture = Resolve<UTexture2D>(identity, ELiberaPackageResourceKind::Texture);
            if (!texture) return Fail(TEXT("Missing GPU Texture2D binding: ") + identity);
            entry.Value = MakeShared<FJsonValueString>(texture->GetPathName());
        }
        // GPU Model Renderers: each "builtin:model" binding's model, read like a model draw node.
        const TArray<TSharedPtr<FJsonValue>>* bindings = nullptr;
        if ((*delivery)->TryGetArrayField(TEXT("rendererBindings"), bindings))
        {
            for (const auto& value : *bindings)
            {
                const auto binding = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
                auto renderer = FString{}, flowId = FString{};
                if (!binding || !binding->TryGetStringField(TEXT("renderer"), renderer)) continue;
                // #112: the renderer's Target. Sprites with Procedural or default materials draw into a slot as quads;
                // models, metaballs and Engine Material sprites through their primitive (#132, placement.Slot).
                auto targetSlot = FName{};
                auto targetBlend = int8(-1);
                auto placement = FLiberaDrawPlacement{};
                if (!ReadRenderTarget(binding, targetSlot, &targetBlend) || !ReadPlacement(binding, definition, placement)) return false;
                if (renderer == TEXT("builtin:metaball"))
                {
                    // A GPU Metaball Renderer: a surface the compute builds, drawn with its Material pin.
                    auto metaball = FDefinition::FGpuModel{};
                    auto material = FString{};
                    if (!binding->TryGetStringField(TEXT("flowId"), metaball.FlowId) ||
                        !binding->TryGetStringField(TEXT("material"), material))
                        return Fail(TEXT("A GPU metaball renderer has no flow or material."));
                    metaball.bMetaball = true;
                    if (material == TEXT("builtin:procedural-material"))
                    {
                        auto procedural = FString{};
                        auto parsed = FGuid{};
                        if (!binding->TryGetStringField(TEXT("proceduralMaterial"), procedural) || !FGuid::Parse(procedural, parsed))
                            return Fail(TEXT("A procedural GPU metaball needs its Procedural Material."));
                        metaball.Sprite.ProceduralMaterial = parsed.ToString(EGuidFormats::DigitsWithHyphens).ToLower();
                    }
                    else if (material == TEXT("builtin:engine-material"))
                    {
                        if (!ReadMetaballMaterial(binding, metaball.Sprite.SpriteMaterial)) return false;
                        metaball.Sprite.Material.Reset(metaball.Sprite.SpriteMaterial.Materials[0].Get());
                        metaball.Sprite.bCustomMaterial = true;
                    }
                    else if (material != TEXT("builtin:default-metaball"))
                    {
                        return Fail(TEXT("Unsupported GPU metaball material: ") + material);
                    }
                    metaball.GpuIndex = definition.Gpu.Num();
                    metaball.Placement = placement;
                    definition.GpuModels.Add(MoveTemp(metaball));
                    continue;
                }
                if (renderer == TEXT("builtin:sprite"))
                {
                    // A GPU Sprite Renderer: drawn with its material (sprite-materials.md).
                    auto sprite = FDefinition::FGpuModel{};
                    auto material = FString{};
                    if (!binding->TryGetStringField(TEXT("flowId"), sprite.FlowId) ||
                        !binding->TryGetStringField(TEXT("material"), material))
                        return Fail(TEXT("A GPU renderer has no flow or material."));
                    sprite.bSprite = true;
                    sprite.Sprite.bAdditive = material == TEXT("builtin:default-sprite-additive");
                    if (!ReadSpriteMaterialChoice(binding, material, sprite.Sprite)) return false;
                    sprite.Sprite.TargetSlot = sprite.Sprite.bCustomMaterial ? FName{} : targetSlot;
                    sprite.Sprite.TargetBlend = targetBlend;
                    sprite.GpuIndex = definition.Gpu.Num();
                    sprite.Placement = placement;
                    definition.GpuModels.Add(MoveTemp(sprite));
                    continue;
                }
                if (renderer != TEXT("builtin:model")) continue;
                const TSharedPtr<FJsonObject>* model = nullptr;
                auto gpuModel = FDefinition::FGpuModel{};
                auto modelIds = TSet<FGuid>{};
                if (!binding->TryGetStringField(TEXT("flowId"), flowId) || !binding->TryGetObjectField(TEXT("model"), model))
                    return Fail(TEXT("A GPU model renderer has no model."));
                if (!ReadDrawNode(*model, gpuModel.Draw, modelIds)) return false;
                gpuModel.GpuIndex = definition.Gpu.Num();
                gpuModel.FlowId = flowId;
                gpuModel.Placement = placement;
                definition.GpuModels.Add(MoveTemp(gpuModel));
            }
        }
        // W6-2: textures of the Ribbon Draws this program draws from its particles.
        const TArray<TSharedPtr<FJsonValue>>* topologyDraws = nullptr;
        if ((*delivery)->TryGetArrayField(TEXT("topologyDraws"), topologyDraws))
        {
            // #112: a GPU Ribbon Draw under a Render Texture target is not drawn yet (its global-shader pass has no
            // slot path, #132 remaining): the program does not get it.
            auto kept = TArray<TSharedPtr<FJsonValue>>{};
            for (const auto& value : *topologyDraws)
            {
                const auto draw = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
                auto targetSlot = FName{};
                if (!draw || !ReadRenderTarget(draw, targetSlot)) return draw ? false : Fail(TEXT("Invalid GPU topology draw."));
                if (!SkipRenderTarget(targetSlot, TEXT("A GPU Ribbon Draw"))) kept.Add(value);
            }
            if (kept.Num() != topologyDraws->Num()) (*delivery)->SetArrayField(TEXT("topologyDraws"), kept);
            (*delivery)->TryGetArrayField(TEXT("topologyDraws"), topologyDraws);
            for (const auto& value : *topologyDraws)
            {
                const auto draw = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
                auto identity = FString{};
                if (!draw || !draw->TryGetStringField(TEXT("texture"), identity))
                    return Fail(TEXT("Invalid GPU topology draw."));
                if (identity == TEXT("builtin:white")) continue;
                auto texture = Resolve<UTexture2D>(identity, ELiberaPackageResourceKind::Texture);
                if (!texture) return Fail(TEXT("Missing GPU topology Texture2D binding: ") + identity);
                draw->SetStringField(TEXT("texture"), texture->GetPathName());
            }
        }
        auto text = FString{};
        auto writer = TJsonWriterFactory<>::Create(&text);
        FJsonSerializer::Serialize(delivery->ToSharedRef(), writer);
        writer->Close();
        auto error = FString{};
        auto asset = TStrongObjectPtr<ULiberaGpuEffectAsset>(
            ULiberaGpuEffectAsset::CreateInMemory(&Owner, text, error));
        if (!asset.IsValid()) return Fail(TEXT("GPU program rejected: ") + error);
        auto registers = uint64{};
        auto packetBytes = uint64{};
        for (const auto& kernel : asset->GetKernels())
        {
            if (kernel.Bytes.Num() < 20) return Fail(TEXT("Truncated GPU kernel."));
            auto count = uint32{};
            for (auto lane = 0; lane < 4; ++lane) count |= uint32(kernel.Bytes[16 + lane]) << (8 * lane);
            registers = FMath::Max(registers, uint64(count));
            packetBytes += kernel.Bytes.Num();
        }
        auto topologyBytes = uint64{};
        for (const auto& draw : asset->GetTopologyDraws())
        {
            const auto points = uint64(draw.PointCapacity(asset->GetCapacity()));
            topologyBytes += points * 52 + 64 + (draw.Rule == 1 ? uint64(asset->GetCapacity()) * (draw.TrailPoints * 48ull + 16) : 16);
        }
        // W6-3: the cell table and its readback ring (GpuFieldReadback.OwnedBytes).
        if (asset->GetFieldSource().IsSource()) topologyBytes += (16 + uint64(asset->GetFieldSource().Slots) * 20) * 4;
        // #120: each Particle Field's grid and its readback ring (GpuParticleFieldBinding.OwnedBytes).
        for (const auto& gather : asset->GetParticleFields()) topologyBytes += uint64(gather.CellCount()) * 16 * 4;
        const auto requiredBytes = uint64(asset->GetCapacity()) * (80 + registers * 16) + packetBytes + topologyBytes;
        if (requiredBytes > ULiberaGpuEffectAsset::MaximumGpuBytes - definition.GpuBytes)
            return Fail(TEXT("GPU scope exceeds the 256 MiB budget."));
        definition.GpuBytes += requiredBytes;
        definition.GpuNodeIds.Add(guid);
        definition.Gpu.Add(MoveTemp(asset));
    }
    if (fluids)
    {
        for (const auto& item : *fluids)
        {
            auto object = item.IsValid() && item->Type == EJson::Object ? item->AsObject() : nullptr;
            auto program = FFluidProgram{};
            if (!ReadFluidProgram(object, program) || !expectedFluids.Remove(program.NodeId))
                return Fail(TEXT("Invalid, duplicate, or unmatched FluidPrograms entry."));
            const auto fluidBytes = uint64(program.Settings.width) * program.Settings.height * 144;
            if (fluidBytes > ULiberaGpuEffectAsset::MaximumGpuBytes - definition.GpuBytes)
                return Fail(TEXT("GPU fluid scope exceeds the 256 MiB buffer and texture budget."));
            definition.GpuBytes += fluidBytes;
            definition.FluidPrograms.Add(MoveTemp(program));
        }
    }
    for (const auto& item : *volumes)
    {
        auto object = item.IsValid() && item->Type == EJson::Object ? item->AsObject() : nullptr;
        auto program = FFluid3DProgram{};
        auto error = FString{};
        if (!ReadFluid3DProgram(object, program, error)) return Fail(error);
        if (!expectedVolumes.Remove(program.NodeId))
            return Fail(TEXT("Duplicate or unmatched Fluid3DPrograms entry."));
        if (GUsingNullRHI) return Fail(TEXT("Fluid 3D requires a real SM5 graphics device, not NullRHI."));
        // Fluid3DCompiler.OwnedBytes: seven float4 grids, the two-float4 Published buffer, the nodes,
        // and the World Field cell table with its readback ring.
        auto volumeBytes = liberafx::gpu::fluid3DCellCount(program.Settings) * 144 + liberafx::gpu::kLbFluid3DNodeVectors * 16;
        if (program.FieldSource.IsSource()) volumeBytes += (16 + uint64(program.FieldSource.Slots) * 20) * 4;
        if (volumeBytes > ULiberaGpuEffectAsset::MaximumGpuBytes - definition.GpuBytes)
            return Fail(TEXT("GPU Fluid 3D scope exceeds the 256 MiB buffer budget."));
        definition.GpuBytes += volumeBytes;
        definition.Fluid3DPrograms.Add(MoveTemp(program));
    }
    if (root->HasField(TEXT("ancestorProducers")))
    {
        const TArray<TSharedPtr<FJsonValue>>* entries = nullptr;
        if (!root->TryGetArrayField(TEXT("ancestorProducers"), entries) || entries->Num() > 64)
            return Fail(TEXT("Ancestor producers must be an array with at most 64 entries."));
        for (const auto& value : *entries)
        {
            const auto object = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto ancestor = FAncestorProducer{};
            auto node = FString{}, kind = FString{}, containerText = FString{};
            if (!object || !object->TryGetStringField(TEXT("nodeId"), node) || !FGuid::Parse(node, ancestor.NodeId) ||
                !object->TryGetStringField(TEXT("kind"), kind) || (kind != TEXT("Fluid2D") && kind != TEXT("Fluid3D")) ||
                (object->HasTypedField<EJson::String>(TEXT("containerId"))
                    ? !object->TryGetStringField(TEXT("containerId"), containerText) || !FGuid::Parse(containerText, ancestor.Container)
                    : object->HasField(TEXT("containerId")) && !object->HasTypedField<EJson::Null>(TEXT("containerId"))) ||
                definition.AncestorProducers.ContainsByPredicate([&](const auto& item) { return item.NodeId == ancestor.NodeId; }))
                return Fail(TEXT("Invalid ancestor producer."));
            ancestor.bVolume = kind == TEXT("Fluid3D");
            definition.AncestorProducers.Add(ancestor);
        }
    }
    if (!expectedParticles.IsEmpty() || !expectedFluids.IsEmpty() || !expectedVolumes.IsEmpty())
        return Fail(TEXT("GPU manifest omits one or more validated container programs."));
    for (const auto& asset : definition.Gpu)
    {
        for (const auto& texture : asset->GetTextures())
        {
            if (!texture.IsGenerated())
            {
                continue;
            }
            FGuid producer;
            const auto volume = texture.GeneratedOutputId == TEXT("VolumeOutput");
            if (!FGuid::Parse(texture.GeneratedProducerNodeId, producer) ||
                ((volume ? !definition.Fluid3DPrograms.ContainsByPredicate([&](const auto& fluid) { return fluid.NodeId == producer; })
                    : !definition.FluidPrograms.ContainsByPredicate([&](const auto& fluid) { return fluid.NodeId == producer; })) &&
                 !definition.AncestorProducers.ContainsByPredicate([&](const auto& item) { return item.NodeId == producer && item.bVolume == volume; })))
            {
                return Fail(TEXT("Generated texture producer must be in this GPU execution scope or an ancestor scope."));
            }
        }
    }
    if (root->HasField(TEXT("generatedDrawBindings")))
    {
        const TArray<TSharedPtr<FJsonValue>>* entries = nullptr;
        if (!root->TryGetArrayField(TEXT("generatedDrawBindings"), entries) || entries->Num() > 64)
        {
            return Fail(TEXT("Generated draw bindings must be an array with at most 64 entries."));
        }
        for (const auto& value : *entries)
        {
            const auto object = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto binding = FGeneratedDrawTexture{};
            auto target = FString{}, producer = FString{}, name = FString{};
            auto association = int32{}, index = int32{};
            if (!object || object->Values.Num() != 8 ||
                !object->TryGetStringField(TEXT("nodeId"), target) || !FGuid::Parse(target, binding.NodeId) ||
                !object->TryGetStringField(TEXT("producerNodeId"), producer) || !FGuid::Parse(producer, binding.ProducerNodeId) ||
                !object->TryGetStringField(TEXT("outputId"), binding.OutputId) ||
                !object->TryGetStringField(TEXT("name"), name) || name.Len() > 256 ||
                !Integer(object, TEXT("slot"), binding.Slot) || binding.Slot < 0 || binding.Slot > 255 ||
                !Integer(object, TEXT("association"), association) || association < 0 || association > 2 ||
                !Integer(object, TEXT("index"), index) || index < -1 ||
                !object->TryGetBoolField(TEXT("mainTexture"), binding.bMainTexture) ||
                !definition.FluidPrograms.ContainsByPredicate([&](const auto& fluid) { return fluid.NodeId == binding.ProducerNodeId; }) ||
                (binding.OutputId != TEXT("ColorOutput") && binding.OutputId != TEXT("DyeOutput") && binding.OutputId != TEXT("FieldOutput")) ||
                (binding.bMainTexture && binding.OutputId != TEXT("ColorOutput")))
            {
                return Fail(TEXT("Invalid or cross-scope generated draw source."));
            }
            binding.Parameter = FMaterialParameterInfo(*name, EMaterialParameterAssociation(association), index);
            auto* draw = definition.Draws.FindByPredicate([&](const auto& item) { return item.Id == binding.NodeId; });
            // A Direct Draw / CPU Model card's Engine Material.
            auto* cpuModel = draw ? nullptr : definition.CpuParticles.FindByPredicate([&](const auto& item) {
                return item.bModel && item.ProceduralModel.IsEmpty() && item.Id == binding.NodeId; });
            if (cpuModel) draw = &cpuModel->ModelDraw;
            // A CPU / Direct Metaball card's Engine Material (slot 0).
            auto* cpuMetaball = draw ? nullptr : definition.CpuParticles.FindByPredicate([&](const auto& item) {
                return item.bMetaball && item.Material.IsValid() && item.Id == binding.NodeId; });
            if (cpuMetaball) draw = &cpuMetaball->SpriteMaterial;
            const auto* plane = definition.Ribbons.FindByPredicate([&](const auto& item) { return item.Definition.nodeId == binding.NodeId; });
            if (binding.bMainTexture)
            {
                if (!(plane && plane->Definition.assetPath == TEXT("builtin:generated-texture")))
                {
                    return Fail(TEXT("Generated main texture requires a Sprite or Ribbon marker."));
                }
                binding.Slot = 0;
                binding.Parameter = FMaterialParameterInfo(TEXT("Texture"));
            }
            else if (!draw || name.IsEmpty() || !draw->Materials.IsValidIndex(binding.Slot) ||
                !HasParameter(draw->Materials[binding.Slot].Get(), binding.Parameter, TEXT("texture")))
            {
                return Fail(TEXT("Generated material texture parameter is unavailable."));
            }
            if (definition.GeneratedDrawTextures.ContainsByPredicate([&](const auto& other) {
                return other.NodeId == binding.NodeId && other.Slot == binding.Slot && other.Parameter == binding.Parameter;
            }))
            {
                return Fail(TEXT("Duplicate generated material texture binding."));
            }
            if (draw)
            {
                draw->bOpaqueBatchCandidate = false;
            }
            if (cpuModel)
            {
                // A material instance for the slot; the generated texture is set at spawn.
                cpuModel->ModelDraw.Textures.Add({binding.Slot, binding.Parameter, nullptr});
            }
            definition.GeneratedDrawTextures.Add(MoveTemp(binding));
        }
    }
    for (const auto& plane : definition.Ribbons)
    {
        if (plane.Definition.assetPath == TEXT("builtin:generated-texture") &&
            !definition.GeneratedDrawTextures.ContainsByPredicate([&](const auto& binding) {
                return binding.NodeId == plane.Definition.nodeId && binding.bMainTexture;
            }))
        {
            return Fail(TEXT("Generated Ribbon marker has no executable source binding."));
        }
    }
    for (const auto& transform : definition.GpuDrawTransforms)
    {
        auto isParticle = definition.GpuNodeIds.Contains(transform.Key);
        auto isFluid = definition.FluidPrograms.ContainsByPredicate(
            [&transform](const auto& program) { return program.NodeId == transform.Key; }) ||
            definition.Fluid3DPrograms.ContainsByPredicate(
            [&transform](const auto& program) { return program.NodeId == transform.Key; });
        if (!isParticle && !isFluid)
            return Fail(TEXT("GPU draw Matrix binding does not match an executable GPU container."));
    }
    for (const auto& transform : definition.GpuEmitterTransforms)
        if (!definition.GpuNodeIds.Contains(transform.Key))
            return Fail(TEXT("Emitter Matrix requires an executable particle container."));
    for (const auto& discontinuity : definition.GpuDiscontinuity)
        if (!definition.GpuNodeIds.Contains(discontinuity.Key))
            return Fail(TEXT("GPU Owner Discontinuity requires an executable particle container."));
    for (const auto& position : definition.GpuEmitterPositions)
    {
        return Fail(TEXT("GPU Emitter Position is not supported. Connect an Emitter Matrix instead."));
    }
    for (auto index = 0; index < definition.Gpu.Num(); ++index)
        if (definition.Gpu[index]->HasDynamicSpawnRate() != definition.GpuSpawnRates.Contains(definition.GpuNodeIds[index]))
            return Fail(TEXT("GPU spawn rate metadata and scope binding do not match."));
    for (const auto& rate : definition.GpuSpawnRates)
        if (!definition.GpuNodeIds.Contains(rate.Key))
            return Fail(TEXT("GPU spawn rate requires an executable particle container."));
    for (const auto& burst : definition.GpuBurstTriggers)
    {
        if (!definition.GpuNodeIds.Contains(burst.Key))
        {
            return Fail(TEXT("GPU burst requires an executable particle container in the same scope; Fluid does not consume particle bursts."));
        }
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpuDrawTransform(const FDefinition& definition, FGuid nodeId,
    FGuid container, int64 instance,
    FMatrix44f& matrix, bool& connected, bool emitterBinding, bool effectSpace)
{
    const auto* rows = (emitterBinding ? definition.GpuEmitterTransforms : definition.GpuDrawTransforms).Find(nodeId);
    if (!rows)
    {
        matrix = FMatrix44f::Identity;
        connected = false;
        return true;
    }
    if (!rows || rows->Num() != 4)
        return Fail(TEXT("GPU draw Matrix binding is incomplete."));
    connected = true;
    matrix = FMatrix44f::Identity;
    for (auto row = 0; row < 4; ++row)
    {
        auto value = FVector4{};
        auto width = int32{};
        auto result = container.IsValid()
            ? Owner.ReadChildValue(container, instance, (*rows)[row], value, width)
            : Owner.ReadRootValue((*rows)[row], value, width);
        if (result != ELiberaRuntimeResult::Ok || width != 4 || !Finite(value))
            return Fail(TEXT("GPU draw Matrix row could not be read as a finite FloatX4 from its matching scope."));
        for (auto column = 0; column < 4; ++column)
            matrix.M[row][column] = static_cast<float>(value[column]);
    }
    if (!emitterBinding && !effectSpace) matrix = FMatrix44f(Owner.EffectToHostMatrix().GetTransposed()) * matrix;
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpuEffectValues(const FDefinition& definition, FGuid nodeId,
    FGuid container, int64 instance, FLiberaGpuEffectValues& values)
{
    values = FLiberaGpuEffectValues{};
    const auto* rows = definition.GpuDiscontinuity.Find(nodeId);
    if (!rows) return true;
    if (rows->Num() != FLiberaGpuEffectValues::RowCount)
        return Fail(TEXT("GPU Owner Discontinuity binding is incomplete."));
    for (auto row = 0; row < FLiberaGpuEffectValues::RowCount; ++row)
    {
        auto value = FVector4{};
        auto width = int32{};
        const auto result = container.IsValid()
            ? Owner.ReadChildValue(container, instance, (*rows)[row], value, width)
            : Owner.ReadRootValue((*rows)[row], value, width);
        if (result != ELiberaRuntimeResult::Ok || width != 4 || !Finite(value))
            return Fail(TEXT("GPU Owner Discontinuity row could not be read as a finite FloatX4 from its matching scope."));
        values.Rows[row] = FVector4f(float(value.X), float(value.Y), float(value.Z), float(value.W));
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ValidatePendingGpuDispatches()
{
    auto scheduled = TSet<FLiberaScopedGpuKey>{};
    for (const auto& dispatch : PendingGpuDispatches)
    {
        if (!LiberaGpuFrameBoundary::CanIssue(dispatch, bGpuBoundaryOnlyStaged))
        {
            return Fail(TEXT("A nonadvancing GPU boundary contains simulation or burst mutation."));
        }
        const auto runtime = GpuScopes.Find(dispatch.Key);
        const auto definition = Definitions.Find(dispatch.Key.Container);
        if (!dispatch.Key.IsValid() || !runtime || !IsValid(*runtime) || scheduled.Contains(dispatch.Key))
        {
            return Fail(TEXT("GPU frame contains a missing or duplicate scoped producer: ") + dispatch.Key.Describe());
        }
        if (!definition)
        {
            return Fail(TEXT("GPU staged system lost its prepared definition: ") + dispatch.Key.Describe());
        }
        scheduled.Add(dispatch.Key);
    }
    if (scheduled.Num() != GpuScopes.Num())
    {
        return Fail(TEXT("GPU frame omitted an owned system; no producer was submitted."));
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::IssueGpuFrame()
{
    check(IsInGameThread());
    if (bGpuAdmissionClosed)
    {
        return false;
    }
    if (!bGpuFrameStaged)
    {
        return Fail(TEXT("GPU issue requires one complete staged frame, not another Host advance."));
    }
    // CPU scene submission must not turn a stale GPU plan into success.
    // Recheck the same owners and async revocation immediately before
    // issuing any producer; no borrowed Host storage survives Stage.
    for (const auto& instance : Instances)
    {
        if (!ValidateGpuScope(*instance))
        {
            return false;
        }
    }
    if (!ValidatePendingGpuDispatches())
    {
        return false;
    }
    for (const auto& dispatch : PendingGpuDispatches)
    {
        const auto runtime = GpuScopes.FindChecked(dispatch.Key);
        if (dispatch.bClearBursts)
        {
            runtime->ClearPendingBursts();
        }
        if (dispatch.Burst > 0)
        {
            runtime->QueueBurst(dispatch.Burst);
        }
        if (LiberaGpuFrameBoundary::NeedsSimulation(dispatch))
        {
            runtime->Tick(dispatch.Delta, dispatch.EmissionDelta);
        }
    }
    bGpuFrameStaged = false;
    bGpuBoundaryOnlyStaged = false;
    PendingGpuDispatches.Reset();
    WriteGpuModels();
    return true;
}

namespace
{
// GpuIndex counts the definition's particle programs; the instance's runtimes put fluids first.
ULiberaGpuEffectRuntime* GpuModelRuntime(const FInstance& instance, int32 gpuIndex)
{
    if (!instance.Definition->GpuNodeIds.IsValidIndex(gpuIndex)) return nullptr;
    const auto& id = instance.Definition->GpuNodeIds[gpuIndex];
    for (auto index = 0; index < instance.Gpu.Num(); ++index)
        if (instance.GpuRuntimeNodeIds.IsValidIndex(index) && instance.GpuRuntimeNodeIds[index] == id &&
            !instance.GpuRuntimeIsFluid[index])
            return instance.Gpu[index].Get();
    return nullptr;
}
}

bool FLiberaSpawnableRenderState::FImpl::SpawnGpuModels(FInstance& instance)
{
    for (const auto& model : instance.Definition->GpuModels)
    {
        auto* runtime = GpuModelRuntime(instance, model.GpuIndex);
        if (!runtime || !(model.bMetaball ? runtime->GetMetaballSteps() : model.bSprite ? runtime->GetSpriteSteps() :
                runtime->GetModelSteps()).Contains(model.FlowId))
            return Fail(TEXT("A GPU model, sprite or metaball renderer lost its GPU program."));
        instance.GpuRenderTargets.Emplace();
        if (model.bMetaball)
        {
            // The surface the metaball compute writes, drawn by a dynamic primitive in host space.
            auto* material = MakeMetaballMaterial(model.Sprite);
            auto* world = Owner.GetWorld();
            if (!material || !world || !world->Scene) return Fail(TEXT("Could not create a GPU metaball material."));
            auto surface = MakeShared<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>(world->Scene->GetFeatureLevel(),
                uint32(runtime->GetMetaballMaxVertices(model.FlowId)));
            auto primitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
            primitive->Placement = model.Placement;
            if (!primitive->Create(Owner, material, FTransform::Identity, nullptr, {}, surface))
                return Fail(TEXT("Could not register a GPU metaball primitive."));
            // The surface's extent is known only on the GPU: bounds that never cull it, unless the renderer has a
            // Fixed box (#133), which replaces them.
            primitive->SetLocalBounds(FBoxSphereBounds(FVector::ZeroVector, FVector(HALF_WORLD_MAX), HALF_WORLD_MAX));
            primitive->SetTransform(FTransform::Identity);
            instance.GpuModels.Emplace();
            instance.GpuModelMaterials.Add({TStrongObjectPtr<UMaterialInterface>(material)});
            instance.GpuSpriteMaterials.Emplace(material);
            instance.GpuMetaballSurfaces.Add(MoveTemp(surface));
            instance.GpuMetaballs.Add(MoveTemp(primitive));
            continue;
        }
        instance.GpuMetaballSurfaces.Emplace();
        instance.GpuMetaballs.Emplace();
        if (model.bSprite && !model.Sprite.TargetSlot.IsNone())
        {
            // #112: drawn into its render target slot per view (no primitive, no GPU Scene instances).
            instance.GpuModels.Emplace();
            instance.GpuModelMaterials.Emplace();
            instance.GpuSpriteMaterials.Emplace();
            instance.GpuRenderTargets.Last() = MakeRenderTargetHandle(model.Sprite.TargetSlot, model.Sprite.TargetBlend, model.Placement.Order);
            continue;
        }
        if (model.bSprite)
        {
            // The sprite quad: colour plus the system channels 4-19 per instance.
            auto* material = MakeSpriteMaterial(model.Sprite);
            if (!material) return Fail(TEXT("Could not create a GPU sprite material."));
            auto overrides = TArray<TObjectPtr<UMaterialInterface>>{material};
            auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            primitive->Placement = model.Placement;
            if (!primitive->CreateForCompute(Owner, model.Sprite.Mesh.Get(), overrides,
                    runtime->GetStepInstanceCount(model.FlowId), LiberaSpriteMaterials::kLbSystemChannels))
                return Fail(TEXT("Could not register a GPU sprite primitive."));
            instance.GpuModels.Add(MoveTemp(primitive));
            instance.GpuModelMaterials.Add({TStrongObjectPtr<UMaterialInterface>(material)});
            instance.GpuSpriteMaterials.Emplace(material);
            continue;
        }
        instance.GpuSpriteMaterials.Emplace();
        auto materials = TArray<TStrongObjectPtr<UMaterialInterface>>{};
        if (!MakeModelMaterials(model.Draw, materials)) return false;
        auto overrides = TArray<TObjectPtr<UMaterialInterface>>{};
        for (const auto& material : materials) overrides.Add(material.Get());
        auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        primitive->Placement = model.Placement;
        if (!primitive->CreateForCompute(Owner, model.Draw.Mesh.Get(), overrides,
                runtime->GetParticleCapacity()))
            return Fail(TEXT("Could not register a GPU model primitive."));
        instance.GpuModels.Add(MoveTemp(primitive));
        instance.GpuModelMaterials.Add(MoveTemp(materials));
    }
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
    const auto visible = actor && !actor->IsHidden() && (!root || root->IsVisible());
    for (const auto& instance : Instances)
    {
        if (!instance->GpuModels.IsEmpty()) readCamera(instance->Definition->RenderView);
        for (auto index = 0; index < instance->GpuModels.Num(); ++index)
        {
            const auto& model = instance->Definition->GpuModels[index];
            const auto& primitive = instance->GpuModels[index];
            if (model.bSprite && !model.Sprite.TargetSlot.IsNone())
            {
                SubmitGpuSpriteTarget(*instance, index, visible);
                continue;
            }
            if ((model.bSprite || model.bMetaball) && !model.Sprite.ProceduralMaterial.IsEmpty() && instance->Procedural &&
                instance->GpuSpriteMaterials.IsValidIndex(index) && instance->GpuSpriteMaterials[index].IsValid())
            {
                auto* material = instance->GpuSpriteMaterials[index].Get();
                if (auto* texture = instance->Procedural->GetResourceTexture(model.Sprite.ProceduralMaterial))
                    material->SetTextureParameterValue(TEXT("Texture"), texture);
                instance->Procedural->BindMaterial(model.Sprite.ProceduralMaterial, material);
            }
            // #133: Fixed bounds follow the owner, Camera bounds (#128) the drawing camera; the CPU never measures GPU geometry.
            if (primitive) primitive->RefreshBounds();
            if (model.bMetaball && instance->GpuMetaballs.IsValidIndex(index) && instance->GpuMetaballs[index])
                instance->GpuMetaballs[index]->RefreshBounds();
            // #135: skip the Render Graph and instance writes of a card the engine has not drawn for 2 frames (the
            // simulation ran in Tick). Without Fixed bounds the primitive covers the world and is never culled.
            {
                const auto* drawn = model.bMetaball && instance->GpuMetaballs.IsValidIndex(index)
                    ? instance->GpuMetaballs[index].Get() : nullptr;
                const auto last = drawn ? drawn->GetLastDrawnTime()
                    : primitive ? primitive->GetLastDrawnTime() : -1000.0f;
                const auto id = instance->Definition->GpuNodeIds.IsValidIndex(model.GpuIndex)
                    ? instance->Definition->GpuNodeIds[model.GpuIndex] : FGuid{};
                if (!ShouldBuildDraw(*instance, id, (model.bMetaball ? 5u : 4u) | (uint32(index) << 8), last,
                        !model.Placement.Slot.IsNone() || (!drawn && !primitive)))
                    continue;
            }
            if (model.bMetaball)
            {
                auto* runtime = GpuModelRuntime(*instance, model.GpuIndex);
                if (runtime && instance->GpuMetaballSurfaces.IsValidIndex(index) && instance->GpuMetaballSurfaces[index])
                    runtime->WriteMetaballSurface(instance->GpuMetaballSurfaces[index], model.FlowId, inverseView, origin, projection, time);
                continue;
            }
            if (!model.bSprite && instance->GpuModelMaterials.IsValidIndex(index) &&
                !UpdateModelMaterialInputs(*instance, model.Draw, instance->GpuModelMaterials[index]))
            {
                continue;
            }
            if (auto* runtime = primitive ? GpuModelRuntime(*instance, model.GpuIndex) : nullptr)
                runtime->WriteModelInstances(primitive->GetScene(), primitive->GetSceneDesc(),
                    model.FlowId, inverseView, origin, projection, time);
        }
    }
}
