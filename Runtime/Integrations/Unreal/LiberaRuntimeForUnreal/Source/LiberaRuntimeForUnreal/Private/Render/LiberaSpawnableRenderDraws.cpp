// Draw definitions of a template (#139): Core describes the scope's render configuration
// (liberafx::draw::describeRender); this file turns the descriptions into engine draws and keeps the batch keys.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"

FString FLiberaSpawnableRenderState::FImpl::DrawBatchKey(const FDraw& draw) const
{
    auto key = FString{};
    key.Appendf(TEXT("%llu;"), static_cast<unsigned long long>(
        reinterpret_cast<UPTRINT>(draw.Mesh.Get())));
    for (const auto& material : draw.Materials)
    {
        key.Appendf(TEXT("%llu;"), static_cast<unsigned long long>(
            reinterpret_cast<UPTRINT>(material.Get())));
    }
    for (const auto& input : draw.Inputs)
    {
        if (!input.bMaterial)
        {
            continue;
        }
        key.Appendf(TEXT("%d:%s:%d:%d:%s:"), input.Slot, *input.Parameter.Name.ToString(),
            static_cast<int32>(input.Parameter.Association), input.Parameter.Index, *input.Kind);
        const auto value = draw.Values.FindRef(input.Id);
        for (auto lane = 0; lane < 4; ++lane)
        {
            const auto laneValue = static_cast<float>(value[lane]);
            auto bits = uint32{};
            FMemory::Memcpy(&bits, &laneValue, sizeof(bits));
            key.Appendf(TEXT("%08x"), bits);
        }
        key.AppendChar(TEXT(';'));
    }
    for (const auto& target : draw.TintTargets)
    {
        key.Appendf(TEXT("%d:%s:"), target.Key, *target.Value.ToString());
        const auto tint = draw.Values.FindRef(TEXT("tint"));
        for (auto lane = 0; lane < 4; ++lane)
        {
            const auto laneValue = static_cast<float>(tint[lane]);
            auto bits = uint32{};
            FMemory::Memcpy(&bits, &laneValue, sizeof(bits));
            key.Appendf(TEXT("%08x"), bits);
        }
        key.AppendChar(TEXT(';'));
    }
    for (const auto& texture : draw.Textures)
    {
        key.Appendf(TEXT("%d:%s:%llu;"), texture.Slot, *texture.Parameter.Name.ToString(),
            static_cast<unsigned long long>(reinterpret_cast<UPTRINT>(texture.Texture.Get())));
    }
    return key;
}

UTexture2D* FLiberaSpawnableRenderState::FImpl::MakeWhiteTexture(bool radial)
{
    if (radial && RadialGlow.IsValid()) return RadialGlow.Get();
    const auto size = radial ? 64 : 1;
    auto* texture = UTexture2D::CreateTransient(size, size, PF_B8G8R8A8);
    if (!texture || !texture->GetPlatformData() || texture->GetPlatformData()->Mips.IsEmpty())
        return nullptr;
    auto& mip = texture->GetPlatformData()->Mips[0];
    auto* pixel = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
    if (!pixel)
    {
        mip.BulkData.Unlock();
        return nullptr;
    }
    for (auto y = 0; y < size; ++y) for (auto x = 0; x < size; ++x) {
        const auto u = (x + .5) / size * 2 - 1, v = (y + .5) / size * 2 - 1;
        const auto alpha = radial ? FMath::Clamp(1 - FMath::Sqrt(u * u + v * v), 0.0, 1.0) : 1.0;
        pixel[y * size + x] = FColor(255, 255, 255, static_cast<uint8>(FMath::RoundToInt(alpha * 255)));
    }
    mip.BulkData.Unlock();
    texture->UpdateResource();
    if (radial) RadialGlow.Reset(texture);
    return texture;
}

