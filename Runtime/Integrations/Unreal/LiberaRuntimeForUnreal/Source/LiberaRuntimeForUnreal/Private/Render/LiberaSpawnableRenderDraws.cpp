// Draw definitions of a template: draws, sprite animation and batch keys.
#include "LiberaSpawnableRenderStateImpl.h"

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

bool FLiberaSpawnableRenderState::FImpl::ReadParameter(const TSharedPtr<FJsonObject>& object, FMaterialParameterInfo& info, int32& slot)
{
    auto name = FString{};
    auto association = int32{2}, index = int32{-1};
    if (!object->TryGetStringField(TEXT("name"), name) || name.IsEmpty() ||
        !Integer(object, TEXT("slot"), slot) || slot < 0 ||
        !Integer(object, TEXT("association"), association) || association < 0 || association > 2 ||
        !Integer(object, TEXT("index"), index) || index < -1) return Fail(TEXT("Invalid material parameter identity."));
    info = FMaterialParameterInfo(FName(*name), static_cast<EMaterialParameterAssociation>(association), index);
    return true;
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

bool FLiberaSpawnableRenderState::FImpl::ReadDraws(const std::vector<std::uint8_t>& bytes, FDefinition& definition)
{
    if (bytes.empty()) return true;
    auto root = TSharedPtr<FJsonObject>{};
    auto reader = TJsonReaderFactory<>::Create(Text(bytes));
    auto type = FString{};
    const TArray<TSharedPtr<FJsonValue>>* nodes = nullptr;
    if (!FJsonSerializer::Deserialize(reader, root) || !root ||
        !root->TryGetStringField(TEXT("type"), type) || type != TEXT("render_config") ||
        !root->TryGetArrayField(TEXT("nodes"), nodes) || nodes->Num() > 128)
        return Fail(TEXT("Invalid render configuration."));
    auto proceduralError = FString{};
    if (!LiberaProcedural::Prepare(root, definition.Procedural, proceduralError))
    {
        return Fail(proceduralError);
    }
    definition.GpuBytes += LiberaProcedural::Bytes(definition.Procedural);
    definition.SortGroups = LiberaDrawPlacement::ReadSortGroups(root);
    definition.RenderView = LiberaDrawPlacement::ReadRenderView(root);
    definition.RenderViewToken = LiberaRenderViews::Token(definition.RenderView);
    const TArray<TSharedPtr<FJsonValue>>* cpuParticles = nullptr;
    if (root->HasField(TEXT("cpuParticles")) &&
        !root->TryGetArrayField(TEXT("cpuParticles"), cpuParticles))
    {
        return Fail(TEXT("CPU particle renderer metadata must be an array."));
    }
    if (cpuParticles && cpuParticles->Num() > 128)
    {
        return Fail(TEXT("CPU particle renderer count exceeds 128."));
    }
    auto cpuVersion = double{};
    if ((root->HasField(TEXT("cpuParticleVersion")) || (cpuParticles && !cpuParticles->IsEmpty())) &&
        (!root->TryGetNumberField(TEXT("cpuParticleVersion"), cpuVersion) ||
         // Sprites are quads drawn with a material; only version 1 is read (docs/design/format-versions.md).
         cpuVersion != 1))
    {
        return Fail(TEXT("Unsupported CPU particle scene metadata version."));
    }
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
    // 0 Draw Matrix, 1 Emitter Matrix (four rows each), 2 #128 Owner Discontinuity (six rows, EffectValues).
    for (const auto binding : {0, 1, 2})
    {
    const auto emitterBinding = binding == 1;
    const auto rowCount = binding == 2 ? FLiberaGpuEffectValues::RowCount : 4;
    auto& transformMap = binding == 2 ? definition.GpuDiscontinuity
        : emitterBinding ? definition.GpuEmitterTransforms : definition.GpuDrawTransforms;
    const TArray<TSharedPtr<FJsonValue>>* gpuDrawTransforms = nullptr;
    const auto field = binding == 2 ? TEXT("gpuDiscontinuity")
        : emitterBinding ? TEXT("gpuEmitterTransforms") : TEXT("gpuDrawTransforms");
    if (root->HasField(field))
    {
        if (!root->TryGetArrayField(field, gpuDrawTransforms))
        {
            return Fail(TEXT("GPU Matrix bindings must be an array."));
        }
        if (gpuDrawTransforms->Num() > 16)
            return Fail(TEXT("Render configuration exceeds the 16 GPU draw Matrix binding limit."));
        for (const auto& value : *gpuDrawTransforms)
        {
            auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto id = FString{};
            auto nodeId = FGuid{};
            const TArray<TSharedPtr<FJsonValue>>* rowIds = nullptr;
            if (!object || !object->TryGetStringField(TEXT("nodeId"), id) ||
                !FGuid::Parse(id, nodeId) || !nodeId.IsValid() ||
                transformMap.Contains(nodeId) ||
                !object->TryGetArrayField(TEXT("rowNodeIds"), rowIds) || rowIds->Num() != rowCount)
                return Fail(binding == 2 ? TEXT("Invalid or duplicate GPU Owner Discontinuity binding.")
                    : TEXT("Invalid or duplicate GPU draw Matrix binding."));
            auto rows = TArray<FGuid>{};
            rows.Reserve(rowCount);
            for (const auto& rowValue : *rowIds)
            {
                auto rowIdText = FString{};
                auto rowId = FGuid{};
                if (!rowValue.IsValid() || !rowValue->TryGetString(rowIdText) ||
                    !FGuid::Parse(rowIdText, rowId) || !rowId.IsValid())
                    return Fail(TEXT("GPU draw Matrix contains an invalid FloatX4 row identity."));
                rows.Add(rowId);
            }
            transformMap.Add(nodeId, MoveTemp(rows));
        }
    }
    }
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
    auto ids = TSet<FGuid>{};
    using EKind = ELiberaPackageResourceKind;
    // A CPU Model Renderer carries an ordinary model draw: read it with the draws, then hand it over.
    auto allNodes = *nodes;
    auto modelIds = TArray<FGuid>{};
    for (const auto& value : cpuParticles ? *cpuParticles : TArray<TSharedPtr<FJsonValue>>{})
    {
        const auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto kind = FString{}, id = FString{};
        const TSharedPtr<FJsonObject>* model = nullptr;
        auto modelId = FGuid{};
        if (!object || !object->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("model")) continue;
        if (object->HasField(TEXT("proceduralModel")))
        {
            // Drawn by the procedural scope: no engine model draw to read.
            modelIds.Add(FGuid{});
            continue;
        }
        if (!object->TryGetObjectField(TEXT("model"), model) ||
            !(*model)->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("model") ||
            !(*model)->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, modelId) || !modelId.IsValid())
            return Fail(TEXT("CPU model renderer has no valid model draw."));
        allNodes.Add(MakeShared<FJsonValueObject>(*model));
        modelIds.Add(modelId);
    }
    for (const auto& item : allNodes)
    {
        auto object = item.IsValid() && item->Type == EJson::Object ? item->AsObject() : nullptr;
        auto draw = FDraw{};
        auto id = FString{}, kind = FString{}, asset = FString{};
        if (object && object->TryGetStringField(TEXT("kind"), kind) && kind == TEXT("proceduralModel"))
        {
            continue;
        }
        if (object && object->TryGetStringField(TEXT("kind"), kind) &&
            kind == TEXT("ribbon"))
        {
            // #112/#132: under a Render Texture target the ribbon's primitive draws into the slot (its placement).
            auto targetSlot = FName{};
            if (!ReadRenderTarget(object, targetSlot)) return false;
            auto plane = FRibbonDraw{};
            auto error = FString{};
            if (!FLiberaRibbonRenderer::Prepare(object, plane.Definition, error) ||
                ids.Contains(plane.Definition.nodeId))
            {
                return Fail(error.IsEmpty() ? TEXT("Duplicate Ribbon identity.") : error);
            }
            if (!ReadPlacement(object, definition, plane.Definition.placement)) return false;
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
            ids.Add(plane.Definition.nodeId);
            definition.Ribbons.Add(MoveTemp(plane));
            continue;
        }
        if (object && object->TryGetStringField(TEXT("kind"), kind) &&
            (kind == TEXT("debugText") || kind == TEXT("debugModel")))
        {
            if (!object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, draw.Id) ||
                !draw.Id.IsValid() || ids.Contains(draw.Id)) return Fail(TEXT("Invalid Debug renderer identity."));
            ids.Add(draw.Id);
            definition.DebugConfiguration = root;
            ++definition.DebugCount;
            continue;
        }
        if (!ReadDrawNode(object, draw, ids) || !ReadPlacement(object, definition, draw.Placement)) return false;
        definition.Draws.Add(MoveTemp(draw));
    }
    auto modelDraws = TArray<FDraw>{};
    for (const auto& modelId : modelIds)
    {
        if (!modelId.IsValid())
        {
            modelDraws.AddDefaulted();
            continue;
        }
        const auto found = definition.Draws.IndexOfByPredicate([&](const auto& draw) { return draw.Id == modelId; });
        if (found == INDEX_NONE) return Fail(TEXT("CPU model renderer has no model draw."));
        modelDraws.Add(MoveTemp(definition.Draws[found]));
        definition.Draws.RemoveAt(found);
    }
    if (cpuParticles)
    {
        auto nextModel = 0;
        for (const auto& value : *cpuParticles)
        {
            auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto draw = FCpuParticleDraw{};
            auto particleKind = FString{};
            // #112: the renderer's Target. Sprites with Procedural or default materials draw into the slot as quads;
            // models, metaballs and Engine Material sprites draw their primitive's meshes into it (#132, placement).
            if (!ReadRenderTarget(object, draw.TargetSlot, &draw.TargetBlend) || !ReadPlacement(object, definition, draw.Placement))
                return false;
            if (object && object->TryGetStringField(TEXT("kind"), particleKind) && particleKind == TEXT("metaball"))
            {
                if (!ReadCpuMetaball(object, draw)) return false;
                definition.CpuParticles.Add(MoveTemp(draw));
                continue;
            }
            if (object && object->TryGetStringField(TEXT("kind"), particleKind) && particleKind == TEXT("model"))
            {
                draw.ModelDraw = MoveTemp(modelDraws[nextModel++]);
                if (!ReadCpuModel(object, draw)) return false;
                definition.CpuParticles.Add(MoveTemp(draw));
                continue;
            }
            if (!ReadCpuSprite(object, draw)) return false;
            definition.CpuParticles.Add(MoveTemp(draw));
        }
    }
    return true;
}

