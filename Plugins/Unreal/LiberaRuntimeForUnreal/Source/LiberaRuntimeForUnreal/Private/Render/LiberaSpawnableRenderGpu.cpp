// GPU programs and their scopes: reading (Core's GPU payload), admission, registration and retirement.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralScope.h"
#include "LiberaGraphics.h"
#include "Engine/StaticMesh.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "SceneInterface.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"

namespace
{
// #132: the plugin's own name for the material of a ribbon that has none and draws into a render target slot.
constexpr auto SlotRibbonMaterial = "builtin:slot-ribbon";
}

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

bool FLiberaSpawnableRenderState::FImpl::ReadGpuRenderer(const liberafx::gpu_payload::Renderer& renderer, uint32 particleLayout, int32 gpuIndex,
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
    entry.ViewDependent = renderer.viewDependent; // #285
    entry.FlowId = Text(renderer.flowId);
    entry.Sprite.Parameters = renderer.materialParameters; // #300
    if (const auto wrong = LiberaMaterialParameterList::Check(entry.Sprite.Parameters); !wrong.IsEmpty()) return Fail(wrong);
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
    case lbgpu::RendererKind::Light:
        entry.bLight = true; // #150 (LiberaSpawnableRenderGpuLights.cpp)
        entry.Light = renderer.light;
        break;
    case lbgpu::RendererKind::Metaball:
        // A surface the compute builds, drawn with its Material pin.
        entry.bMetaball = true;
        if (material == TEXT("builtin:procedural-material"))
        {
            if (procedural.IsEmpty()) return Fail(TEXT("A procedural GPU metaball needs its Procedural Material."));
            entry.Sprite.ProceduralMaterial = procedural;
            if (!ReadMetaballProcedural(definition, entry.Sprite)) return false;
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
        if (!ReadSpriteMaterialChoice(material, procedural, renderer.materials, renderer.textures, renderer.inputs, renderer.soft,
                definition, entry.Sprite))
            return false;
        entry.Sprite.TargetSlot = entry.Sprite.bCustomMaterial ? FName{} : targetSlot;
        entry.Sprite.TargetBlend = targetBlend;
        entry.FirstWord = static_cast<int32>(liberafx::gpu::gpuParticleFixedRows(particleLayout) * 4u);
        if (const auto words = LiberaProcedural::AttributeWords(definition.Procedural, entry.Sprite.ProceduralMaterial) - entry.FirstWord; words > 0)
        {
            entry.WordChannel = entry.SpriteFloats() + 4;
            entry.WordVectors = FMath::DivideAndRoundUp(words, 4);
            if (entry.SpriteFloats() > FLiberaNativeInstancedMeshPrimitive::kLbMaxExtraFloats)
                return Fail(TEXT("A GPU sprite's Procedural Material reads an attribute too far back in its particle; use fewer named attributes."));
        }
        break;
    case lbgpu::RendererKind::Model:
        // #181: a Procedural Model of the scope, drawn with its Procedural Material or white, or an Engine Material (#380).
        if (renderer.proceduralModel)
        {
            entry.ProceduralModel = IdText(*renderer.proceduralModel);
            if (renderer.model && !renderer.model->materials.empty())
            {
                if (LiberaProcedural::IsVertexAnimation(definition.Procedural, entry.ProceduralModel))
                    return Fail(TEXT("A Vertex Animation takes a Procedural Material, not an Engine Material."));
                if (definition.GpuNodeIds.IsValidIndex(gpuIndex)) entry.Draw.Id = definition.GpuNodeIds[gpuIndex];
                entry.Draw.Materials.Emplace(); // its one slot, without a material of its own
                if (!ReadModelMaterials(*renderer.model, entry.Draw)) return false;
                CheckInstancedUsage(entry.Draw, TEXT("model"));
                break;
            }
            entry.Sprite.ProceduralMaterial = procedural;
            entry.Sprite.ProceduralModel = entry.ProceduralModel; // #351: a Vertex Animation has masters of its own
            if (!ReadProceduralModelMaster(definition, entry.Sprite)) return false;
            break;
        }
        if (renderer.proceduralMaterial)
        {
            // #380: the master that draws a Procedural Model draws every slot of the engine's mesh (LiberaSpawnableRenderCpuModels.cpp).
            if (!renderer.model || !renderer.model->materials.empty()) return Fail(TEXT("A GPU Model Renderer takes one material."));
            const auto asset = Text(renderer.model->assetPath);
            entry.Draw.Mesh.Reset(Resolve<UStaticMesh>(asset, ELiberaPackageResourceKind::Model, true));
            if (!entry.Draw.Mesh.IsValid()) return Fail(TEXT("Missing StaticMesh binding: ") + asset);
            entry.Sprite.ProceduralMaterial = procedural;
            if (!ReadProceduralModelMaster(definition, entry.Sprite)) return false;
            break;
        }
        // An engine model drawn by engine instancing, read like a CPU model renderer's.
        if (!renderer.model || !ReadModel(*renderer.model, definition.GpuNodeIds.IsValidIndex(gpuIndex)
                ? definition.GpuNodeIds[gpuIndex] : FGuid{}, entry.Draw))
            return renderer.model ? false : Fail(TEXT("A GPU model renderer has no model."));
        CheckInstancedUsage(entry.Draw, TEXT("model")); // #285: not drawn without the instanced usage
        break;
    default: // #302: never drawn as another kind
        return Fail(FString::Printf(TEXT("Unknown GPU renderer kind %u."), static_cast<uint32>(renderer.kind)));
    }
    definition.GpuModels.Add(MoveTemp(entry));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpuTopologyMaterial(const liberafx::gpu_payload::TopologyDraw& draw,
    int32 gpuIndex, int32 topologyIndex, FDefinition& definition)
{
    if (draw.publishOnly || !draw.surface()) return true; // never drawn, or the strip pass in white
    // The strips draw as a surface with the material: a Procedural Material (#341) or an Engine Material (Core checked:
    // exactly one material, slot 0).
    auto entry = FDefinition::FGpuModel{};
    if (!ReadPlacement(draw.target, draw.bounds, definition, entry.Placement)) return false;
    entry.GpuIndex = gpuIndex;
    entry.ViewDependent = draw.viewDependent; // #285
    entry.bRibbonSurface = true;
    entry.TopologyIndex = topologyIndex;
    if (draw.material == SlotRibbonMaterial)
    {
        // The colour of the points, seen from both sides as the strip pass shows it.
        auto error = FString{};
        entry.Sprite.Material.Reset(LiberaProceduralMaterial::Resolve(liberafx::procedural_adapter::Blend::Alpha, true, error));
        if (!entry.Sprite.Material.IsValid()) return Fail(error);
        definition.GpuModels.Add(MoveTemp(entry));
        return true;
    }
    if (draw.material == "builtin:procedural-material")
    {
        if (!draw.proceduralMaterial) return Fail(TEXT("A procedural GPU ribbon needs its Procedural Material."));
        entry.bRibbonRepeat = draw.uvMode == LIBERA_RIBBON_UV_TILE || draw.uvMode == LIBERA_RIBBON_UV_TILE_WORLD;
        entry.Sprite.ProceduralMaterial = IdText(*draw.proceduralMaterial);
        auto error = FString{};
        const auto surface = LiberaProcedural::Surface(definition.Procedural, entry.Sprite.ProceduralMaterial);
        entry.Sprite.Material.Reset(LiberaProceduralMaterial::Resolve(surface.Blend, surface.bDoubleSided, error, true));
        if (!entry.Sprite.Material.IsValid()) return Fail(error);
        definition.GpuModels.Add(MoveTemp(entry));
        return true;
    }
    if (!ReadEngineMaterial(draw.materials, draw.textures, draw.inputs, false, entry.Sprite.SpriteMaterial)) return false;
    entry.Sprite.Material.Reset(entry.Sprite.SpriteMaterial.Materials[0].Get());
    entry.Sprite.bCustomMaterial = true;
    definition.GpuModels.Add(MoveTemp(entry));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadGpu(const liberafx::host::EffectPlan& plan, std::size_t scope, FDefinition& definition, FGuid container)
{
    auto shared = std::shared_ptr<const lbgpu::ScopePayload>{}; // #394: read once for all plays of the effect
    auto describeError = liberafx::draw::DescribeError{};
    const auto result = plan.gpu(scope, FeatureLevel, shared, &describeError);
    if (result != liberafx::Result::Ok)
        return Fail(TEXT("Invalid GPU payload: ") + Text(describeError.message),
            result == liberafx::Result::UnsupportedBinary ? ELiberaRuntimeResult::UnsupportedBinary : ELiberaRuntimeResult::InvalidValueType);
    const auto& payload = *shared;
    definition.bGpuParts = !payload.empty();
    if (LiberaWithoutGraphics()) return true; // #390: only this part of the effect does not run
    if (!LiberaRunsGpuPrograms(Owner.GetWorld()))
    {
        // #391: the effect plays without its GPU particles and fluids, and without the draws that show a fluid's texture.
        // What the author switched off for this renderer needs no warning.
        const auto on = [&](const auto& fluid) { return std::find(Off.begin(), Off.end(), fluid.nodeId) == Off.end(); };
        for (const auto& program : payload.programs) bGpuParticlesLeftOut |= program.drawn();
        bFluidsLeftOut |= std::any_of(payload.fluids2D.begin(), payload.fluids2D.end(), on) || std::any_of(payload.fluids3D.begin(), payload.fluids3D.end(), on);
        for (const auto& source : payload.generatedDrawBindings)
        {
            const auto id = Guid(source.nodeId);
            definition.CpuParticles.RemoveAll([&](const auto& draw) { return draw.Id == id; });
            definition.Ribbons.RemoveAll([&](const auto& draw) { return draw.Definition.nodeId == id; });
        }
        return true;
    }
    for (auto program : payload.programs) // a copy: the materials of its ribbons are chosen here
    {
        const auto id = Guid(program.nodeId);
        const auto gpuIndex = definition.Gpu.Num();
        definition.GpuNodeIds.Add(id);
        for (const auto& renderer : program.renderers)
        {
            if (renderer.proceduralMaterial)
                definition.GpuProceduralMaterials.FindOrAdd(id).Add(Text(renderer.flowId), IdText(*renderer.proceduralMaterial));
            if (!ReadGpuRenderer(renderer, program.particleLayout, gpuIndex, definition)) return false;
        }
        // #132: the strip pass draws into the scene only. Under a Render Texture target a ribbon without a material becomes a
        // surface, as one with a material does, and its material shows the colour of the points.
        for (auto& draw : program.topologyDraws)
        {
            auto targetSlot = FName{};
            if (!ReadRenderTarget(draw.target, targetSlot)) return false;
            if (!draw.publishOnly && !draw.surface() && !targetSlot.IsNone()) draw.material = SlotRibbonMaterial;
        }
        // #181: the ribbons' Material pins (in the asset's GetTopologyDraws() order).
        for (std::size_t index = 0; index < program.topologyDraws.size(); ++index)
            if (!ReadGpuTopologyMaterial(program.topologyDraws[index], gpuIndex, int32(index), definition)) return false;
        auto& strips = definition.GpuStrips.AddDefaulted_GetRef(); // #413
        for (const auto& draw : program.topologyDraws)
        {
            auto& strip = strips.AddDefaulted_GetRef();
            strip.Node = IdText(draw.nodeId);
            strip.bDrawn = !draw.publishOnly;
            if (strip.bDrawn && !ReadPlacement(draw.target, draw.bounds, definition, strip.Placement)) return false;
        }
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
            // #341: the value rows behind the points, their copy for the material and those of the trail points.
            topologyBytes += points * (52 + draw.ValueRows * 32ull) + 64 +
                // #409: with Interpolate the build writes a set of its own, and each of its points a word of where its strip starts.
                (draw.Subdivisions > 1 ? uint64(draw.BuiltCapacity(asset->GetCapacity())) * (56 + draw.ValueRows * 16ull) + 32 : 0) +
                (draw.Rule == 1 ? uint64(asset->GetCapacity()) * (draw.TrailPoints * (3ull + draw.ValueRows) * 16 + 16) : 16);
        }
        // W6-3: the cell table and its readback ring (GpuFieldReadback.OwnedBytes).
        if (asset->GetFieldSource().IsSource()) topologyBytes += (16 + uint64(asset->GetFieldSource().Slots) * 20) * 4;
        // #120: each Particle Field's grid and its readback ring (GpuParticleFieldBinding.OwnedBytes).
        for (const auto& gather : asset->GetParticleFields()) topologyBytes += uint64(gather.CellCount()) * 16 * 4;
        // #140: each published Point Set's snapshot and its readback ring.
        for (const auto& publish : asset->GetPointSetPublishes())
            topologyBytes += (uint64(publish.RegionWords) * 4 + publish.ScratchWords) * 4;
        const auto requiredBytes = uint64(asset->GetCapacity()) * (liberafx::gpu::gpuParticleBytes(asset->GetParticleLayout()) + registers * 4) + packetBytes + topologyBytes; // #225: register words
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
        if (!fluid.texture.empty())
        {
            const auto path = FString(UTF8_TO_TCHAR(fluid.texture.c_str()));
            program.Texture = TStrongObjectPtr<UTexture2D>(Resolve<UTexture2D>(path, ELiberaPackageResourceKind::Texture));
            if (!program.Texture) return Fail(TEXT("Flow Map texture not found or wrong type: ") + path);
        }
        const auto fluidBytes = uint64(program.Settings.width) * program.Settings.height * 144;
        if (fluidBytes > ULiberaGpuEffectAsset::MaximumGpuBytes - definition.GpuBytes)
            return Fail(TEXT("GPU fluid scope exceeds the 256 MiB buffer and texture budget."));
        definition.GpuBytes += fluidBytes;
        if (fluid.drawMatrix) definition.GpuDrawTransforms.Add(program.NodeId, Rows(*fluid.drawMatrix));
        definition.FluidPrograms.Add(MoveTemp(program));
    }
    for (const auto& volume : payload.fluids3D)
    {
        auto program = FFluid3DProgram{};
        program.NodeId = Guid(volume.nodeId);
        program.Settings = volume.settings;
        program.FieldSource = LiberaGpuFieldSourceFrom(volume.fieldSource);
        program.FluidField = LiberaGpuFluidFieldFrom(volume.field);
        program.SurfaceEvents = LiberaGpuFluidSurfaceEventsFrom(volume.surfaceEvents);
        // Fluid3DCompiler.OwnedBytes: seven float4 grids, the two-float4 Published buffer, the nodes,
        // the light grid of a lit fluid, and the World Field cell table with its readback ring.
        auto volumeBytes = liberafx::gpu::fluid3DCellCount(program.Settings) * 144 + liberafx::gpu::kLbFluid3DNodeVectors * 16 +
            liberafx::gpu::fluid3DLightBytes(program.Settings);
        if (program.FieldSource.IsSource()) volumeBytes += (16 + uint64(program.FieldSource.Slots) * 20) * 4;
        for (const auto& events : program.SurfaceEvents) // #399: the records of the points and each set's snapshot
            volumeBytes += uint64(events.Publish.Slots) * liberafx::gpu::kLbGpuFullParticleBytes +
                (uint64(events.Publish.RegionWords) + events.Publish.ScratchWords) * 4;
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
        // A Direct Draw / CPU Model card's Engine Material, or a CPU / Direct Metaball or Decal card's (slot 0).
        FDraw* draw = nullptr;
        auto* cpuModel = definition.CpuParticles.FindByPredicate([&](const auto& item) {
            return item.bModel && item.HasModelMaterials() && item.Id == binding.NodeId; });
        if (cpuModel) draw = &cpuModel->ModelDraw;
        auto* surface = draw ? nullptr : definition.CpuParticles.FindByPredicate([&](const auto& item) {
            return (item.bMetaball || item.bDecal) && item.Material.IsValid() && item.Id == binding.NodeId; });
        if (surface) draw = &surface->SpriteMaterial;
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
    float births[FLiberaGpuEffectValues::BirthRowCount * 4];
    if (definition.GpuEmitterTransforms.Contains(nodeId) && Owner.ReadGpuBirthSpread(container, instance, nodeId, FMath::Max(fixedStep, 0), births))
        for (auto row = 0; row < FLiberaGpuEffectValues::BirthRowCount; ++row)
            values.Births[row] = FVector4f(births[row * 4], births[row * 4 + 1], births[row * 4 + 2], births[row * 4 + 3]);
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
    const auto boundaryOnly = bGpuBoundaryOnlyStaged; // presents only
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
        // #140: every GPU Point Set source's snapshot is recorded before any system of the round steps. CPU readers get that of
        // the last step (#562).
        static auto earlier = TArray<ULiberaGpuEffectRuntime*>{}; // game thread; they keep their memory (#388)
        static auto lasts = TArray<ULiberaGpuEffectRuntime*>{};
        for (const auto& dispatch : PendingGpuDispatches)
        {
            if (boundaryOnly || round >= FMath::Max(dispatch.Steps.Num(), dispatch.bSteps ? 0 : 1)) continue;
            const auto runtime = GpuScopes.FindChecked(dispatch.Key);
            if (!runtime->WantsStep(dispatch.bSteps ? dispatch.Steps[round].Delta : dispatch.Delta)) continue; // its events wait for its next step
            (round + 1 < dispatch.Steps.Num() ? earlier : lasts).Add(runtime);
        }
        ULiberaGpuEffectRuntime::RecordPointSetSnapshots(earlier, false);
        ULiberaGpuEffectRuntime::RecordPointSetSnapshots(lasts, true);
        earlier.Reset();
        lasts.Reset();
        FBatchScope batch;
        for (const auto& dispatch : PendingGpuDispatches)
        {
            const auto runtime = GpuScopes.FindChecked(dispatch.Key);
            if (dispatch.bSteps)
            {
                // #147: one simulation per fixed step, each with its own burst and spawn rate.
                if (round >= dispatch.Steps.Num()) continue;
                const auto& step = dispatch.Steps[round];
                const auto last = round + 1 == dispatch.Steps.Num();
                runtime->SetWorldFieldData(step.WorldFields);
                if (!runtime->SetEmitterTransform(step.Emitter) || !runtime->SetEffectValues(step.Effect))
                    return Fail(runtime->LastError, ELiberaRuntimeResult::InvalidArgument);
                if (step.Burst > 0) runtime->QueueBurst(step.Burst);
                if (step.SpawnRate >= 0 && !runtime->SetDynamicSpawnRate(step.SpawnRate))
                    return Fail(runtime->LastError, ELiberaRuntimeResult::InvalidArgument);
                if (renderBlend >= 0 && last) runtime->CaptureRenderPrevious(); // #250
                if (runtime->WantsStep(step.Delta)) runtime->Tick(step.Delta, step.EmissionDelta);
                if (last) runtime->SetRenderBlend(renderBlend);
                continue;
            }
            if (round != 0) continue;
            if (dispatch.Burst > 0)
            {
                runtime->QueueBurst(dispatch.Burst);
            }
            if (!boundaryOnly && runtime->WantsStep(dispatch.Delta)) runtime->Tick(dispatch.Delta, dispatch.EmissionDelta); // in a pause the burst waits
            if (fixedStep) runtime->SetRenderBlend(renderBlend); // #250: a frame without a step mixes by the new alpha
        }
    }
    bGpuFrameStaged = false;
    bGpuBoundaryOnlyStaged = false;
    PendingGpuDispatches.Reset();
    WriteGpuModels();
    return true;
}

// GpuIndex counts the definition's particle programs; the instance's runtimes put fluids first.
ULiberaGpuEffectRuntime* LiberaSpawnableRender::GpuModelRuntime(const FInstance& instance, int32 gpuIndex)
{
    if (!instance.Definition->GpuNodeIds.IsValidIndex(gpuIndex)) return nullptr;
    const auto& id = instance.Definition->GpuNodeIds[gpuIndex];
    for (auto index = 0; index < instance.Gpu.Num(); ++index)
        if (instance.GpuRuntimeNodeIds.IsValidIndex(index) && instance.GpuRuntimeNodeIds[index] == id &&
            !instance.GpuRuntimeIsFluid[index])
            return instance.Gpu[index].Get();
    return nullptr;
}

// The surface a GPU metaball's or ribbon's compute writes.
TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> LiberaSpawnableRender::MakeGpuSurface(const FDefinition::FGpuModel& model,
    const ULiberaGpuEffectRuntime& runtime, ERHIFeatureLevel::Type featureLevel)
{
    return MakeShared<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>(featureLevel,
        uint32(model.bRibbonSurface ? runtime.GetTopologySurfaceMaxVertices(model.TopologyIndex)
            : runtime.GetMetaballMaxVertices(model.FlowId)),
        model.bRibbonSurface && !model.Sprite.ProceduralMaterial.IsEmpty() ? 4u : 1u); // #341: the master's UV1 to UV3
}

bool FLiberaSpawnableRenderState::FImpl::SpawnGpuModels(FInstance& instance)
{
    for (const auto& model : instance.Definition->GpuModels)
    {
        auto* runtime = GpuModelRuntime(instance, model.GpuIndex);
        if (!runtime || (model.bRibbonSurface ? runtime->GetTopologySurfaceMaxVertices(model.TopologyIndex) <= 0 :
                !(model.bLight ? runtime->GetLightSteps() : model.bDecal ? runtime->GetDecalSteps() : model.bMetaball ? runtime->GetMetaballSteps() : model.bSprite ? runtime->GetSpriteSteps() :
                runtime->GetModelSteps()).Contains(model.FlowId)))
            return Fail(TEXT("A GPU model, sprite, metaball or ribbon renderer lost its GPU program."));
        instance.GpuRenderTargets.Emplace();
        if (model.bLight)
        {
            if (!SpawnGpuLights(instance, instance.GpuModels.Num(), model)) return false;
            instance.GpuModels.Emplace(); // no primitive of its own
            instance.GpuModelMaterials.Emplace();
            instance.GpuSpriteMaterials.Emplace();
            instance.GpuMetaballSurfaces.Emplace();
            instance.GpuMetaballs.Emplace();
            continue;
        }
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
            auto surface = MakeGpuSurface(model, *runtime, world->Scene->GetFeatureLevel());
            if (model.bRibbonSurface && !model.Sprite.ProceduralMaterial.IsEmpty())
            {
                material->SetScalarParameterValue(TEXT("RibbonRepeat"), model.bRibbonRepeat ? 1.0f : 0.0f);
                material->SetScalarParameterValue(TEXT("RibbonValueTexels"), float(runtime->GetTopologyValueRows(model.TopologyIndex)));
            }
            auto primitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
            primitive->Placement = InstancePlacement(model.Placement, instance);
            // #144 stage 5: the surface vertices are relative to the instance origin O.
            const auto origin = FTransform(Owner.EffectOriginHost());
            if (!primitive->Create(Owner, material, origin, {}, surface))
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
            if (model.WordVectors > 0) material->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), float(model.WordZeroChannel())); // #340
            auto overrides = TArray<TObjectPtr<UMaterialInterface>>{material};
            auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            primitive->Placement = InstancePlacement(model.Placement, instance);
            primitive->bVertexOffset = LiberaInstanceParameters::MovesVertices(model.Sprite.Parameters);
            if (!primitive->CreateForCompute(Owner, model.Sprite.Mesh.Get(), overrides,
                    runtime->GetStepInstanceCount(model.FlowId),
                    model.SpriteFloats()))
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
            const auto waits = !mesh && instance.Procedural && instance.Procedural->IsEmptyModel(model.ProceduralModel);
            if (!mesh && !waits) return Fail(error.IsEmpty() ? TEXT("A GPU Model Renderer's Procedural Model has no scope.") : error);
            instance.GpuSpriteMaterials.Emplace();
            instance.GpuModels.Emplace();
            instance.GpuModelMaterials.Emplace();
            // An empty model (its Point Set has no points yet) gets its primitive in WriteGpuModels, with its first mesh.
            if (mesh && !CreateGpuProceduralModel(instance, instance.GpuModels.Num() - 1, mesh)) return false;
            continue;
        }
        if (!model.Sprite.ProceduralMaterial.IsEmpty())
        {
            // #380: the same draw with the engine's mesh.
            instance.GpuSpriteMaterials.Emplace();
            instance.GpuModels.Emplace();
            instance.GpuModelMaterials.Emplace();
            if (!CreateGpuProceduralModel(instance, instance.GpuModels.Num() - 1, model.Draw.Mesh.Get())) return false;
            continue;
        }
        instance.GpuSpriteMaterials.Emplace();
        auto materials = TArray<TStrongObjectPtr<UMaterialInterface>>{};
        if (!MakeModelMaterials(model.Draw, materials)) return false;
        auto overrides = TArray<TObjectPtr<UMaterialInterface>>{};
        for (const auto& material : materials) overrides.Add(material.Get());
        auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        primitive->Placement = InstancePlacement(model.Placement, instance);
        primitive->bVertexOffset = LiberaInstanceParameters::MovesVertices(model.Sprite.Parameters);
        primitive->bSplitMirrored = true;
        if (!primitive->CreateForCompute(Owner, model.Draw.Mesh.Get(), overrides,
                runtime->GetParticleCapacity(), LiberaInstanceParameters::ExtraFloats(model.Sprite.Parameters, 0)))
            return Fail(TEXT("Could not register a GPU model primitive."));
        instance.GpuModels.Add(MoveTemp(primitive));
        instance.GpuModelMaterials.Add(MoveTemp(materials));
    }
    return true;
}