namespace
{
// A renderer input as the engine draws read it: lanes, graph source and (when set) its material parameter.
FInput DescribedInput(const liberafx::draw::Input& input)
{
    auto out = FInput{};
    out.Id = Text(input.id);
    out.Width = static_cast<int32>(input.width);
    out.Component = static_cast<int32>(input.sourceComponent);
    for (auto lane = 0; lane < 4; ++lane) out.Defaults[lane] = input.defaults[lane];
    if (input.source) out.Source = Guid(*input.source);
    if (input.parameter)
    {
        const auto& parameter = *input.parameter;
        out.bMaterial = true;
        out.Slot = parameter.slot;
        out.Kind = parameter.vector ? TEXT("vector") : TEXT("scalar");
        out.Parameter = FMaterialParameterInfo(FName(*Text(parameter.name)),
            static_cast<EMaterialParameterAssociation>(parameter.association), parameter.index);
    }
    return out;
}

FMaterialParameterInfo DescribedTextureParameter(const liberafx::draw::Texture& texture)
{
    return FMaterialParameterInfo(FName(*Text(texture.name)), static_cast<EMaterialParameterAssociation>(texture.association),
        texture.index);
}

void ReadRowBindings(const std::vector<liberafx::draw::RowBinding>& bindings, TMap<FGuid, TArray<FGuid>>& out)
{
    for (const auto& binding : bindings)
    {
        auto& rows = out.Add(Guid(binding.nodeId));
        for (const auto& row : binding.rows) rows.Add(Guid(row));
    }
}
}