// One model draw node of a render configuration (also the model a particle model renderer carries).
bool FLiberaSpawnableRenderState::FImpl::ReadDrawNode(const TSharedPtr<FJsonObject>& object, FDraw& draw, TSet<FGuid>& ids)
{
    using EKind = ELiberaPackageResourceKind;
    auto id = FString{}, kind = FString{}, asset = FString{};
    if (!object || !object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, draw.Id) ||
        !draw.Id.IsValid() || ids.Contains(draw.Id) ||
        !object->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("model") ||
        !object->TryGetStringField(TEXT("assetPath"), asset))
        return Fail(TEXT("Invalid or duplicate render node."));
    ids.Add(draw.Id);
    object->TryGetBoolField(TEXT("billboard"), draw.bBillboard);
    draw.Mesh.Reset(Resolve<UStaticMesh>(asset, EKind::Model, true));
    if (!draw.Mesh.IsValid() || draw.Mesh->GetStaticMaterials().Num() < 1 ||
        draw.Mesh->GetStaticMaterials().Num() > 256)
        return Fail(TEXT("Missing StaticMesh binding: ") + asset);
    for (const auto& slot : draw.Mesh->GetStaticMaterials()) draw.Materials.Emplace(slot.MaterialInterface.Get());
    const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
    if (!object->TryGetArrayField(TEXT("materials"), materials) || materials->Num() > 256)
        return Fail(TEXT("Invalid material overrides."));
    auto slots = TSet<int32>{};
    for (const auto& value : *materials)
    {
        auto material = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto slot = int32{};
        auto identity = FString{};
        if (!material || !Integer(material, TEXT("slot"), slot) || !draw.Materials.IsValidIndex(slot) ||
            slots.Contains(slot) || !material->TryGetStringField(TEXT("path"), identity))
            return Fail(TEXT("Invalid material slot or identity."));
        slots.Add(slot);
        draw.Materials[slot].Reset(Resolve<UMaterialInterface>(identity, EKind::Material));
        if (!draw.Materials[slot].IsValid()) return Fail(TEXT("Missing Material binding: ") + identity);
    }
    for (const auto& material : draw.Materials)
        if (!material.IsValid()) return Fail(TEXT("A mesh material slot is unavailable."));
    const TArray<TSharedPtr<FJsonValue>>* inputs = nullptr;
    if (!object->TryGetArrayField(TEXT("inputs"), inputs) || inputs->Num() > 256)
        return Fail(TEXT("Invalid render inputs."));
    auto inputIds = TSet<FString>{};
    for (const auto& value : *inputs)
    {
        auto inputObject = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto input = FInput{};
        const TArray<TSharedPtr<FJsonValue>>* defaults = nullptr;
        if (!inputObject || !inputObject->TryGetStringField(TEXT("id"), input.Id) ||
            inputIds.Contains(input.Id) || !Integer(inputObject, TEXT("width"), input.Width) ||
            input.Width < 1 || input.Width > 4 || !Integer(inputObject, TEXT("sourceComponent"), input.Component) ||
            input.Component < 0 || input.Component > 4 - input.Width ||
            !inputObject->TryGetArrayField(TEXT("defaults"), defaults) || defaults->Num() != input.Width)
            return Fail(TEXT("Invalid render input shape."));
        inputIds.Add(input.Id);
        for (auto lane = 0; lane < input.Width; ++lane)
            if (!(*defaults)[lane].IsValid() || !(*defaults)[lane]->TryGetNumber(input.Defaults[lane]))
                return Fail(TEXT("Render defaults must be numeric."));
        if (!Finite(input.Defaults)) return Fail(TEXT("Non-finite render defaults."));
        auto source = FString{};
        if (inputObject->TryGetStringField(TEXT("sourceNodeId"), source) &&
            (!FGuid::Parse(source, input.Source) || !input.Source.IsValid()))
            return Fail(TEXT("Invalid render source identity."));
        const TSharedPtr<FJsonObject>* parameter = nullptr;
        if (inputObject->TryGetObjectField(TEXT("materialParameter"), parameter))
        {
            input.bMaterial = true;
            if (!ReadParameter(*parameter, input.Parameter, input.Slot) ||
                !(*parameter)->TryGetStringField(TEXT("kind"), input.Kind) ||
                (input.Kind != TEXT("scalar") && input.Kind != TEXT("vector")) ||
                !draw.Materials.IsValidIndex(input.Slot) ||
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
    const TArray<TSharedPtr<FJsonValue>>* textures = nullptr;
    if (!object->TryGetArrayField(TEXT("textures"), textures) || textures->Num() > 256)
        return Fail(TEXT("Invalid texture overrides."));
    for (const auto& value : *textures)
    {
        auto textureObject = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto texture = FDraw::FTexture{};
        auto path = FString{};
        if (!textureObject || !ReadParameter(textureObject, texture.Parameter, texture.Slot) ||
            !textureObject->TryGetStringField(TEXT("path"), path) || !draw.Materials.IsValidIndex(texture.Slot) ||
            !HasParameter(draw.Materials[texture.Slot].Get(), texture.Parameter, TEXT("texture")))
            return Fail(TEXT("Requested material texture parameter is unavailable."));
        if (path.IsEmpty())
        {
            continue;
        }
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
