#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuEffectAssetDetail.h"
#include "liberafx/gpu/LbFluidField.h"

ULiberaGpuEffectAsset* ULiberaGpuEffectAsset::CreateInMemory(UObject* outer, const FString& bundleJson, FString& error)
{
    if (!IsInGameThread() || (outer && !IsValid(outer)))
    {
        error = TEXT("GPU asset creation requires a valid outer on the game thread.");
        return nullptr;
    }
    auto asset = NewObject<ULiberaGpuEffectAsset>(outer ? outer : GetTransientPackage());
    if (!asset->ImportBundle(bundleJson, error))
    {
        asset->MarkAsGarbage();
        return nullptr;
    }
    return asset;
}

// W6-3: World Field source through GPU readback (GpuProgramDelivery.FieldSource).
bool LiberaReadGpuFieldSource(const TSharedPtr<FJsonObject>& root, FLiberaGpuFieldSource& output, FString& error)
{
    output = FLiberaGpuFieldSource{};
    if (!root->HasField(TEXT("fieldSource"))) return true;
    const TSharedPtr<FJsonObject>* object = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* tags = nullptr;
    auto cell = 0.0, slots = 0.0;
    if (!root->TryGetObjectField(TEXT("fieldSource"), object) || !(*object)->TryGetArrayField(TEXT("tags"), tags) ||
        tags->IsEmpty() || tags->Num() > 64 || !(*object)->TryGetNumberField(TEXT("cell"), cell) || !FMath::IsFinite(cell) ||
        cell < 1e-3 || cell > 1e4 || !(*object)->TryGetNumberField(TEXT("slots"), slots) || slots != 1024)
    {
        error = TEXT("Invalid GPU Field source: 1 to 64 tags, a cell of 0.001 to 10000 and 1024 slots.");
        return false;
    }
    for (const auto& tag : *tags)
    {
        auto text = FString{};
        if (!tag.IsValid() || !tag->TryGetString(text) || text.IsEmpty() || text.Len() > 256)
        {
            error = TEXT("Invalid GPU Field source tag.");
            return false;
        }
        output.Tags.Add(MoveTemp(text));
    }
    output.Cell = float(cell);
    output.Slots = int32(slots);
    return true;
}

bool LiberaReadGpuFluidField(const TSharedPtr<FJsonObject>& root, uint32 width, uint32 height, uint32 depth,
    FLiberaGpuFluidField& output, FString& error)
{
    output = FLiberaGpuFluidField{};
    if (!root->HasField(TEXT("fieldGrid"))) return true;
    const TSharedPtr<FJsonObject>* object = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* tags = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* dims = nullptr;
    auto factor = 0.0;
    const auto expected = liberafx::gpu::fluidFieldFactor(width, height, depth);
    const uint32 sizes[3] = {width, height, depth};
    auto valid = root->TryGetObjectField(TEXT("fieldGrid"), object) && (*object)->Values.Num() == 3 &&
        (*object)->TryGetArrayField(TEXT("tags"), tags) && !tags->IsEmpty() && tags->Num() <= 64 &&
        (*object)->TryGetNumberField(TEXT("factor"), factor) && factor == double(expected) &&
        (*object)->TryGetArrayField(TEXT("dims"), dims) && dims->Num() == 3;
    for (auto axis = 0; valid && axis < 3; ++axis)
    {
        auto value = 0.0;
        valid = (*dims)[axis].IsValid() && (*dims)[axis]->TryGetNumber(value) && value == double((sizes[axis] + expected - 1) / expected);
        if (valid) output.Dims[axis] = int32(value);
    }
    if (!valid)
    {
        error = TEXT("Invalid Fluid Field grid: 1 to 64 tags and the fluid's coarse factor and cells.");
        output = FLiberaGpuFluidField{};
        return false;
    }
    for (const auto& tag : *tags)
    {
        auto text = FString{};
        if (!tag.IsValid() || !tag->TryGetString(text) || text.IsEmpty() || text.Len() > 256)
        {
            error = TEXT("Invalid Fluid Field tag.");
            output = FLiberaGpuFluidField{};
            return false;
        }
        output.Tags.Add(MoveTemp(text));
    }
    output.Factor = int32(factor);
    return true;
}