bool FLiberaSpawnableRenderState::FImpl::ReadDraws(const std::vector<std::uint8_t>& bytes, FDefinition& definition)
{
    namespace draw = liberafx::draw;
    if (bytes.empty()) return true;
    auto description = draw::RenderDescription{};
    auto describeError = draw::DescribeError{};
    if (draw::describeRender(bytes.data(), bytes.size(), description, true, &describeError) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid render configuration: ") + Text(describeError.message));
    // Procedural resources and the GPU program bindings below are not part of the draw descriptions yet.
    auto root = TSharedPtr<FJsonObject>{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text(bytes)), root) || !root)
        return Fail(TEXT("Invalid render configuration."));
    auto proceduralError = FString{};
    if (!LiberaProcedural::Prepare(root, definition.Procedural, proceduralError))
    {
        return Fail(proceduralError);
    }
    definition.GpuBytes += LiberaProcedural::Bytes(definition.Procedural);
    definition.SortGroups = TArray<int32>(description.sortGroups.data(), static_cast<int32>(description.sortGroups.size()));
    definition.RenderView = LiberaDrawPlacement::RenderView(Text(description.renderView));
    definition.RenderViewToken = LiberaRenderViews::Token(definition.RenderView);
    if (root->HasField(TEXT("gpuEmitterPositions")))
    {
        const TArray<TSharedPtr<FJsonValue>>* positions = nullptr;
        if (!root->TryGetArrayField(TEXT("gpuEmitterPositions"), positions) || positions->Num() > 16)
        {
            return Fail(TEXT("GPU emitter positions must be an array of at most 16 bindings."));
        }
        for (const auto& value : *positions)
        {
            const auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto systemText = FString{};
            auto sourceText = FString{};
            auto system = FGuid{};
            auto source = FGuid{};
            if (!object || object->Values.Num() != 2 ||
                !object->TryGetStringField(TEXT("nodeId"), systemText) ||
                !object->TryGetStringField(TEXT("sourceNodeId"), sourceText) ||
                !FGuid::Parse(systemText, system) || !system.IsValid() ||
                !FGuid::Parse(sourceText, source) || !source.IsValid() || source == system ||
                definition.GpuEmitterPositions.Contains(system))
            {
                return Fail(TEXT("GPU emitter position binding is invalid or duplicated."));
            }
            definition.GpuEmitterPositions.Add(system, source);
        }
    }
    // Draw Matrix and Emitter Matrix (four rows each) and the #128 Owner Discontinuity (six rows, EffectValues).
    ReadRowBindings(description.gpuDrawTransforms, definition.GpuDrawTransforms);
    ReadRowBindings(description.gpuEmitterTransforms, definition.GpuEmitterTransforms);
    ReadRowBindings(description.gpuDiscontinuity, definition.GpuDiscontinuity);
    const TArray<TSharedPtr<FJsonValue>>* gpuBurstTriggers = nullptr;
    if (root->TryGetArrayField(TEXT("gpuBurstTriggers"), gpuBurstTriggers))
    {
        for (const auto& value : *gpuBurstTriggers)
        {
            auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto id = FString{}, countText = FString{}, valueText = FString{};
            auto nodeId = FGuid{}, countId = FGuid{}, valueId = FGuid{};
            if (!object || !object->TryGetStringField(TEXT("nodeId"), id) ||
                !FGuid::Parse(id, nodeId) || !nodeId.IsValid() ||
                definition.GpuBurstTriggers.Contains(nodeId) ||
                !object->TryGetStringField(TEXT("countNodeId"), countText) ||
                !FGuid::Parse(countText, countId) || !countId.IsValid() ||
                !object->TryGetStringField(TEXT("valueNodeId"), valueText) ||
                !FGuid::Parse(valueText, valueId) || !valueId.IsValid())
                return Fail(TEXT("Invalid or duplicate GPU Burst trigger binding."));
            definition.GpuBurstTriggers.Add(nodeId, TPair<FGuid, FGuid>(countId, valueId));
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* gpuSpawnRates = nullptr;
    if (root->HasField(TEXT("gpuSpawnRates")) && !root->TryGetArrayField(TEXT("gpuSpawnRates"), gpuSpawnRates))
        return Fail(TEXT("GPU spawn rate bindings must be an array."));
    if (gpuSpawnRates)
    {
        if (gpuSpawnRates->Num() > 16) return Fail(TEXT("Too many GPU spawn rate bindings."));
        for (const auto& value : *gpuSpawnRates)
        {
            auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto id = FString{}, source = FString{};
            auto nodeId = FGuid{}, sourceId = FGuid{};
            auto component = double{};
            if (!object || !object->TryGetStringField(TEXT("nodeId"), id) ||
                !FGuid::Parse(id, nodeId) || !nodeId.IsValid() || definition.GpuSpawnRates.Contains(nodeId) ||
                !object->TryGetStringField(TEXT("sourceNodeId"), source) ||
                !FGuid::Parse(source, sourceId) || !sourceId.IsValid() ||
                !object->TryGetNumberField(TEXT("sourceComponent"), component) ||
                !FMath::IsFinite(component) || component < 0 || component > 3 || FMath::FloorToDouble(component) != component)
                return Fail(TEXT("Invalid GPU spawn rate binding."));
            definition.GpuSpawnRates.Add(nodeId, TPair<FGuid, int32>(sourceId, static_cast<int32>(component)));
        }
    }
    using EKind = ELiberaPackageResourceKind;
    for (auto& item : description.draws)
    {
        if (item.kind == draw::Kind::DebugText || item.kind == draw::Kind::DebugModel)
        {
            definition.DebugDraws.push_back(std::move(item));
            continue;
        }
        if (item.kind == draw::Kind::Ribbon)
        {
            // #112/#132: under a Render Texture target the ribbon's primitive draws into the slot (its placement).
            auto targetSlot = FName{};
            if (!ReadRenderTarget(item.target, targetSlot)) return false;
            auto plane = FRibbonDraw{};
            auto error = FString{};
            if (!FLiberaRibbonRenderer::Prepare(item, plane.Definition, error)) return Fail(error);
            if (!ReadPlacement(item, definition, plane.Definition.placement)) return false;
            const bool isProceduralPlane = plane.Definition.assetPath == TEXT("builtin:procedural-texture") ||
                plane.Definition.assetPath == TEXT("builtin:procedural-material");
            if (isProceduralPlane)
            {
                plane.Texture.Reset(MakeWhiteTexture());
            }
            else
            {
                plane.Texture.Reset(Resolve<UTexture>(plane.Definition.assetPath, EKind::Texture));
            }
            const auto materialIdentity = plane.Definition.hostMaterialPath.IsEmpty()
                ? FString(TEXT("builtin:ribbon"))
                : plane.Definition.hostMaterialPath;
            plane.Material.Reset(Resolve<UMaterialInterface>(materialIdentity, EKind::Material));
            if ((!plane.Texture.IsValid() && plane.Definition.assetPath != TEXT("builtin:generated-texture")) ||
                !plane.Material.IsValid() ||
                (plane.Definition.hostMaterialPath.IsEmpty() &&
                 !HasParameter(plane.Material.Get(), FMaterialParameterInfo(TEXT("Texture")), TEXT("texture"))))
            {
                return Fail(TEXT("Ribbon requires its Texture binding and a compatible Material."));
            }
            for (const auto& hostTex : plane.Definition.hostTextures)
            {
                auto* resolvedTex = Resolve<UTexture>(hostTex.Value, EKind::Texture);
                if (!resolvedTex)
                {
                    return Fail(TEXT("Missing Ribbon host material texture: ") + hostTex.Value);
                }
                plane.HostTextures.Emplace(hostTex.Key, TStrongObjectPtr<UTexture>(resolvedTex));
            }
            definition.Ribbons.Add(MoveTemp(plane));
            continue;
        }
        // CPU particle renderers. #112: the renderer's Target. Sprites with Procedural or default materials draw into
        // the slot as quads; models, metaballs and Engine Material sprites draw their primitive's meshes into it (#132).
        auto particles = FCpuParticleDraw{};
        if (!ReadRenderTarget(item.target, particles.TargetSlot, &particles.TargetBlend) ||
            !ReadPlacement(item, definition, particles.Placement))
            return false;
        const auto ok = item.kind == draw::Kind::Metaball ? ReadCpuMetaball(item, particles)
            : item.kind == draw::Kind::Model ? ReadCpuModel(item, particles)
            : ReadCpuSprite(item, particles);
        if (!ok) return false;
        definition.CpuParticles.Add(MoveTemp(particles));
    }
    return true;
}

// A model a renderer draws (a CPU Model Renderer's model after the Material pin merge, or a GPU Model Renderer's).
bool FLiberaSpawnableRenderState::FImpl::ReadModel(const liberafx::draw::Model& model, const FGuid& id, FDraw& draw)
{
    using EKind = ELiberaPackageResourceKind;
    draw.Id = id;
    draw.bBillboard = model.billboard;
    const auto asset = Text(model.assetPath);
    draw.Mesh.Reset(Resolve<UStaticMesh>(asset, EKind::Model, true));
    if (!draw.Mesh.IsValid() || draw.Mesh->GetStaticMaterials().Num() < 1 ||
        draw.Mesh->GetStaticMaterials().Num() > 256)
        return Fail(TEXT("Missing StaticMesh binding: ") + asset);
    for (const auto& slot : draw.Mesh->GetStaticMaterials()) draw.Materials.Emplace(slot.MaterialInterface.Get());
    auto slots = TSet<int32>{};
    for (const auto& material : model.materials)
    {
        const auto identity = Text(material.path);
        if (!draw.Materials.IsValidIndex(material.slot) || slots.Contains(material.slot))
            return Fail(TEXT("Invalid material slot or identity."));
        slots.Add(material.slot);
        draw.Materials[material.slot].Reset(Resolve<UMaterialInterface>(identity, EKind::Material));
        if (!draw.Materials[material.slot].IsValid()) return Fail(TEXT("Missing Material binding: ") + identity);
    }
    for (const auto& material : draw.Materials)
        if (!material.IsValid()) return Fail(TEXT("A mesh material slot is unavailable."));
    auto inputIds = TSet<FString>{};
    for (const auto& source : model.inputs)
    {
        auto input = DescribedInput(source);
        if (inputIds.Contains(input.Id)) return Fail(TEXT("Invalid render input shape."));
        inputIds.Add(input.Id);
        if (!Finite(input.Defaults)) return Fail(TEXT("Non-finite render defaults."));
        if (input.bMaterial)
        {
            if (!draw.Materials.IsValidIndex(input.Slot) ||
                !HasParameter(draw.Materials[input.Slot].Get(), input.Parameter, input.Kind))
                return Fail(TEXT("Requested material parameter is unavailable."));
        }
        else if (input.Id != TEXT("position") && input.Id != TEXT("rotation") &&
            input.Id != TEXT("scale") && input.Id != TEXT("tint") && input.Id != TEXT("frame") &&
            input.Id != TEXT("columns") && input.Id != TEXT("rows") &&
            input.Id != TEXT("fps") && input.Id != TEXT("playing"))
            return Fail(TEXT("Unsupported render input: ") + input.Id);
        if (input.Id == TEXT("tint") && (input.Source.IsValid() || input.Defaults != FVector4(1, 1, 1, 1)) &&
            !HasParameter(draw.Materials[0].Get(), FMaterialParameterInfo(TEXT("Tint")), TEXT("vector")) &&
            !HasParameter(draw.Materials[0].Get(), FMaterialParameterInfo(TEXT("Color")), TEXT("vector")))
            return Fail(TEXT("Tint requires a material exposing Tint or Color."));
        draw.Values.Add(input.Id, input.Defaults);
        draw.Inputs.Add(MoveTemp(input));
    }
    for (auto slot = 0; slot < draw.Materials.Num(); ++slot)
        for (const auto name : {TEXT("Tint"), TEXT("Color")})
            if (HasParameter(draw.Materials[slot].Get(), FMaterialParameterInfo(name), TEXT("vector")) &&
                !draw.Inputs.ContainsByPredicate([&](const auto& input)
                    { return input.bMaterial && input.Slot == slot && input.Parameter.Name == FName(name); }))
                draw.TintTargets.Emplace(slot, FName(name));
    for (const auto& source : model.textures)
    {
        auto texture = FDraw::FTexture{source.slot, DescribedTextureParameter(source), {}};
        if (!draw.Materials.IsValidIndex(texture.Slot) ||
            !HasParameter(draw.Materials[texture.Slot].Get(), texture.Parameter, TEXT("texture")))
            return Fail(TEXT("Requested material texture parameter is unavailable."));
        if (source.path.empty()) continue;
        const auto path = Text(source.path);
        texture.Texture.Reset(Resolve<UTexture>(path, EKind::Texture));
        if (!texture.Texture.IsValid()) return Fail(TEXT("Missing Texture binding: ") + path);
        draw.Textures.Add(MoveTemp(texture));
    }
    draw.bOpaqueBatchCandidate = !draw.bBillboard;
    for (const auto& material : draw.Materials)
    {
        const auto blendMode = material->GetBlendMode();
        if ((blendMode != BLEND_Opaque && blendMode != BLEND_Masked) ||
            !material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes))
        {
            draw.bOpaqueBatchCandidate = false;
            break;
        }
    }
    return true;
}

