// GPU programs and their scopes: reading (Core's GPU payload), admission, registration and retirement.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralScope.h"
#include "Engine/StaticMesh.h"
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

namespace
{
namespace lbgpu = liberafx::gpu_payload;

TArray<FGuid> Rows(const lbgpu::MatrixRows& rows)
{
    auto out = TArray<FGuid>{};
    for (const auto& row : rows) out.Add(Guid(row));
    return out;
}

FString IdText(const lbgpu::Id& id)
{
    return Guid(id).ToString(EGuidFormats::DigitsWithHyphens).ToLower();
}

}

bool FLiberaSpawnableRenderState::FImpl::ReadGpuRenderer(const liberafx::gpu_payload::Renderer& renderer, int32 gpuIndex,
    FDefinition& definition)
{
    // #112: the renderer's Target. Sprites with Procedural or default materials draw into a slot as quads; models,
    // metaballs and Engine Material sprites through their primitive (#132, placement.Slot).
    auto targetSlot = FName{};
    auto targetBlend = int8(-1);
    auto entry = FDefinition::FGpuModel{};
    if (!ReadRenderTarget(renderer.target, targetSlot, &targetBlend) ||
        !ReadPlacement(renderer.target, renderer.bounds, definition, entry.Placement))
        return false;
    entry.GpuIndex = gpuIndex;
    entry.FlowId = Text(renderer.flowId);
    const auto material = Text(renderer.material);
    const auto procedural = renderer.proceduralMaterial ? IdText(*renderer.proceduralMaterial) : FString{};
    switch (renderer.kind)
    {
    case lbgpu::RendererKind::Decal:
        // #175: engine decals placed from the read-back Render Graph rows, with its Engine Material or the default decal.
        entry.bDecal = true;
        if (material == TEXT("builtin:engine-material"))
        {
            if (!ReadEngineMaterial(renderer.materials, renderer.textures, renderer.inputs, false, entry.Sprite.SpriteMaterial))
                return false;
            entry.Sprite.Material.Reset(entry.Sprite.SpriteMaterial.Materials[0].Get());
            entry.Sprite.bCustomMaterial = true;
        }
        else if (material != TEXT("builtin:default-decal"))
            return Fail(TEXT("Unsupported GPU decal material: ") + material);
        break;
    case lbgpu::RendererKind::Metaball:
        // A surface the compute builds, drawn with its Material pin.
        entry.bMetaball = true;
        if (material == TEXT("builtin:procedural-material"))
        {
            if (procedural.IsEmpty()) return Fail(TEXT("A procedural GPU metaball needs its Procedural Material."));
            entry.Sprite.ProceduralMaterial = procedural;
        }
        else if (material == TEXT("builtin:engine-material"))
        {
            if (!ReadEngineMaterial(renderer.materials, renderer.textures, renderer.inputs, false, entry.Sprite.SpriteMaterial))
                return false;
            entry.Sprite.Material.Reset(entry.Sprite.SpriteMaterial.Materials[0].Get());
            entry.Sprite.bCustomMaterial = true;
        }
        else if (material != TEXT("builtin:default-metaball"))
            return Fail(TEXT("Unsupported GPU metaball material: ") + material);
        break;
    case lbgpu::RendererKind::Sprite:
        // Drawn with its material (sprite-materials.md).
        entry.bSprite = true;
        entry.Sprite.bAdditive = renderer.blend == liberafx::draw::Blend::Additive;
        if (!ReadSpriteMaterialChoice(material, procedural, renderer.materials, renderer.textures, renderer.inputs, renderer.soft,
                entry.Sprite))
            return false;
        entry.Sprite.TargetSlot = entry.Sprite.bCustomMaterial ? FName{} : targetSlot;
        entry.Sprite.TargetBlend = targetBlend;
        break;
    default:
        // #181: a Procedural Model of the scope, drawn with its Procedural Material or white (Core checked the pair).
        if (renderer.proceduralModel)
        {
            auto error = FString{};
            entry.ProceduralModel = IdText(*renderer.proceduralModel);
            entry.Sprite.ProceduralMaterial = procedural;
            entry.Sprite.Material.Reset(LiberaProceduralMaterial::ResolveSprite(false, error));
            if (!entry.Sprite.Material.IsValid()) return Fail(error);
            break;
        }
        // An engine model drawn by engine instancing, read like a CPU model renderer's.
        if (!renderer.model || !ReadModel(*renderer.model, definition.GpuNodeIds.IsValidIndex(gpuIndex)
                ? definition.GpuNodeIds[gpuIndex] : FGuid{}, entry.Draw))
            return renderer.model ? false : Fail(TEXT("A GPU model renderer has no model."));
        CheckInstancedUsage(entry.Draw, TEXT("model")); // #285: not drawn without the instanced usage
        break;
    }
    definition.GpuModels.Add(MoveTemp(entry));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpuTopologyMaterial(const liberafx::gpu_payload::TopologyDraw& draw,
    int32 gpuIndex, int32 topologyIndex, FDefinition& definition)
{
    if (draw.publishOnly || !draw.surface()) return true; // never drawn, or the strip pass over white
    if (draw.material == "builtin:procedural-material")
    {
        if (!draw.proceduralMaterial) return Fail(TEXT("A procedural GPU ribbon needs its Procedural Material."));
        definition.GpuTopologyTextures.Add({gpuIndex, topologyIndex, IdText(*draw.proceduralMaterial)});
        return true;
    }
    // An Engine Material: the strips draw as a surface with it (Core checked: exactly one material, slot 0).
    auto entry = FDefinition::FGpuModel{};
    if (!ReadPlacement(draw.target, draw.bounds, definition, entry.Placement)) return false;
    entry.GpuIndex = gpuIndex;
    entry.bRibbonSurface = true;
    entry.TopologyIndex = topologyIndex;
    if (!ReadEngineMaterial(draw.materials, draw.textures, draw.inputs, false, entry.Sprite.SpriteMaterial)) return false;
    entry.Sprite.Material.Reset(entry.Sprite.SpriteMaterial.Materials[0].Get());
    entry.Sprite.bCustomMaterial = true;
    definition.GpuModels.Add(MoveTemp(entry));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpu(const std::vector<std::uint8_t>& snapshots, const std::vector<std::uint8_t>& programs,
    const std::vector<std::uint8_t>& renderConfiguration, FDefinition& definition, FGuid container)
{
    auto payload = lbgpu::ScopePayload{};
    auto describeError = liberafx::draw::DescribeError{};
    const auto scope = lbgpu::ScopeJson{snapshots.data(), snapshots.size(), programs.data(), programs.size(),
        renderConfiguration.data(), renderConfiguration.size()};
    const auto result = lbgpu::readGpuPayload(scope, payload, &describeError);
    if (result != liberafx::Result::Ok)
        return Fail(TEXT("Invalid GPU payload: ") + Text(describeError.message),
            result == liberafx::Result::UnsupportedBinary ? ELiberaRuntimeResult::UnsupportedBinary : ELiberaRuntimeResult::InvalidValueType);
    if (!payload.programs.empty() && GUsingNullRHI) return Fail(TEXT("GPU execution requires a real SM5 graphics device, not NullRHI."));
    for (auto& program : payload.programs)
    {
        const auto id = Guid(program.nodeId);
        const auto gpuIndex = definition.Gpu.Num();
        definition.GpuNodeIds.Add(id);
        for (const auto& renderer : program.renderers)
        {
            if (renderer.proceduralMaterial)
                definition.GpuProceduralMaterials.FindOrAdd(id).Add(Text(renderer.flowId), IdText(*renderer.proceduralMaterial));
            if (!ReadGpuRenderer(renderer, gpuIndex, definition)) return false;
        }
        // #112: a GPU Ribbon Renderer under a Render Texture target is not drawn yet (its global-shader pass has no slot
        // path, #132 remaining): the program does not get it. #140: a publish-only topology is never drawn, so it stays;
        // the pointSetPublishes entries follow the kept draws' new indices.
        auto kept = std::vector<lbgpu::TopologyDraw>{};
        auto keptIndex = std::vector<std::uint32_t>(program.topologyDraws.size(), lbgpu::kLbNoTopologyDraw);
        for (std::size_t index = 0; index < program.topologyDraws.size(); ++index)
        {
            auto& draw = program.topologyDraws[index];
            auto targetSlot = FName{};
            if (!ReadRenderTarget(draw.target, targetSlot)) return false;
            if (draw.publishOnly || !SkipRenderTarget(targetSlot, TEXT("A GPU Ribbon Renderer")))
            {
                keptIndex[index] = static_cast<std::uint32_t>(kept.size());
                kept.push_back(std::move(draw));
            }
        }
        program.topologyDraws = std::move(kept);
        for (auto& publish : program.pointSetPublishes)
            if (publish.topology != lbgpu::kLbNoTopologyDraw) publish.topology = keptIndex[publish.topology];
        // #181: the ribbons' Material pins (in the asset's GetTopologyDraws() order).
        for (std::size_t index = 0; index < program.topologyDraws.size(); ++index)
            if (!ReadGpuTopologyMaterial(program.topologyDraws[index], gpuIndex, int32(index), definition)) return false;
        auto error = FString{};
        auto asset = TStrongObjectPtr<ULiberaGpuEffectAsset>(ULiberaGpuEffectAsset::CreateInMemory(&Owner, program,
            [this](const FString& identity) { return Resolve<UTexture2D>(identity, ELiberaPackageResourceKind::Texture); }, error));
        if (!asset.IsValid()) return Fail(TEXT("GPU program rejected: ") + error);
        auto registers = uint64{};
        auto packetBytes = uint64{};
        for (const auto& kernel : program.kernels)
        {
            registers = FMath::Max(registers, uint64(kernel.registers));
            packetBytes += kernel.packet.size();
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
        // #140: each published Point Set's snapshot and its readback ring.
        for (const auto& publish : asset->GetPointSetPublishes())
            topologyBytes += (uint64(publish.RegionWords) * 4 + publish.ScratchWords) * 4;
        const auto requiredBytes = uint64(asset->GetCapacity()) * (80 + registers * 4) + packetBytes + topologyBytes; // #225: register words
        if (requiredBytes > ULiberaGpuEffectAsset::MaximumGpuBytes - definition.GpuBytes)
            return Fail(TEXT("GPU scope exceeds the 256 MiB budget."));
        definition.GpuBytes += requiredBytes;
        definition.Gpu.Add(MoveTemp(asset));
        // The render configuration's bindings of this program.
        if (program.drawMatrix) definition.GpuDrawTransforms.Add(id, Rows(*program.drawMatrix));
        if (program.emitterMatrix) definition.GpuEmitterTransforms.Add(id, Rows(*program.emitterMatrix));
        if (program.discontinuity)
        {
            auto& rows = definition.GpuDiscontinuity.Add(id);
            for (const auto& row : *program.discontinuity) rows.Add(Guid(row));
        }
        if (program.burstTrigger)
            definition.GpuBurstTriggers.Add(id, TPair<FGuid, FGuid>(Guid(program.burstTrigger->countNode), Guid(program.burstTrigger->valueNode)));
        if (program.dynamicSpawnRate)
            definition.GpuSpawnRates.Add(id, TPair<FGuid, int32>(Guid(program.spawnRateSource), int32(program.spawnRateComponent)));
    }
    for (const auto& fluid : payload.fluids2D)
    {
        auto program = FFluidProgram{};
        program.NodeId = Guid(fluid.nodeId);
        program.Settings = fluid.settings;
        program.SizeScale = static_cast<float>(fluid.sizeScale);
        program.bAutomaticPlane = fluid.automaticPlane;
        program.FluidField = LiberaGpuFluidFieldFrom(fluid.field);
        const auto fluidBytes = uint64(program.Settings.width) * program.Settings.height * 144;
        if (fluidBytes > ULiberaGpuEffectAsset::MaximumGpuBytes - definition.GpuBytes)
            return Fail(TEXT("GPU fluid scope exceeds the 256 MiB buffer and texture budget."));
        definition.GpuBytes += fluidBytes;
        if (fluid.drawMatrix) definition.GpuDrawTransforms.Add(program.NodeId, Rows(*fluid.drawMatrix));
        definition.FluidPrograms.Add(MoveTemp(program));
    }
    if (!payload.fluids3D.empty() && GUsingNullRHI) return Fail(TEXT("Fluid 3D requires a real SM5 graphics device, not NullRHI."));
    for (const auto& volume : payload.fluids3D)
    {
        auto program = FFluid3DProgram{};
        program.NodeId = Guid(volume.nodeId);
        program.Settings = volume.settings;
        program.FieldSource = LiberaGpuFieldSourceFrom(volume.fieldSource);
        program.FluidField = LiberaGpuFluidFieldFrom(volume.field);
        // Fluid3DCompiler.OwnedBytes: seven float4 grids, the two-float4 Published buffer, the nodes,
        // and the World Field cell table with its readback ring.
        auto volumeBytes = liberafx::gpu::fluid3DCellCount(program.Settings) * 144 + liberafx::gpu::kLbFluid3DNodeVectors * 16;
        if (program.FieldSource.IsSource()) volumeBytes += (16 + uint64(program.FieldSource.Slots) * 20) * 4;
        if (volumeBytes > ULiberaGpuEffectAsset::MaximumGpuBytes - definition.GpuBytes)
            return Fail(TEXT("GPU Fluid 3D scope exceeds the 256 MiB buffer budget."));
        definition.GpuBytes += volumeBytes;
        if (volume.drawMatrix) definition.GpuDrawTransforms.Add(program.NodeId, Rows(*volume.drawMatrix));
        definition.Fluid3DPrograms.Add(MoveTemp(program));
    }
    for (const auto& producer : payload.ancestorProducers)
    {
        auto ancestor = FAncestorProducer{};
        ancestor.NodeId = Guid(producer.nodeId);
        if (producer.container) ancestor.Container = Guid(*producer.container);
        ancestor.bVolume = producer.kind == lbgpu::ProducerKind::Fluid3D;
        definition.AncestorProducers.Add(ancestor);
    }
    // Draw texture slots fed by a Fluid 2D of this scope: the engine material must expose the parameter.
    for (const auto& source : payload.generatedDrawBindings)
    {
        auto binding = FGeneratedDrawTexture{};
        binding.NodeId = Guid(source.nodeId);
        binding.ProducerNodeId = Guid(source.producer);
        binding.Output = source.output;
        binding.Slot = source.slot;
        binding.bMainTexture = source.mainTexture;
        binding.Parameter = FMaterialParameterInfo(*Text(source.name), EMaterialParameterAssociation(source.association), source.index);
        // A Direct Draw / CPU Model card's Engine Material, or a CPU / Direct Metaball card's (slot 0).
        FDraw* draw = nullptr;
        auto* cpuModel = definition.CpuParticles.FindByPredicate([&](const auto& item) {
            return item.bModel && item.ProceduralModel.IsEmpty() && item.Id == binding.NodeId; });
        if (cpuModel) draw = &cpuModel->ModelDraw;
        auto* cpuMetaball = draw ? nullptr : definition.CpuParticles.FindByPredicate([&](const auto& item) {
            return item.bMetaball && item.Material.IsValid() && item.Id == binding.NodeId; });
        if (cpuMetaball) draw = &cpuMetaball->SpriteMaterial;
        const auto* plane = definition.Ribbons.FindByPredicate([&](const auto& item) { return item.Definition.nodeId == binding.NodeId; });
        if (binding.bMainTexture)
        {
            if (!(plane && plane->Definition.assetPath == TEXT("builtin:generated-texture")))
                return Fail(TEXT("Generated main texture requires a Sprite or Ribbon marker."));
            binding.Slot = 0;
            binding.Parameter = FMaterialParameterInfo(TEXT("Texture"));
        }
        else if (!draw || source.name.empty() || !draw->Materials.IsValidIndex(binding.Slot) ||
            !HasParameter(draw->Materials[binding.Slot].Get(), binding.Parameter, TEXT("texture")))
        {
            return Fail(TEXT("Generated material texture parameter is unavailable."));
        }
        if (definition.GeneratedDrawTextures.ContainsByPredicate([&](const auto& other) {
                return other.NodeId == binding.NodeId && other.Slot == binding.Slot && other.Parameter == binding.Parameter; }))
            return Fail(TEXT("Duplicate generated material texture binding."));
        // A material instance for the slot; the generated texture is set at spawn.
        if (cpuModel) cpuModel->ModelDraw.Textures.Add({binding.Slot, binding.Parameter, nullptr});
        definition.GeneratedDrawTextures.Add(MoveTemp(binding));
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
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpuDrawTransform(const FDefinition& definition, FGuid nodeId,
    FGuid container, int64 instance,
    FMatrix44f& matrix, bool& connected, bool emitterBinding, bool effectSpace, int32 fixedStep)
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
        const auto result = ReadScopeValue(container, instance, (*rows)[row], fixedStep, value, width);
        if (result != ELiberaRuntimeResult::Ok || width != 4 || !Finite(value))
            return Fail(TEXT("GPU draw Matrix row could not be read as a finite FloatX4 from its matching scope."));
        for (auto column = 0; column < 4; ++column)
            matrix.M[row][column] = static_cast<float>(value[column]);
    }
    if (!emitterBinding && !effectSpace) matrix = FMatrix44f(Owner.EffectToHostMatrix().GetTransposed()) * matrix;
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpuEffectValues(const FDefinition& definition, FGuid nodeId,
    FGuid container, int64 instance, FLiberaGpuEffectValues& values, int32 fixedStep)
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
        const auto result = ReadScopeValue(container, instance, (*rows)[row], fixedStep, value, width);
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
    // #140: every GPU Point Set source's snapshot is recorded before any system of the frame steps.
    {
        auto runtimes = TArray<ULiberaGpuEffectRuntime*>{};
        for (const auto& dispatch : PendingGpuDispatches)
            if (LiberaGpuFrameBoundary::NeedsSimulation(dispatch)) runtimes.Add(GpuScopes.FindChecked(dispatch.Key));
        ULiberaGpuEffectRuntime::RecordPointSetSnapshots(runtimes);
    }
    // #250: a fixed-step effect that interpolates draws its GPU particles between the step before the last and the last
    // step: the particles are copied just before the frame's last step and mixed by the clock's alpha after it.
    auto fixedSteps = int32{};
    const auto fixedStep = Owner.ReadFixedStep(fixedSteps) > 0;
    const auto renderBlend = fixedStep ? Owner.ReadRenderBlend() : -1.0f;
    // #274: the steps of systems of one template are recorded together (one pass per kernel), before the models read
    // them: round k holds the k-th step of every system and is recorded when the round ends, so a #250 copy taken before
    // a system's last step sees its step before.
    struct FBatchScope
    {
        bool bOpen = true;
        FBatchScope() { ULiberaGpuEffectRuntime::BeginGpuBatch(); }
        void End() { if (bOpen) ULiberaGpuEffectRuntime::EndGpuBatch(); bOpen = false; }
        ~FBatchScope() { End(); }
    };
    auto rounds = int32{1};
    for (const auto& dispatch : PendingGpuDispatches)
    {
        if (dispatch.bClearBursts) GpuScopes.FindChecked(dispatch.Key)->ClearPendingBursts();
        rounds = FMath::Max(rounds, dispatch.Steps.Num());
    }
    for (auto round = 0; round < rounds; ++round)
    {
        FBatchScope batch;
        for (const auto& dispatch : PendingGpuDispatches)
        {
            const auto runtime = GpuScopes.FindChecked(dispatch.Key);
            if (!dispatch.Steps.IsEmpty())
            {
                // #147: one simulation per fixed step, each with its own burst and spawn rate.
                if (round >= dispatch.Steps.Num()) continue;
                const auto& step = dispatch.Steps[round];
                const auto last = round + 1 == dispatch.Steps.Num();
                if (!runtime->SetEmitterTransform(step.Emitter) || !runtime->SetEffectValues(step.Effect))
                    return Fail(runtime->LastError, ELiberaRuntimeResult::InvalidArgument);
                if (step.Burst > 0) runtime->QueueBurst(step.Burst);
                if (step.SpawnRate >= 0 && !runtime->SetDynamicSpawnRate(step.SpawnRate))
                    return Fail(runtime->LastError, ELiberaRuntimeResult::InvalidArgument);
                if (renderBlend >= 0 && last) runtime->CaptureRenderPrevious(); // #250
                if (step.Delta > 0 || step.Burst > 0) runtime->Tick(step.Delta, step.EmissionDelta);
                if (last) runtime->SetRenderBlend(renderBlend);
                continue;
            }
            if (round != 0) continue;
            if (dispatch.Burst > 0)
            {
                runtime->QueueBurst(dispatch.Burst);
            }
            if (LiberaGpuFrameBoundary::NeedsSimulation(dispatch))
            {
                runtime->Tick(dispatch.Delta, dispatch.EmissionDelta);
            }
            if (fixedStep) runtime->SetRenderBlend(renderBlend); // #250: a frame without a step mixes by the new alpha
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
        if (!runtime || (model.bRibbonSurface ? runtime->GetTopologySurfaceMaxVertices(model.TopologyIndex) <= 0 :
                !(model.bDecal ? runtime->GetDecalSteps() : model.bMetaball ? runtime->GetMetaballSteps() : model.bSprite ? runtime->GetSpriteSteps() :
                runtime->GetModelSteps()).Contains(model.FlowId)))
            return Fail(TEXT("A GPU model, sprite, metaball or ribbon renderer lost its GPU program."));
        instance.GpuRenderTargets.Emplace();
        if (model.bDecal)
        {
            // #175: a decal pool on the actor and its decal material; no primitive.
            auto* actor = Owner.GetOwner();
            auto* material = actor ? MakeDecalMaterial(model.Sprite) : nullptr;
            if (!material) return Fail(TEXT("Could not create a GPU decal material."));
            instance.GpuDecals.Add(instance.GpuModels.Num(), MakeUnique<FLiberaDecalPool>(*actor));
            instance.GpuModels.Emplace();
            instance.GpuModelMaterials.Add({TStrongObjectPtr<UMaterialInterface>(material)});
            instance.GpuSpriteMaterials.Emplace();
            instance.GpuMetaballSurfaces.Emplace();
            instance.GpuMetaballs.Emplace();
            continue;
        }
        if (model.bMetaball || model.bRibbonSurface)
        {
            // The surface the metaball compute (or #181 the ribbon's expansion) writes, drawn by a dynamic primitive in
            // host space with the renderer's material.
            auto* material = MakeMetaballMaterial(model.Sprite);
            auto* world = Owner.GetWorld();
            if (!material || !world || !world->Scene) return Fail(TEXT("Could not create a GPU surface material."));
            auto surface = MakeShared<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>(world->Scene->GetFeatureLevel(),
                uint32(model.bRibbonSurface ? runtime->GetTopologySurfaceMaxVertices(model.TopologyIndex)
                    : runtime->GetMetaballMaxVertices(model.FlowId)));
            auto primitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
            primitive->Placement = InstancePlacement(model.Placement, instance);
            // #144 stage 5: the surface vertices are relative to the instance origin O.
            const auto origin = FTransform(Owner.EffectOriginHost());
            if (!primitive->Create(Owner, material, origin, nullptr, {}, surface))
                return Fail(TEXT("Could not register a GPU metaball primitive."));
            // The surface's extent is known only on the GPU: bounds that never cull it, unless the renderer has a
            // Fixed box (#133), which replaces them.
            primitive->SetLocalBounds(FBoxSphereBounds(FVector::ZeroVector, FVector(HALF_WORLD_MAX), HALF_WORLD_MAX));
            primitive->SetTransform(origin);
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
        if (!(model.bSprite ? model.Sprite.SpriteMaterial.NotDrawn : model.Draw.NotDrawn).IsEmpty())
        {
            // #285: a material without the instanced-static-mesh usage (warned once, in the statistics): no primitive.
            instance.GpuModels.Emplace();
            instance.GpuModelMaterials.Emplace();
            instance.GpuSpriteMaterials.Emplace();
            continue;
        }
        if (model.bSprite)
        {
            // The sprite quad: colour plus the system channels 4-19 per instance.
            auto* material = MakeSpriteMaterial(model.Sprite);
            if (!material) return Fail(TEXT("Could not create a GPU sprite material."));
            auto overrides = TArray<TObjectPtr<UMaterialInterface>>{material};
            auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            primitive->Placement = InstancePlacement(model.Placement, instance);
            if (!primitive->CreateForCompute(Owner, model.Sprite.Mesh.Get(), overrides,
                    runtime->GetStepInstanceCount(model.FlowId), LiberaSpriteMaterials::kLbSystemChannels))
                return Fail(TEXT("Could not register a GPU sprite primitive."));
            instance.GpuModels.Add(MoveTemp(primitive));
            instance.GpuModelMaterials.Add({TStrongObjectPtr<UMaterialInterface>(material)});
            instance.GpuSpriteMaterials.Emplace(material);
            continue;
        }
        if (!model.ProceduralModel.IsEmpty())
        {
            // #181: the scope's Procedural Model as a static mesh, instanced with its material (PICD 0-3 = colour).
            auto error = FString{};
            auto* mesh = instance.Procedural ? instance.Procedural->GetModelMesh(model.ProceduralModel, error) : nullptr;
            if (!mesh) return Fail(error.IsEmpty() ? TEXT("A GPU Model Renderer's Procedural Model has no scope.") : error);
            instance.GpuSpriteMaterials.Emplace();
            instance.GpuModels.Emplace();
            instance.GpuModelMaterials.Emplace();
            if (!CreateGpuProceduralModel(instance, instance.GpuModels.Num() - 1, mesh)) return false;
            continue;
        }
        instance.GpuSpriteMaterials.Emplace();
        auto materials = TArray<TStrongObjectPtr<UMaterialInterface>>{};
        if (!MakeModelMaterials(model.Draw, materials)) return false;
        auto overrides = TArray<TObjectPtr<UMaterialInterface>>{};
        for (const auto& material : materials) overrides.Add(material.Get());
        auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        primitive->Placement = InstancePlacement(model.Placement, instance);
        if (!primitive->CreateForCompute(Owner, model.Draw.Mesh.Get(), overrides,
                runtime->GetParticleCapacity()))
            return Fail(TEXT("Could not register a GPU model primitive."));
        instance.GpuModels.Add(MoveTemp(primitive));
        instance.GpuModelMaterials.Add(MoveTemp(materials));
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::CreateGpuFadeVariant(FInstance& instance, int32 index, int32 variant,
    FInstance::FGpuFadeVariant& out)
{
    const auto& model = instance.Definition->GpuModels[index];
    auto* runtime = GpuModelRuntime(instance, model.GpuIndex);
    if (!runtime) return Fail(TEXT("A GPU renderer lost its GPU program."));
    auto placement = InstancePlacement(model.Placement, instance);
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
                const auto last = drawn ? drawn->GetLastDrawnTime()
                    : primitive ? primitive->GetLastDrawnTime() : -1000.0f;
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
            const auto groups = readsFade ? LiberaLodViews::FadeVariants(instance->Lod, model.Placement.LodEntry) : 1;
            if (groups <= 1) instance->GpuFadeVariants.Remove(index);
            else
            {
                auto& variants = instance->GpuFadeVariants.FindOrAdd(index);
                if (variants.Num() > groups - 1) variants.SetNum(groups - 1);
                auto created = true;
                while (created && variants.Num() < groups - 1)
                    created = CreateGpuFadeVariant(*instance, index, variants.Num() + 1, variants.AddDefaulted_GetRef());
                if (!created)
                {
                    instance->GpuFadeVariants.Remove(index);
                    continue;
                }
            }
            const auto* variants = instance->GpuFadeVariants.Find(index);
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
                    write(instance->GpuMetaballSurfaces[index], 0);
                    if (variants)
                        for (auto group = 0; group < variants->Num(); ++group) write((*variants)[group].Surface, group + 1);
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
                runtime->WriteModelInstances(primitive->GetScene(), primitive->GetSceneDesc(),
                    model.FlowId, inverseView, origin, projection, time);
                if (variants)
                    for (auto group = 0; group < variants->Num(); ++group)
                        if (const auto& extra = (*variants)[group].Model)
                        {
                            extra->RefreshBounds();
                            runtime->WriteModelInstances(extra->GetScene(), extra->GetSceneDesc(), model.FlowId, inverseView,
                                origin, projection, time, group + 1);
                        }
            }
        }
    }
}