// W6-2: Ribbon Draws of this program's particles (GpuProgramDelivery.TopologyDraws).
static bool ReadGpuTopologyDraws(const TSharedPtr<FJsonObject>& root, int32 capacity,
    TArray<FLiberaGpuTopologyDraw>& output, FString& error)
{
    output.Reset();
    const TArray<TSharedPtr<FJsonValue>>* draws = nullptr;
    if (!root->HasField(TEXT("topologyDraws"))) return true;
    if (!root->TryGetArrayField(TEXT("topologyDraws"), draws) || draws->Num() > 8)
    {
        error = TEXT("Invalid GPU topology draws: at most 8 per program.");
        return false;
    }
    const auto number = [](const TSharedPtr<FJsonObject>& object, const TCHAR* name, double minimum, double maximum, float& value)
    {
        auto parsed = 0.0;
        if (!object->TryGetNumberField(name, parsed) || !FMath::IsFinite(parsed) || parsed < minimum || parsed > maximum) return false;
        value = float(parsed);
        return true;
    };
    const auto vector = [](const TSharedPtr<FJsonObject>& object, const TCHAR* name, int32 width, float* values)
    {
        const TArray<TSharedPtr<FJsonValue>>* items = nullptr;
        if (!object->TryGetArrayField(name, items) || items->Num() != width) return false;
        for (auto index = 0; index < width; ++index)
        {
            auto parsed = 0.0;
            if (!(*items)[index].IsValid() || !(*items)[index]->TryGetNumber(parsed) || !FMath::IsFinite(parsed) || FMath::Abs(parsed) > 3.0e38) return false;
            values[index] = float(parsed);
        }
        return true;
    };
    for (const auto& value : *draws)
    {
        const auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto draw = FLiberaGpuTopologyDraw{};
        auto id = FString{}, rule = FString{}, texture = FString{};
        auto trailPoints = 0.0, subdivisions = 0.0;
        float center[3]{}, tint[4]{}, up[3]{}, uv[4]{};
        auto uvMode = 0.0;
        if (!object || !object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, draw.NodeId) || !draw.NodeId.IsValid() ||
            !object->TryGetStringField(TEXT("rule"), rule) ||
            (rule != TEXT("chain") && rule != TEXT("trail") && rule != TEXT("radial") && rule != TEXT("spatial") &&
                rule != TEXT("shortestPath") && rule != TEXT("propagation") && rule != TEXT("sequential") && rule != TEXT("custom")) ||
            !object->TryGetNumberField(TEXT("trailPoints"), trailPoints) || !object->TryGetNumberField(TEXT("subdivisions"), subdivisions) ||
            subdivisions < 1 || subdivisions > 16 || FMath::FloorToDouble(subdivisions) != subdivisions ||
            !number(object, TEXT("maxAge"), 0, 1e6, draw.MaxAge) || !number(object, TEXT("maxSegment"), 0, 1e15, draw.MaxSegment) ||
            !number(object, TEXT("tailWidth"), 0, 1e6, draw.TailWidth) || !number(object, TEXT("tailAlpha"), 0, 1, draw.TailAlpha) ||
            !number(object, TEXT("minDistance"), 0, 1e6, draw.MinDistance) || !number(object, TEXT("width"), 0, 1e6, draw.Width) ||
            !number(object, TEXT("sizeScale"), 1e-6, 10000, draw.SizeScale) ||
            !object->TryGetNumberField(TEXT("uvMode"), uvMode) || uvMode < 0 || uvMode > 3 ||
            FMath::FloorToDouble(uvMode) != uvMode || !vector(object, TEXT("uvParams"), 4, uv) ||
            !liberafx::ribbon::validGpuUv(uint32(uvMode), uv) ||
            !vector(object, TEXT("center"), 3, center) || !vector(object, TEXT("tint"), 4, tint) || !vector(object, TEXT("up"), 3, up) ||
            !object->TryGetBoolField(TEXT("cameraFacing"), draw.bCameraFacing) || !object->TryGetBoolField(TEXT("crossRibbon"), draw.bCrossRibbon) ||
            !object->TryGetBoolField(TEXT("additive"), draw.bAdditive) ||
            !object->TryGetStringField(TEXT("texture"), texture))
        {
            error = TEXT("Invalid GPU topology draw.");
            return false;
        }
        draw.UvMode = uint32(uvMode);
        draw.Uv = FVector4f(uv[0], uv[1], uv[2], uv[3]);
        draw.Rule = rule == TEXT("trail") ? 1u : rule == TEXT("radial") ? 2u : rule == TEXT("spatial") ? 3u
            : rule == TEXT("shortestPath") ? 4u : rule == TEXT("propagation") ? 5u : rule == TEXT("sequential") ? 6u : rule == TEXT("custom") ? 7u : 0u;
        // Neighbour rules and the Filter (GpuProgramDelivery.GpuTopologyDraw); zero for the other rules.
        auto whole = [&](const TCHAR* name, double maximum, uint32& output)
        {
            auto parsed = 0.0;
            if (!object->TryGetNumberField(name, parsed) || !FMath::IsFinite(parsed) || parsed < 0 || parsed > maximum ||
                FMath::FloorToDouble(parsed) != parsed) return false;
            output = uint32(parsed);
            return true;
        };
        if (!number(object, TEXT("radius"), 0, 1e15, draw.Radius) || !whole(TEXT("maxNeighbors"), 64, draw.MaxNeighbors) ||
            !number(object, TEXT("maxDistance"), 0, 1e15, draw.MaxDistance) || !whole(TEXT("metric"), 1, draw.Metric) ||
            !whole(TEXT("falloff"), 2, draw.Falloff) || !whole(TEXT("aggregate"), 3, draw.Aggregate) ||
            !whole(TEXT("passes"), 255, draw.Passes) || !number(object, TEXT("blendWeight"), 0, 1, draw.BlendWeight) ||
            !object->TryGetBoolField(TEXT("includeSelf"), draw.bIncludeSelf) || !number(object, TEXT("filterLength"), 0, 1e15, draw.FilterLength) ||
            (draw.Neighbours() && (draw.Radius <= 0 || draw.MaxNeighbors < 1 || capacity > 8192)) ||
            ((draw.Rule == 4 || draw.Rule == 5) && draw.Passes < 1) || (draw.Custom() && capacity > 8192))
        {
            error = TEXT("Invalid GPU topology draw (neighbour rules: radius > 0, 1..64 neighbours, capacity <= 8192, passes 1..255).");
            return false;
        }
        if (draw.Custom() != object->HasField(TEXT("custom")) || (draw.Custom() && !ReadGpuTopologyCustom(object, draw, error)))
        {
            if (error.IsEmpty()) error = TEXT("Invalid GPU topology draw: a Custom Topology needs its compiled rule graph.");
            return false;
        }
        draw.TrailPoints = uint32(trailPoints);
        draw.Subdivisions = uint32(subdivisions);
        if ((draw.Rule == 1 && (trailPoints < 2 || trailPoints > 4096 || FMath::FloorToDouble(trailPoints) != trailPoints || draw.MaxAge <= 0 ||
                uint64(capacity) * uint64(draw.TrailPoints) > 2ull * 1024 * 1024)) ||
            (draw.Rule != 1 && trailPoints != 0) || capacity < 1 || capacity > 65536)
        {
            error = TEXT("GPU topology draw exceeds its limits (capacity 1..65536, trail 2..4096 points, capacity x points <= 2Mi).");
            return false;
        }
        draw.Center = FVector3f(center[0], center[1], center[2]);
        draw.Tint = FLinearColor(tint[0], tint[1], tint[2], tint[3]);
        const TArray<TSharedPtr<FJsonValue>>* rows = nullptr;
        if (object->TryGetArrayField(TEXT("drawMatrixRowNodeIds"), rows))
        {
            auto rowText = FString{};
            auto rowId = FGuid{};
            if (rows->Num() != 4)
            {
                error = TEXT("Invalid GPU topology draw: its Draw Matrix needs four rows.");
                return false;
            }
            for (const auto& row : *rows)
            {
                if (!row.IsValid() || !row->TryGetString(rowText) || !FGuid::Parse(rowText, rowId) || !rowId.IsValid())
                {
                    error = TEXT("Invalid GPU topology draw Matrix row.");
                    return false;
                }
                draw.DrawRows.Add(rowId);
            }
        }
        draw.Up = FVector3f(up[0], up[1], up[2]);
        if (object->HasField(TEXT("renderGraph")))
        {
            // #128: absent = the default graph; present = the Ribbon contract packet (validated like the sprite graphs).
            auto graphStep = FLiberaGpuFlowStep{};
            if (!ReadGpuRenderGraph(object, graphStep, error, false, false, true))
            {
                error = TEXT("Invalid GPU topology draw Render Graph: ") + error;
                return false;
            }
            draw.RenderPacket = MoveTemp(graphStep.RenderPacket);
        }
        if (texture != TEXT("builtin:white"))
        {
            if (texture.StartsWith(TEXT("builtin:")) || !FSoftObjectPath(texture).IsValid())
            {
                error = FString::Printf(TEXT("Invalid GPU topology texture '%s'."), *texture);
                return false;
            }
            draw.Texture = LoadObject<UTexture2D>(nullptr, *texture);
            if (!draw.Texture)
            {
                error = FString::Printf(TEXT("GPU topology texture not found or wrong type: %s"), *texture);
                return false;
            }
        }
        output.Add(MoveTemp(draw));
    }
    return true;
}