// The Engine Material of a sprite or a metaball (slot 0), its textures and its parameter inputs (defaults and, for
// metaballs, graph sources).
bool FLiberaSpawnableRenderState::FImpl::ReadEngineMaterial(const std::vector<liberafx::draw::MaterialSlot>& materials,
    const std::vector<liberafx::draw::Texture>& textures, const std::vector<liberafx::draw::Input>& inputs, bool sprite,
    FDraw& material)
{
    using EKind = ELiberaPackageResourceKind;
    const auto* what = sprite ? TEXT("sprite") : TEXT("metaball");
    if (materials.size() != 1)
        return Fail(FString::Printf(TEXT("A %s Engine Material needs exactly one material slot."), what));
    if (materials[0].slot != 0) return Fail(FString::Printf(TEXT("Invalid %s Engine Material slot."), what));
    const auto identity = Text(materials[0].path);
    auto* resolved = Resolve<UMaterialInterface>(identity, EKind::Material);
    auto additive = false;
    if (!resolved && sprite && LiberaSpriteMaterials::IsDefault(identity, additive))
    {
        auto error = FString{};
        resolved = LiberaSpriteMaterials::Default(additive, error);
        if (!resolved) return Fail(error);
    }
    if (!resolved) return Fail(FString::Printf(TEXT("Missing %s Material binding: "), what) + identity);
    if (sprite && !resolved->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes))
        return Fail(TEXT("Sprite material must support instanced static meshes: ") + identity);
    material.Materials.Reset();
    material.Materials.Emplace(resolved);
    for (const auto& source : textures)
    {
        auto texture = FDraw::FTexture{source.slot, DescribedTextureParameter(source), {}};
        if (texture.Slot != 0 || !HasParameter(resolved, texture.Parameter, TEXT("texture")))
            return Fail(FString::Printf(TEXT("Requested %s material texture parameter is unavailable."), what));
        if (source.path.empty()) continue;
        const auto path = Text(source.path);
        texture.Texture.Reset(Resolve<UTexture>(path, EKind::Texture));
        if (!texture.Texture.IsValid()) return Fail(TEXT("Missing Texture binding: ") + path);
        material.Textures.Add(MoveTemp(texture));
    }
    for (const auto& source : inputs)
    {
        auto input = DescribedInput(source);
        if (!input.bMaterial || input.Slot != 0) return Fail(FString::Printf(TEXT("Invalid %s material input."), what));
        if (!Finite(input.Defaults) || !HasParameter(resolved, input.Parameter, input.Kind))
            return Fail(FString::Printf(TEXT("Requested %s material parameter is unavailable."), what));
        material.Inputs.Add(MoveTemp(input));
    }
    return true;
}