bool ULiberaGpuEffectAsset::ImportBundle(const FString& json, FString& error)
{
    return ImportBundleInternal(json, error);
}

bool ULiberaGpuEffectAsset::ImportBundleInternal(const FString& json, FString& error)
{
    if (!IsInGameThread() || json.Len() > MaximumBundleBytes || !BoundedJsonDepth(json))
    {
        error = TEXT("GPU bundle is too large or import is not on the game thread.");
        return false;
    }
    TSharedPtr<FJsonObject> root;
    auto reader = TJsonReaderFactory<>::Create(json);
    if (!FJsonSerializer::Deserialize(reader, root) || !root.IsValid())
    {
        error = TEXT("Invalid GPU bundle JSON.");
        return false;
    }
    if (!NoGpuTopologyDraft(root, error, true))
    {
        return false;
    }
    double version = 0;
    bool executed = true;
    FString purpose, canonical;
    const TSharedPtr<FJsonObject>* metadata = nullptr;
    const TArray<TSharedPtr<FJsonValue>> *kernelJson = nullptr, *textureJson = nullptr, *flowJson = nullptr, *resourcesJson = nullptr;
    auto delivery = root->HasField(TEXT("programSequence"));
    TArray<TSharedPtr<FJsonValue>> deliveryTextures;
    if ((!delivery && (!root->TryGetNumberField(TEXT("version"), version) || version != 1 ||
        !root->TryGetStringField(TEXT("purpose"), purpose) || purpose != TEXT("SourceExport") ||
        !root->TryGetBoolField(TEXT("runtimeExecuted"), executed) || executed)) ||
        !root->TryGetStringField(TEXT("canonicalJson"), canonical) || canonical.IsEmpty() ||
        !root->TryGetObjectField(TEXT("metadata"), metadata) ||
        !root->TryGetArrayField(delivery ? TEXT("registerKernels") : TEXT("kernels"), kernelJson) ||
        (!delivery && !root->TryGetArrayField(TEXT("textures"), textureJson)))
    {
        error = TEXT("Invalid GPU bundle envelope.");
        return false;
    }
    static const TCHAR* const metadataFields[]={
        TEXT("customFloatStride"),TEXT("hasSpawnRate"),TEXT("dynamicSpawnRate"),TEXT("customAttributes"),
        TEXT("emitterMatrix"),TEXT("emitterDeltaMatrix"),TEXT("spawnRate"),TEXT("version"),TEXT("purpose"),
        TEXT("runtimeExecuted"),TEXT("programId"),TEXT("contentHash"),
        TEXT("capacity"),TEXT("particleStride"),TEXT("kernels"),TEXT("flow"),TEXT("resources"),TEXT("constraints")};
    if (!KnownGpuFields(*metadata,metadataFields,TEXT("metadata"),error))
    {
        return false;
    }
    TSharedPtr<FJsonObject> canonicalObject;
    auto canonicalReader=TJsonReaderFactory<>::Create(canonical);
    if (!BoundedJsonDepth(canonical) || !FJsonSerializer::Deserialize(canonicalReader,canonicalObject) ||
        !canonicalObject || !NoGpuTopologyDraft(canonicalObject, error))
    {
        if (error.IsEmpty())
        {
            error=TEXT("Invalid GPU canonical program JSON.");
        }
        return false;
    }
    {
        auto sourceVersion = double{};
        if (!canonicalObject->TryGetNumberField(TEXT("version"), sourceVersion) || sourceVersion != 1)
        {
            error = TEXT("GPU source version is unsupported; re-export the source graph.");
            return false;
        }
    }
    if (delivery)
    {
        const TSharedPtr<FJsonObject>* paths = nullptr;
        if (!root->TryGetObjectField(TEXT("resourceAssetPaths"), paths))
        {
            error = TEXT("Missing frontend GPU texture bindings.");
            return false;
        }
        for (const auto& pair : (*paths)->Values)
        {
            FString path;
            if (!pair.Value->TryGetString(path)) { error = TEXT("Invalid frontend GPU texture path."); return false; }
            auto binding = MakeShared<FJsonObject>();
            binding->SetStringField(TEXT("id"), pair.Key);
            binding->SetStringField(TEXT("objectPath"), path);
            deliveryTextures.Add(MakeShared<FJsonValueObject>(binding));
        }
        if (root->HasField(TEXT("generatedResources")))
        {
            const TSharedPtr<FJsonObject>* generated = nullptr;
            if (!root->TryGetObjectField(TEXT("generatedResources"), generated) || (*generated)->Values.Num() > 64)
            {
                error = TEXT("Invalid generated GPU resource bindings.");
                return false;
            }
            for (const auto& pair : (*generated)->Values)
            {
                const auto reference = pair.Value->AsObject();
                FString producer, output;
                FGuid id;
                if (!reference || reference->Values.Num() != 2 || (*paths)->HasField(pair.Key) ||
                    !reference->TryGetStringField(TEXT("producerNodeId"), producer) || !FGuid::Parse(producer, id) || !id.IsValid() ||
                    !reference->TryGetStringField(TEXT("outputId"), output) ||
                    (output != TEXT("DyeOutput") && output != TEXT("ColorOutput") && output != TEXT("FieldOutput") &&
                        output != TEXT("VolumeOutput")))
                {
                    error = TEXT("Invalid or conflicting generated GPU resource reference.");
                    return false;
                }
                auto binding = MakeShared<FJsonObject>();
                binding->SetStringField(TEXT("id"), pair.Key);
                binding->SetStringField(TEXT("producerNodeId"), producer);
                binding->SetStringField(TEXT("outputId"), output);
                deliveryTextures.Add(MakeShared<FJsonValueObject>(binding));
            }
        }
        textureJson = &deliveryTextures;
    }
    double capacityNumber = 0, stride = 0;
    FString hash, metadataPurpose;
    bool metadataExecuted = true;
    if (!(*metadata)->TryGetNumberField(TEXT("version"), version) ||
        version != 1 ||
        !(*metadata)->TryGetNumberField(TEXT("capacity"), capacityNumber) ||
        capacityNumber < 1 || capacityNumber > double(MAX_int32) || FMath::FloorToDouble(capacityNumber) != capacityNumber ||
        !(*metadata)->TryGetNumberField(TEXT("particleStride"), stride) || stride != 80 ||
        !(*metadata)->TryGetStringField(TEXT("contentHash"), hash) || hash.Len() != 64 ||
        !(*metadata)->TryGetStringField(TEXT("purpose"), metadataPurpose) || metadataPurpose != TEXT("SourceExport") ||
        !(*metadata)->TryGetBoolField(TEXT("runtimeExecuted"), metadataExecuted) || metadataExecuted ||
        !(*metadata)->TryGetArrayField(TEXT("flow"), flowJson) ||
        !(*metadata)->TryGetArrayField(TEXT("resources"), resourcesJson) ||
        kernelJson->Num() > 64 || textureJson->Num() > int32(liberafx::gpu::kLbGpuMaxFlowResources) || flowJson->Num() > 128 ||
        resourcesJson->Num() > int32(liberafx::gpu::kLbGpuMaxFlowResources))
    {
        error = TEXT("Invalid GPU bundle metadata.");
        return false;
    }
    if (resourcesJson->Num() != textureJson->Num())
    {
        TSet<FString> declaredIds, boundIds;
        auto collectIds = [](const TArray<TSharedPtr<FJsonValue>>& values, TSet<FString>& ids)
        {
            for (const auto& value : values)
            {
                auto object = value->AsObject();
                FString id;
                if (object && object->TryGetStringField(TEXT("id"), id) && NameValid(id)) ids.Add(id);
            }
        };
        collectIds(*resourcesJson, declaredIds);
        collectIds(*textureJson, boundIds);
        for (const auto& id : declaredIds)
            if (!boundIds.Contains(id))
            {
                error = FString::Printf(TEXT("Missing Texture2D binding for GPU resource '%s'. Supply its native texture object path or explicit builtin:white in resourceAssetPaths (or textures)."), *id);
                return false;
            }
        for (const auto& id : boundIds)
            if (!declaredIds.Contains(id))
            {
                error = FString::Printf(TEXT("Extra texture binding for undeclared GPU resource '%s'. Remove it from resourceAssetPaths (or textures)."), *id);
                return false;
            }
        error = FString::Printf(TEXT("GPU texture binding count mismatch: %d resource declarations, %d bindings. Supply exactly one native Texture2D binding per resource."),
            resourcesJson->Num(), textureJson->Num());
        return false;
    }
    if (hash != LiberaGpuSha256(canonical))
    {
        error = TEXT("GPU bundle IR hash mismatch.");
        return false;
    }
    auto newSpawnRate = -1.0;
    bool hasSpawnRate = false;
    bool dynamicSpawnRate = false;
    // Metadata version 1 always carries dynamicSpawnRate, hasSpawnRate and customFloatStride.
    if (!(*metadata)->TryGetBoolField(TEXT("dynamicSpawnRate"), dynamicSpawnRate) ||
        !(*metadata)->TryGetBoolField(TEXT("hasSpawnRate"), hasSpawnRate))
    {
        error = TEXT("Invalid dynamic GPU spawn rate metadata.");
        return false;
    }
    if (hasSpawnRate && (!(*metadata)->TryGetNumberField(TEXT("spawnRate"), newSpawnRate) ||
        !FMath::IsFinite(newSpawnRate) || newSpawnRate < 0 || newSpawnRate > 1000000))
    {
        error = TEXT("Invalid authored GPU spawn rate.");
        return false;
    }
    auto newCapacity = int32(capacityNumber);
    TArray<FLiberaGpuKernelPacket> newKernels;
    TArray<FLiberaGpuTextureBinding> newTextures;
    TArray<FLiberaGpuFlowStep> newFlow;
    TMap<FString, int32> kernelIndices, textureIndices;
    TMap<FString, ELiberaGpuBillboardBlend> rendererBindings;
    TMap<FString, float> rendererSizeScales;
    TMap<FString, liberafx::ParticleSpriteAnimation> rendererSprites;
    TMap<FString, FLiberaGpuFlowStep> rendererGraphs;
    auto explicitRenderers = root->HasField(TEXT("rendererBindingsVersion")) || root->HasField(TEXT("rendererBindings"));
    if (explicitRenderers)
    {
        const TArray<TSharedPtr<FJsonValue>>* renderers = nullptr;
        double rendererVersion = 0;
        if (!root->TryGetNumberField(TEXT("rendererBindingsVersion"), rendererVersion) ||
            rendererVersion != 1 ||
            !root->TryGetArrayField(TEXT("rendererBindings"), renderers) || renderers->Num() > 128)
        {
            error = TEXT("Invalid GPU renderer bindings: rendererBindingsVersion 1 (sprites drawn with a material) is required.");
            return false;
        }
        for (const auto& value : *renderers)
        {
            auto object = value->AsObject();
            FString flowId, renderer, material;
            if (object && !NoGpuTopologyDraft(object,error))
            {
                return false;
            }
            if (!object || !object->TryGetStringField(TEXT("flowId"), flowId) || !NameValid(flowId) ||
                rendererBindings.Contains(flowId) || !object->TryGetStringField(TEXT("renderer"), renderer) ||
                !object->TryGetStringField(TEXT("material"), material) || material.Len() > 1024)
            {
                error = TEXT("Invalid or duplicate GPU renderer binding.");
                return false;
            }
            const auto model = renderer == TEXT("builtin:model");
            const auto metaball = renderer == TEXT("builtin:metaball");
            if (renderer != TEXT("builtin:sprite") && !model && !metaball)
            {
                error = TEXT("Unsupported GPU renderer. This backend supports builtin:sprite, builtin:model and builtin:metaball.");
                return false;
            }
            // Every renderer draws through its compiled Render Graph; there is no fallback.
            FLiberaGpuFlowStep graphStep;
            if (!ReadGpuRenderGraph(object, graphStep, error, model, metaball))
            {
                return false;
            }
            if (metaball)
            {
                const TSharedPtr<FJsonObject>* mb = nullptr;
                double iso = 0.5, voxel = 0.1, maxRes = 48.0;
                if (!object->TryGetObjectField(TEXT("metaball"), mb) ||
                    !(*mb)->TryGetNumberField(TEXT("isoLevel"), iso) || !FMath::IsFinite(iso) || iso <= 0 || iso > 100 ||
                    !(*mb)->TryGetNumberField(TEXT("voxelSize"), voxel) || !FMath::IsFinite(voxel) || voxel <= 0 || voxel > 100 ||
                    !(*mb)->TryGetNumberField(TEXT("maxGridResolution"), maxRes) || maxRes < 8 || maxRes > 96)
                {
                    error = TEXT("Invalid GPU metaball settings.");
                    return false;
                }
                graphStep.MetaballIsoLevel = static_cast<float>(iso);
                graphStep.MetaballVoxelSize = static_cast<float>(voxel);
                graphStep.MetaballMaxGridResolution = static_cast<int32>(maxRes);
            }
            rendererGraphs.Add(flowId, MoveTemp(graphStep));
            // A model draws with its own engine materials (read by the engine glue from "model"); a sprite
            // quad or metaball surface with its material: built-in default, procedural or engine material.
            if (!model &&
                material != TEXT("builtin:default-sprite-alpha") && material != TEXT("builtin:default-sprite-additive") &&
                material != TEXT("builtin:default-metaball") &&
                material != TEXT("builtin:procedural-material") &&
                (material != TEXT("builtin:engine-material") || !object->HasField(TEXT("materials"))))
            {
                error = FString::Printf(TEXT("Unsupported GPU renderer material '%s'."), *material);
                return false;
            }
            auto frameBlend = false;
            object->TryGetBoolField(TEXT("frameBlend"), frameBlend);
            rendererGraphs[flowId].bFrameBlend = frameBlend;
            double sizeScale = 1;
            if (object->HasField(TEXT("sizeScale")) &&
                (!object->TryGetNumberField(TEXT("sizeScale"), sizeScale) || !FMath::IsFinite(sizeScale) ||
                    sizeScale <= 0 || sizeScale > 10000 || float(sizeScale) <= 0))
            {
                error = TEXT("GPU billboard sizeScale must be finite and greater than 0, at most 10000.");
                return false;
            }
            rendererSizeScales.Add(flowId, float(sizeScale));
            auto sprite = liberafx::ParticleSpriteAnimation{};
            auto present = false;
            if (!LiberaParticleSpriteData::Read(object, present, sprite))
            {
                error = TEXT("Invalid GPU Sprite editor animation.");
                return false;
            }
            if (present && !sprite.gpuCompatible())
            {
                error = TEXT("Sprite timing exceeds GPU float precision.");
                return false;
            }
            if (present)
            {
                rendererSprites.Add(flowId, MoveTemp(sprite));
            }
            rendererBindings.Add(flowId, material == TEXT("builtin:default-sprite-additive") ?
                ELiberaGpuBillboardBlend::Additive : ELiberaGpuBillboardBlend::Alpha);
        }
    }
    for (const auto& value : *kernelJson)
    {
        auto object = value->AsObject();
        FString id, stage, encoded;
        if (!object || !object->TryGetStringField(TEXT("id"), id) || !NameValid(id) || kernelIndices.Contains(id) ||
            !object->TryGetStringField(TEXT("stage"), stage) || (stage != TEXT("Spawn") && stage != TEXT("Update")) ||
            !object->TryGetStringField(delivery ? TEXT("base64") : TEXT("packet"), encoded) || encoded.Len() > 24000)
        {
            error = TEXT("Invalid GPU kernel entry.");
            return false;
        }
        FLiberaGpuKernelPacket packet;
        packet.Id = id;
        packet.bUpdate = stage == TEXT("Update");
        if (!FBase64::Decode(encoded, packet.Bytes)) { error = TEXT("Invalid GPU packet encoding."); return false; }
        kernelIndices.Add(id, newKernels.Num());
        newKernels.Add(MoveTemp(packet));
    }
    for (const auto& value : *textureJson)
    {
        auto object = value->AsObject();
        FString id, path;
        if (!object || !object->TryGetStringField(TEXT("id"), id) || !NameValid(id) || textureIndices.Contains(id) ||
            (!object->HasField(TEXT("producerNodeId")) && !object->TryGetStringField(TEXT("objectPath"), path)) || path.Len() > 1024)
        {
            error = TEXT("Invalid GPU texture binding.");
            return false;
        }
        FLiberaGpuTextureBinding binding;
        binding.Id = id;
        if (object->HasField(TEXT("producerNodeId")))
        {
            FGuid producer;
            if (object->HasField(TEXT("objectPath")) ||
                !object->TryGetStringField(TEXT("producerNodeId"), binding.GeneratedProducerNodeId) ||
                !FGuid::Parse(binding.GeneratedProducerNodeId, producer) || !producer.IsValid() ||
                !object->TryGetStringField(TEXT("outputId"), binding.GeneratedOutputId) ||
                (binding.GeneratedOutputId != TEXT("DyeOutput") && binding.GeneratedOutputId != TEXT("ColorOutput") &&
                    binding.GeneratedOutputId != TEXT("FieldOutput") && binding.GeneratedOutputId != TEXT("VolumeOutput")))
            {
                error = TEXT("Invalid generated texture binding.");
                return false;
            }
        }
        else if (path == TEXT("builtin:white")) binding.bBuiltinWhite = true;
        else if (path == TEXT("builtin:sceneDepth")) binding.bSceneDepth = true;
        else
        {
            if (path.StartsWith(TEXT("builtin:")))
            {
                error = FString::Printf(TEXT("Unknown builtin GPU texture '%s'. Supported tokens: builtin:white, builtin:sceneDepth."), *path);
                return false;
            }
            if (!FSoftObjectPath(path).IsValid()) { error = TEXT("Invalid GPU texture object path."); return false; }
            auto texture = LoadObject<UTexture2D>(nullptr, *path);
            if (!texture) { error = FString::Printf(TEXT("GPU texture not found or wrong type: %s"), *path); return false; }
            binding.Texture = texture;
        }
        textureIndices.Add(id, newTextures.Num());
        newTextures.Add(MoveTemp(binding));
    }
    TSet<FString> resourceIds;
    TArray<FLiberaGpuTextureBinding> orderedTextures;
    TMap<FString, int32> orderedTextureIndices;
    TArray<uint8> resourceKinds;
    for (int32 resourceIndex = 0; resourceIndex < resourcesJson->Num(); ++resourceIndex)
    {
        auto object = (*resourcesJson)[resourceIndex]->AsObject();
        FString id, kind;
        double declaredRegister = -1;
        if (!object || !object->TryGetStringField(TEXT("id"), id) || resourceIds.Contains(id) ||
            !textureIndices.Contains(id) || !object->TryGetStringField(TEXT("kind"), kind) ||
            (kind != TEXT("Texture2D") && kind != TEXT("FlowMap2D") && kind != TEXT("Field2D") && kind != TEXT("SceneDepth")) ||
            !object->TryGetNumberField(TEXT("register"), declaredRegister) || declaredRegister != resourceIndex)
        {
            error = TEXT("Unsupported or mismatched GPU resource.");
            return false;
        }
        if (kind == TEXT("FlowMap2D"))
        {
            const TSharedPtr<FJsonObject>* settings = nullptr;
            FString axisU, axisV;
            double minimumU = 0, maximumU = 0, minimumV = 0, maximumV = 0;
            auto validAxis = [](const FString& axis) { return axis == TEXT("X") || axis == TEXT("Y") || axis == TEXT("Z"); };
            if (!object->TryGetObjectField(TEXT("flowMap"), settings) || !settings->IsValid() ||
                !(*settings)->TryGetStringField(TEXT("axisU"), axisU) || !validAxis(axisU) ||
                !(*settings)->TryGetStringField(TEXT("axisV"), axisV) || !validAxis(axisV) || axisU == axisV ||
                !(*settings)->TryGetNumberField(TEXT("worldMinimumU"), minimumU) ||
                !(*settings)->TryGetNumberField(TEXT("worldMaximumU"), maximumU) ||
                !(*settings)->TryGetNumberField(TEXT("worldMinimumV"), minimumV) ||
                !(*settings)->TryGetNumberField(TEXT("worldMaximumV"), maximumV) ||
                !FMath::IsFinite(minimumU) || !FMath::IsFinite(maximumU) ||
                !FMath::IsFinite(minimumV) || !FMath::IsFinite(maximumV) ||
                !(float(minimumU) < float(maximumU)) || !(float(minimumV) < float(maximumV)))
            {
                error = TEXT("Invalid FlowMap2D metadata or world mapping bounds.");
                return false;
            }
        }
        else if (object->HasField(TEXT("flowMap")))
        {
            error = TEXT("Texture2D resources cannot contain FlowMap2D metadata.");
            return false;
        }
        if ((kind == TEXT("Field2D")) != object->HasField(TEXT("field")))
        {
            error = TEXT("Only Field2D resources carry a field contract.");
            return false;
        }
        resourceIds.Add(id);
        auto binding = MoveTemp(newTextures[textureIndices[id]]);
        if ((kind == TEXT("SceneDepth")) != binding.bSceneDepth)
        {
            error = TEXT("Only a SceneDepth resource binds builtin:sceneDepth.");
            return false;
        }
        binding.bFlowMap = kind == TEXT("FlowMap2D");
        if (binding.bFlowMap)
        {
            const TSharedPtr<FJsonObject>* sampling = nullptr;
            object->TryGetObjectField(TEXT("flowMap"), sampling);
            FString encoding, coordinates;
            if ((*sampling)->HasField(TEXT("encoding")) && !(*sampling)->TryGetStringField(TEXT("encoding"), encoding))
            {
                error = TEXT("Invalid field sampling encoding."); return false;
            }
            // Generated fluid data is read through Field2D slots; Flow Maps are static signed-normalized textures.
            if (!encoding.IsEmpty() && encoding != TEXT("SignedNormalized")) { error = TEXT("Unknown flow map encoding."); return false; }
            if ((*sampling)->HasField(TEXT("coordinates")) && !(*sampling)->TryGetStringField(TEXT("coordinates"), coordinates))
            {
                error = TEXT("Invalid field coordinate mode."); return false;
            }
            if (!coordinates.IsEmpty() && coordinates != TEXT("WorldBounds"))
            {
                error = TEXT("Unknown flow map coordinate mode."); return false;
            }
        }
        if (kind == TEXT("Field2D") && !ReadFieldSlot(object, binding, error)) return false;
        if (binding.bField ? !binding.IsGenerated() || binding.GeneratedOutputId != (binding.bFieldVolume ? TEXT("VolumeOutput") : TEXT("FieldOutput")) :
            binding.IsGenerated() && (binding.bFlowMap ||
                (binding.GeneratedOutputId != TEXT("DyeOutput") && binding.GeneratedOutputId != TEXT("ColorOutput") && binding.GeneratedOutputId != TEXT("FieldOutput"))))
        {
            error = TEXT("Generated output and declared sampling format disagree."); return false;
        }
        if (binding.bGeneratedPlaneCoordinates && !binding.IsGenerated()) { error = TEXT("Generated-plane coordinates need a producer."); return false; }
        orderedTextureIndices.Add(id, orderedTextures.Num());
        orderedTextures.Add(MoveTemp(binding));
        resourceKinds.Add(kind == TEXT("Field2D") ? LiberaGpuFieldSlot : kind == TEXT("FlowMap2D") ? LiberaGpuFlowMapSlot :
            kind == TEXT("SceneDepth") ? LiberaGpuSceneDepthSlot : LiberaGpuTextureSlot);
    }
    newTextures = MoveTemp(orderedTextures);
    textureIndices = MoveTemp(orderedTextureIndices);
    for (const auto& packet : newKernels)
    {
        if (!ValidatePacket(packet, newCapacity, resourceKinds, error)) return false;
        auto customStride = double{};
        if (!(*metadata)->TryGetNumberField(TEXT("customFloatStride"), customStride) ||
            !FMath::IsFinite(customStride) || customStride < 0 || customStride > MAX_uint32 || customStride != FMath::FloorToDouble(customStride) ||
            Word(packet.Bytes, 52) != customStride) { error = TEXT("GPU custom metadata and packet layout disagree."); return false; }
        for (auto offset = 64; offset < packet.Bytes.Num(); offset += 64)
        {
            if (Word(packet.Bytes, offset) != 41) continue;
            const auto& texture = newTextures[Word(packet.Bytes, offset + 24)];
            if (Word(packet.Bytes, offset + 48) != texture.FlowEncoding ||
                (Word(packet.Bytes, offset + 20) == 5 && (Word(packet.Bytes, offset + 28) & 0x100u) != 0))
            {
                error = TEXT("Field sampling packet disagrees with resource metadata."); return false;
            }
        }
    }
    if (!ValidateFieldPackets(newKernels, newTextures, error)) return false;
    if (!LiberaGpuBufferBudget(newKernels, newCapacity, error)) return false;
    auto seenSpawn = false;
    auto seenUpdate = false;
    auto seenRender = false;
    TSet<FString> usedRenderers;
    for (const auto& value : *flowJson)
    {
        auto object = value->AsObject();
        FString kind, id;
        FLiberaGpuFlowStep step;
        if (!object || !object->TryGetStringField(TEXT("kind"), kind)) { error = TEXT("Invalid GPU flow."); return false; }
        static const TCHAR* const flowFields[]={TEXT("id"),TEXT("kind"),TEXT("kernelId"),TEXT("resourceId")};
        if (!KnownGpuFields(object,flowFields,TEXT("flow"),error))
        {
            return false;
        }
        step.Kind = kind;
        object->TryGetStringField(TEXT("id"), step.Id);
        if (kind == TEXT("Spawn") || kind == TEXT("Update"))
        {
            auto update = kind == TEXT("Update");
            if ((update ? seenUpdate : seenSpawn) || seenRender || (!update && seenUpdate) ||
                !object->TryGetStringField(TEXT("kernelId"), id) || !kernelIndices.Contains(id))
            { error = TEXT("Invalid GPU dispatch flow."); return false; }
            step.Index = kernelIndices[id];
            if (newKernels[step.Index].bUpdate != update) { error = TEXT("Kernel stage mismatch."); return false; }
            if (update) seenUpdate = true; else seenSpawn = true;
        }
        else if (kind == TEXT("RenderSprite"))
        {
            // A render step has no texture: its textures come only through its materials (sprite-materials.md).
            if (object->HasField(TEXT("resourceId")) && !object->TryGetField(TEXT("resourceId"))->IsNull())
            { error = TEXT("A GPU render step must not reference a texture."); return false; }
            step.Index = INDEX_NONE;
            {
                auto blend = rendererBindings.Find(step.Id);
                if (!blend || usedRenderers.Contains(step.Id))
                {
                    error = TEXT("Every RenderSprite flow requires exactly one matching rendererBindings entry with a Render Graph.");
                    return false;
                }
                const auto& graphStep = rendererGraphs[step.Id];
                step.RenderPacket = graphStep.RenderPacket;
                step.RenderStride = graphStep.RenderStride;
                step.RenderPositionSlot = graphStep.RenderPositionSlot;
                step.RenderRightSlot = graphStep.RenderRightSlot;
                step.RenderUpSlot = graphStep.RenderUpSlot;
                step.RenderSizeSlot = graphStep.RenderSizeSlot;
                step.RenderColorSlot = graphStep.RenderColorSlot;
                step.bModel = graphStep.bModel;
                step.bMetaball = graphStep.bMetaball;
                step.MetaballIsoLevel = graphStep.MetaballIsoLevel;
                step.MetaballVoxelSize = graphStep.MetaballVoxelSize;
                step.MetaballMaxGridResolution = graphStep.MetaballMaxGridResolution;
                step.RenderZAxisSlot = graphStep.RenderZAxisSlot;
                step.RenderScaleSlot = graphStep.RenderScaleSlot;
                step.BillboardBlend = *blend;
                step.SizeScale = rendererSizeScales[step.Id];
                step.bFrameBlend = graphStep.bFrameBlend;
                if (const auto *sprite = rendererSprites.Find(step.Id))
                {
                    step.bSpriteAnimation = true;
                    step.SpritePartCount = static_cast<int32>(sprite->partCount());
                    step.SpriteValues.Reserve(static_cast<int32>(sprite->values().size()));
                    for (const auto component : sprite->values())
                    {
                        step.SpriteValues.Add(static_cast<float>(component));
                    }
                }
                usedRenderers.Add(step.Id);
            }
            seenRender = true;
        }
        else { error = TEXT("Unsupported GPU flow step."); return false; }
        newFlow.Add(MoveTemp(step));
    }
    if (usedRenderers.Num() != rendererBindings.Num())
    {
        error = TEXT("GPU renderer binding targets an unknown or non-sprite flow.");
        return false;
    }
    TArray<FLiberaGpuTopologyDraw> newTopologyDraws;
    if (!ReadGpuTopologyDraws(root, newCapacity, newTopologyDraws, error)) return false;
    FLiberaGpuFieldSource newFieldSource;
    if (!LiberaReadGpuFieldSource(root, newFieldSource, error)) return false;
    FLiberaGpuConstraints newConstraints;
    TArray<FLiberaGpuParticleFieldGather> newParticleFields;
    {
        auto constraintStride = double{};
        (*metadata)->TryGetNumberField(TEXT("customFloatStride"), constraintStride);
        const auto floatStride = FMath::IsFinite(constraintStride) && constraintStride > 0 && constraintStride < MAX_uint32 ? uint32(constraintStride) : 0u;
        if (!LiberaReadGpuConstraints(*metadata, floatStride, newConstraints, error)) return false;
        if (!LiberaReadGpuParticleFields(root, floatStride, newParticleFields, error)) return false;
    }
    Capacity = newCapacity;
    TopologyDraws = MoveTemp(newTopologyDraws);
    FieldSource = MoveTemp(newFieldSource);
    ParticleFields = MoveTemp(newParticleFields);
    Constraints = newConstraints;
    AuthoredSpawnRate = static_cast<float>(newSpawnRate);
    bDynamicSpawnRate = dynamicSpawnRate;
    CanonicalJson = MoveTemp(canonical);
    ContentHash = MoveTemp(hash);
    Kernels = MoveTemp(newKernels);
    Textures = MoveTemp(newTextures);
    Flow = MoveTemp(newFlow);
    error.Reset();
    return true;
}
