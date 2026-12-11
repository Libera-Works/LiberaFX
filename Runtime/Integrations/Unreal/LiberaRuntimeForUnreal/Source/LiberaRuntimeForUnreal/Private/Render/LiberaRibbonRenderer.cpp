#include "LiberaRibbonRenderer.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaSpawnableComponent.h"
#include "Components/SceneComponent.h"
#include "liberafx/LbCpuParticles.h"
#include "Transport/LiberaQualityContext.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Base64.h"

namespace liberafx_unreal_ribbon {
using namespace liberafx::ribbon_adapter;

auto number(const TSharedPtr<FJsonValue>& value, double& output) -> bool
{
    return value.IsValid() && value->Type == EJson::Number && value->TryGetNumber(output) && finiteFloat(output);
}

auto integer(const TSharedPtr<FJsonObject>& object, const TCHAR* name, int32& output) -> bool
{
    auto value = 0.0;
    if (!object->HasTypedField(name, EJson::Number) || !object->TryGetNumberField(name, value) || !FMath::IsFinite(value) ||
        value < 0 || value > 4096 || FMath::FloorToDouble(value) != value)
    {
        return false;
    }
    output = static_cast<int32>(value);
    return true;
}

auto vector(const TSharedPtr<FJsonObject>& object, const TCHAR* name, int32 width, double* output) -> bool
{
    const TArray<TSharedPtr<FJsonValue>>* values = nullptr;
    if (!object->TryGetArrayField(name, values) || values->Num() != width)
    {
        return false;
    }
    for (auto index = 0; index < width; ++index)
    {
        if (!number((*values)[index], output[index]))
        {
            return false;
        }
    }
    return true;
}

auto guid(const FString& text, Id& output) -> bool
{
    auto value = FGuid{};
    if (!FGuid::ParseExact(text, EGuidFormats::DigitsWithHyphens, value) || !value.IsValid())
    {
        return false;
    }
    const auto words = std::array<uint32, 4>{value.A, value.B, value.C, value.D};
    for (auto index = 0u; index < 16; ++index)
    {
        output[index] = static_cast<uint8>(words[index / 4] >> (24 - (index % 4) * 8));
    }
    return true;
}

auto parse(const TSharedPtr<FJsonObject>& node, FLiberaRibbonDefinition& output) -> bool
{
    auto kind = FString{}, nodeId = FString{};
    if (!node.IsValid() || !node->HasTypedField(TEXT("kind"), EJson::String) ||
        !node->HasTypedField(TEXT("nodeId"), EJson::String) ||
        !node->HasTypedField(TEXT("assetPath"), EJson::String) ||
        !node->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("ribbon") ||
        !node->TryGetStringField(TEXT("nodeId"), nodeId) || !FGuid::Parse(nodeId, output.nodeId) ||
        !output.nodeId.IsValid() || !node->TryGetStringField(TEXT("assetPath"), output.assetPath) ||
        output.assetPath.TrimStartAndEnd().IsEmpty())
    {
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* textures = nullptr;
    auto billboard = false;
    if (!node->TryGetArrayField(TEXT("materials"), materials) || materials->Num() > 1 ||
        !node->TryGetArrayField(TEXT("textures"), textures) ||
        !node->HasTypedField(TEXT("billboard"), EJson::Boolean) ||
        !node->TryGetBoolField(TEXT("billboard"), billboard) || billboard)
    {
        return false;
    }
    if (materials->Num() == 1)
    {
        const auto matObj = (*materials)[0].IsValid() && (*materials)[0]->Type == EJson::Object
            ? (*materials)[0]->AsObject() : nullptr;
        auto slot = 0;
        if (!matObj || !integer(matObj, TEXT("slot"), slot) || slot != 0 ||
            !matObj->HasTypedField(TEXT("path"), EJson::String) ||
            !matObj->TryGetStringField(TEXT("path"), output.hostMaterialPath) ||
            output.hostMaterialPath.TrimStartAndEnd().IsEmpty())
        {
            return false;
        }
    }
    for (const auto& texValue : *textures)
    {
        const auto texObj = texValue.IsValid() && texValue->Type == EJson::Object ? texValue->AsObject() : nullptr;
        auto slot = 0;
        auto texName = FString{}, texPath = FString{};
        if (!texObj || !integer(texObj, TEXT("slot"), slot) || slot != 0 ||
            !texObj->TryGetStringField(TEXT("name"), texName) || texName.TrimStartAndEnd().IsEmpty() ||
            !texObj->TryGetStringField(TEXT("path"), texPath))
        {
            return false;
        }
        if (!texPath.IsEmpty())
        {
            output.hostTextures.Emplace(FName(*texName), texPath);
        }
    }
    auto procTex = FString{}, procMat = FString{};
    if (node->TryGetStringField(TEXT("proceduralTexture"), procTex))
    {
        FGuid parsedGuid;
        if (!FGuid::Parse(procTex, parsedGuid) || !parsedGuid.IsValid()) return false;
        output.proceduralTexture = parsedGuid.ToString(EGuidFormats::DigitsWithHyphens).ToLower();
    }
    if (node->TryGetStringField(TEXT("proceduralMaterial"), procMat))
    {
        FGuid parsedGuid;
        if (!FGuid::Parse(procMat, parsedGuid) || !parsedGuid.IsValid()) return false;
        output.proceduralMaterial = parsedGuid.ToString(EGuidFormats::DigitsWithHyphens).ToLower();
    }
    const TSharedPtr<FJsonObject>* plane = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* inputs = nullptr;
    if (!node->TryGetObjectField(TEXT("ribbon"), plane) || !plane->IsValid() ||
        !node->TryGetArrayField(TEXT("inputs"), inputs) || inputs->Num() > 256)
    {
        return false;
    }
    auto version = 0, capacity = 0;
    auto sourceKind = FString{}, source = FString{}, facing = FString{}, uv = FString{};
    auto age = 0.0, repeat = 0.0, headLength = 0.0, tailLength = 0.0, headRatio = 0.0, tailRatio = 0.0;
    auto headU = 0.0, tailU = 0.0;
    auto uvMode = 0u;
    auto up = std::array<double, 3>{};
    auto& definition = output.native;
    if (!integer(*plane, TEXT("version"), version) || version != 1 ||
        !integer(*plane, TEXT("capacity"), capacity) ||
        !(*plane)->HasTypedField(TEXT("sourceKind"), EJson::String) ||
        !(*plane)->HasTypedField(TEXT("sourceNodeId"), EJson::String) ||
        !(*plane)->HasTypedField(TEXT("facing"), EJson::String) ||
        !(*plane)->HasTypedField(TEXT("uvMode"), EJson::String) ||
        !(*plane)->HasTypedField(TEXT("maxAge"), EJson::Number) ||
        !(*plane)->HasTypedField(TEXT("repeatLength"), EJson::Number) ||
        !(*plane)->TryGetStringField(TEXT("sourceKind"), sourceKind) ||
        (sourceKind != TEXT("list") && sourceKind != TEXT("history") && sourceKind != TEXT("particles") &&
            sourceKind != TEXT("field") && sourceKind != TEXT("pointSet")) ||
        !(*plane)->TryGetStringField(TEXT("sourceNodeId"), source) || !guid(source, definition.source) ||
        !(*plane)->TryGetStringField(TEXT("facing"), facing) ||
        (facing != TEXT("camera") && facing != TEXT("fixedUp")) ||
        !(*plane)->TryGetStringField(TEXT("uvMode"), uv) ||
        !liberafx::ribbon::uvModeFromName(TCHAR_TO_UTF8(*uv), uvMode) ||
        !(*plane)->TryGetNumberField(TEXT("maxAge"), age) || !finiteFloat(age) ||
        !(*plane)->TryGetNumberField(TEXT("repeatLength"), repeat) || !finiteFloat(repeat) ||
        !(*plane)->TryGetNumberField(TEXT("headLength"), headLength) || !finiteFloat(headLength) ||
        !(*plane)->TryGetNumberField(TEXT("tailLength"), tailLength) || !finiteFloat(tailLength) ||
        !(*plane)->TryGetNumberField(TEXT("headRatio"), headRatio) || !finiteFloat(headRatio) ||
        !(*plane)->TryGetNumberField(TEXT("tailRatio"), tailRatio) || !finiteFloat(tailRatio) ||
        !(*plane)->TryGetNumberField(TEXT("headU"), headU) || !finiteFloat(headU) ||
        !(*plane)->TryGetNumberField(TEXT("tailU"), tailU) || !finiteFloat(tailU) ||
        !vector(*plane, TEXT("up"), 3, up.data()))
    {
        return false;
    }
    definition.history = sourceKind == TEXT("history");
    definition.particles = sourceKind == TEXT("particles") || sourceKind == TEXT("field") || sourceKind == TEXT("pointSet");
    if (sourceKind == TEXT("field"))
    {
        // W4: what a remembering Field captured (index in the effect's Field table).
        auto field = -1;
        if (!integer(*plane, TEXT("field"), field) || field < 0 || field > 255) return false;
        definition.field = field;
    }
    if (sourceKind == TEXT("pointSet"))
    {
        // #103: a Point Set's points (index in the effect's Point Set table), read like a Field.
        auto pointSet = -1;
        if (!integer(*plane, TEXT("pointSet"), pointSet) || pointSet < 0 || pointSet > 255) return false;
        definition.field = static_cast<int32>(liberafx::kLbPointSetTopologySource) + pointSet;
    }
    if (definition.particles)
    {
        // W3-2: the source is a CPU particle system; the topology rule builds the strips natively.
        auto rule = FString{};
        auto trailPoints = 0, maxParticles = 0;
        auto trailAge = 0.0, maxSegment = 0.0;
        const TSharedPtr<FJsonObject>* topology = nullptr;
        if (!(*plane)->TryGetObjectField(TEXT("topology"), topology) || !topology->IsValid() ||
            !(*topology)->TryGetStringField(TEXT("rule"), rule) ||
            (rule != TEXT("chain") && rule != TEXT("trail") && rule != TEXT("radial") && rule != TEXT("spatial") &&
                rule != TEXT("shortestPath") && rule != TEXT("propagation") && rule != TEXT("sequential") && rule != TEXT("custom")) ||
            !integer(*topology, TEXT("trailPoints"), trailPoints) ||
            !(*topology)->TryGetNumberField(TEXT("maxAge"), trailAge) || !finiteFloat(trailAge) ||
            !(*topology)->TryGetNumberField(TEXT("maxSegment"), maxSegment) || !finiteFloat(maxSegment) ||
            !(*topology)->HasTypedField(TEXT("maxParticles"), EJson::Number))
        {
            return false;
        }
        auto particleLimit = 0.0;
        (*topology)->TryGetNumberField(TEXT("maxParticles"), particleLimit);
        if (particleLimit < 1 || particleLimit > LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES || FMath::FloorToDouble(particleLimit) != particleLimit)
        {
            return false;
        }
        maxParticles = static_cast<int32>(particleLimit);
        auto tailWidth = 1.0, tailAlpha = 1.0, minDistance = 0.0;
        auto subdivisions = 1;
        if (!(*topology)->TryGetNumberField(TEXT("tailWidth"), tailWidth) || !finiteFloat(tailWidth) ||
            !(*topology)->TryGetNumberField(TEXT("tailAlpha"), tailAlpha) || !finiteFloat(tailAlpha) ||
            !(*topology)->TryGetNumberField(TEXT("minDistance"), minDistance) || !finiteFloat(minDistance) ||
            !integer(*topology, TEXT("subdivisions"), subdivisions))
        {
            return false;
        }
        auto center = std::array<double, 3>{};
        if ((*topology)->HasField(TEXT("center")) && !vector(*topology, TEXT("center"), 3, center.data())) return false;
        const auto ruleId = rule == TEXT("trail") ? LIBERA_RIBBON_TOPOLOGY_TRAIL
            : rule == TEXT("radial") ? LIBERA_RIBBON_TOPOLOGY_RADIAL
            : rule == TEXT("spatial") ? LIBERA_RIBBON_TOPOLOGY_SPATIAL
            : rule == TEXT("shortestPath") ? LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH
            : rule == TEXT("propagation") ? LIBERA_RIBBON_TOPOLOGY_PROPAGATION
            : rule == TEXT("sequential") ? LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL
            : rule == TEXT("custom") ? LIBERA_RIBBON_TOPOLOGY_CUSTOM : LIBERA_RIBBON_TOPOLOGY_CHAIN;
        definition.topology = {static_cast<uint32_t>(ruleId),
            static_cast<uint32>(trailPoints), trailAge, static_cast<float>(maxSegment), static_cast<uint32>(maxParticles),
            static_cast<float>(tailWidth), static_cast<float>(tailAlpha), static_cast<float>(minDistance), static_cast<uint32>(subdivisions),
            static_cast<float>(center[0]), static_cast<float>(center[1]), static_cast<float>(center[2])};
        // Neighbour rules and Filter (topology-ops-restore); absent fields stay 0. The native create validates them.
        auto real = [&](const TCHAR* key, float& out) {
            auto value = 0.0;
            if ((*topology)->HasField(key) && (!(*topology)->TryGetNumberField(key, value) || !finiteFloat(value))) return false;
            out = static_cast<float>(value);
            return true;
        };
        auto whole = [&](const TCHAR* key, uint32_t& out) {
            auto value = 0;
            if ((*topology)->HasField(key) && (!integer(*topology, key, value) || value < 0)) return false;
            out = static_cast<uint32_t>(value);
            return true;
        };
        auto& desc = definition.topology;
        if (!real(TEXT("radius"), desc.radius) || !whole(TEXT("maxNeighbors"), desc.maxNeighbors) ||
            !real(TEXT("maxDistance"), desc.maxDistance) || !whole(TEXT("metric"), desc.metric) || !whole(TEXT("falloff"), desc.falloff) ||
            !whole(TEXT("aggregate"), desc.aggregate) || !whole(TEXT("passes"), desc.passes) ||
            !real(TEXT("blendWeight"), desc.blendWeight) || !whole(TEXT("includeSelf"), desc.includeSelf) ||
            !real(TEXT("filterLength"), desc.filterLength))
        {
            return false;
        }
        // Custom Topology: the rule graph as base64 LFTP bytes.
        auto program = FString{};
        if ((*topology)->TryGetStringField(TEXT("program"), program) && !program.IsEmpty())
        {
            auto bytes = TArray<uint8>{};
            if (!FBase64::Decode(program, bytes) || bytes.Num() == 0) return false;
            definition.program.assign(bytes.GetData(), bytes.GetData() + bytes.Num());
        }
    }
    definition.capacity = static_cast<uint32>(capacity);
    definition.maxAge = age;
    auto ribbonMode = FString{};
    if ((*plane)->TryGetStringField(TEXT("ribbonMode"), ribbonMode))
    {
        if (ribbonMode != TEXT("single") && ribbonMode != TEXT("cross")) return false;
        definition.crossRibbon = ribbonMode == TEXT("cross");
    }
    definition.options = {facing == TEXT("camera") ? 1u : 0u, uvMode,
        static_cast<float>(up[0]), static_cast<float>(up[1]), static_cast<float>(up[2]),
        0, 0, 0, static_cast<float>(repeat), static_cast<float>(headLength), static_cast<float>(tailLength),
        static_cast<float>(headRatio), static_cast<float>(tailRatio), static_cast<float>(headU), static_cast<float>(tailU)};
    const TArray<TSharedPtr<FJsonValue>>* points = nullptr;
    if (!(*plane)->TryGetArrayField(TEXT("points"), points) || points->Num() > 64)
    {
        return false;
    }
    for (const auto& value : *points)
    {
        const auto point = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto position = std::array<double, 3>{};
        auto color = std::array<double, 4>{};
        auto width = 0.0;
        if (!point || !vector(point, TEXT("position"), 3, position.data()) ||
            !vector(point, TEXT("color"), 4, color.data()) ||
            !point->HasTypedField(TEXT("width"), EJson::Number) ||
            !point->TryGetNumberField(TEXT("width"), width) || !finiteFloat(width) || width < 0)
        {
            return false;
        }
        definition.points.push_back({static_cast<float>(position[0]), static_cast<float>(position[1]),
            static_cast<float>(position[2]), static_cast<float>(width), static_cast<float>(color[0]),
            static_cast<float>(color[1]), static_cast<float>(color[2]), static_cast<float>(color[3])});
    }
    for (const auto& value : *inputs)
    {
        const auto item = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto id = FString{}, sourceText = FString{};
        auto width = 0, component = 0;
        auto parsed = Input{};
        if (!item || !item->HasTypedField(TEXT("id"), EJson::String) ||
            !item->TryGetStringField(TEXT("id"), id) ||
            !integer(item, TEXT("width"), width) || width < 1 || width > 4 ||
            !integer(item, TEXT("sourceComponent"), component) || component + width > 4 ||
            !vector(item, TEXT("defaults"), width, parsed.defaults.data()))
        {
            return false;
        }
        const auto materialValue = item->TryGetField(TEXT("materialParameter"));
        if (!materialValue.IsValid())
        {
            return false;
        }
        const auto sourceValue = item->TryGetField(TEXT("sourceNodeId"));
        if (!sourceValue.IsValid())
        {
            return false;
        }
        if (sourceValue->Type != EJson::Null)
        {
            if (sourceValue->Type != EJson::String || !sourceValue->TryGetString(sourceText) ||
                !guid(sourceText, parsed.source))
            {
                return false;
            }
            parsed.connected = true;
        }
        parsed.id = TCHAR_TO_UTF8(*id);
        parsed.width = static_cast<uint32>(width);
        parsed.component = static_cast<uint32>(component);
        if (materialValue->Type == EJson::Object)
        {
            const auto mpObj = materialValue->AsObject();
            auto mpSlot = 0;
            auto mpName = FString{};
            if (!mpObj || !integer(mpObj, TEXT("slot"), mpSlot) || mpSlot != 0 ||
                !mpObj->TryGetStringField(TEXT("name"), mpName) || mpName.TrimStartAndEnd().IsEmpty() ||
                (width != 1 && width != 4))
            {
                return false;
            }
            output.materialInputs.Add(FLiberaRibbonMaterialInput{
                FName(*mpName),
                width == 1,
                MoveTemp(parsed)
            });
            continue;
        }
        if (materialValue->Type != EJson::Null)
        {
            return false;
        }
        definition.inputs.push_back(std::move(parsed));
    }
    // Direct Draw Ribbon card: a Render Graph places each point, with the Draw Matrix rows as its context.
    auto renderGraph = FString{};
    if (node->HasTypedField(TEXT("renderGraph"), EJson::String))
        renderGraph = node->GetStringField(TEXT("renderGraph"));
    else if (node->HasField(TEXT("renderGraph")) && !node->HasTypedField(TEXT("renderGraph"), EJson::Null))
        return false;
    if (!loadRenderGraph(TCHAR_TO_UTF8(*renderGraph), definition)) return false;
    const TArray<TSharedPtr<FJsonValue>>* rows = nullptr;
    if (node->TryGetArrayField(TEXT("drawMatrixRowNodeIds"), rows))
    {
        auto rowText = FString{};
        // A list / history ribbon's Render Graph context, or (#92) applied on top of a particle topology.
        if ((!definition.renderGraph && !definition.particles) || rows->Num() != 4) return false;
        for (auto row = 0; row < 4; ++row)
            if (!(*rows)[row].IsValid() || !(*rows)[row]->TryGetString(rowText) || !guid(rowText, definition.drawRows[row]))
                return false;
        definition.hasDrawRows = true;
    }
    // #92: the producer CPU system's Draw Matrix rows place a particle topology in effect world.
    const TArray<TSharedPtr<FJsonValue>>* sourceRows = nullptr;
    if (node->TryGetArrayField(TEXT("sourceDrawMatrixRowNodeIds"), sourceRows))
    {
        auto rowText = FString{};
        if (!definition.particles || sourceRows->Num() != 4) return false;
        for (auto row = 0; row < 4; ++row)
            if (!(*sourceRows)[row].IsValid() || !(*sourceRows)[row]->TryGetString(rowText) ||
                !guid(rowText, definition.sourceDrawRows[row]))
                return false;
        definition.hasSourceDrawRows = true;
    }
    return validate(definition);
}
}

FLiberaRibbonRenderer::FLiberaRibbonRenderer(const FLiberaRibbonDefinition& definition)
    : definition_(definition), geometry_(definition.native)
{
}

bool FLiberaRibbonRenderer::Prepare(const TSharedPtr<FJsonObject>& node,
    FLiberaRibbonDefinition& output, FString& error)
{
    check(IsInGameThread());
    auto definition = FLiberaRibbonDefinition{};
    if (!liberafx_unreal_ribbon::parse(node, definition))
    {
        error = TEXT("Invalid Ribbon draw descriptor.");
        return false;
    }
    output = MoveTemp(definition);
    return true;
}

bool FLiberaRibbonRenderer::Create(ULiberaSpawnableComponent& owner,
    const FLiberaRibbonDefinition& definition, UTexture* texture, UMaterialInterface* material,
    const FTransform& worldTransform,
    FName textureParameter, TUniquePtr<FLiberaRibbonRenderer>& output, FString& error)
{
    check(IsInGameThread());
    auto parameters = TArray<FMaterialParameterInfo>{};
    auto ids = TArray<FGuid>{};
    if (material)
    {
        material->GetAllTextureParameterInfo(parameters, ids);
    }
    const auto hasParameter = parameters.ContainsByPredicate([textureParameter](const FMaterialParameterInfo& item) {
        return item.Name == textureParameter && item.Association == GlobalParameter && item.Index == INDEX_NONE;
    });
    const bool hasHostMaterial = !definition.hostMaterialPath.IsEmpty();
    if (!material || !liberafx::ribbon_adapter::validate(definition.native) ||
        (!hasHostMaterial && (!texture || textureParameter.IsNone() || !hasParameter)))
    {
        error = TEXT("Ribbon requires a compatible material and texture binding.");
        return false;
    }
    auto renderer = TUniquePtr<FLiberaRibbonRenderer>(new FLiberaRibbonRenderer(definition));
    auto* dynamic = UMaterialInstanceDynamic::Create(material, &owner);
    if (!dynamic)
    {
        error = TEXT("Could not create Ribbon material.");
        return false;
    }
    if (texture && hasParameter)
    {
        dynamic->SetTextureParameterValue(textureParameter, texture);
    }
    renderer->materialInstance_.Reset(dynamic);
    renderer->primitive_ = MakeUnique<FLiberaNativeRibbonPrimitive>();
    renderer->primitive_->Placement = definition.placement;
    if (!renderer->primitive_->Create(owner, dynamic, worldTransform))
    {
        error = TEXT("Could not register the Ribbon native scene primitive.");
        return false;
    }
    output = MoveTemp(renderer);
    return true;
}

FLiberaRibbonRenderer::~FLiberaRibbonRenderer()
{
    check(IsInGameThread());
}

void FLiberaRibbonRenderer::SetOwnerPresentation(const FTransform& worldTransform, bool visible)
{
    check(IsInGameThread());
    if (primitive_.IsValid())
    {
        primitive_->SetTransform(worldTransform);
        primitive_->SetVisible(visible);
    }
}

void FLiberaRibbonRenderer::SetTexture(UTexture* texture, FName textureParameter)
{
    check(IsInGameThread());
    if (materialInstance_.IsValid() && texture && !textureParameter.IsNone())
    {
        materialInstance_->SetTextureParameterValue(textureParameter, texture);
    }
}

uint64 FLiberaRibbonRenderer::GetSubmittedBytes() const
{
    return primitive_.IsValid() ? primitive_->SubmittedBytes : 0;
}

bool FLiberaRibbonRenderer::GetSortInfo(FLiberaNativePrimitiveSortInfo& info) const
{
    return primitive_.IsValid() && primitive_->GetSortInfo(info);
}

bool FLiberaRibbonRenderer::Update(double time, const FTransform& worldTransform,
    const FLiberaRibbonCamera& view, const FLiberaRibbonRead& read,
    FLiberaRibbonHistoryScope& history, FString& error, const FLiberaRibbonParticleRead& readParticles)
{
    check(IsInGameThread());
    if (!primitive_.IsValid() || !materialInstance_.IsValid() || !read || view.Location.ContainsNaN() || view.Forward.ContainsNaN())
    {
        error = TEXT("Ribbon has no native primitive, source reader or finite camera.");
        return false;
    }
    const auto scale = worldTransform.GetScale3D();
    const auto determinant = scale.X * scale.Y * scale.Z;
    if (definition_.native.options.facing == 1 &&
        (scale.ContainsNaN() || !FMath::IsFinite(determinant) || FMath::Abs(determinant) < 1e-12))
    {
        error = TEXT("Ribbon camera transform is singular.");
        return false;
    }
    // The camera in the ribbon's space; an orthographic camera faces strips along back (-Forward, #124).
    const auto local = worldTransform.InverseTransformPosition(view.Location);
    const auto back = worldTransform.InverseTransformVector(-view.Forward).GetSafeNormal();
    auto camera = liberafx::ribbon_adapter::Camera{};
    camera.position[0] = float(local.X); camera.position[1] = float(local.Y); camera.position[2] = float(local.Z);
    if (!back.IsNearlyZero())
    {
        camera.back[0] = float(back.X); camera.back[1] = float(back.Y); camera.back[2] = float(back.Z);
    }
    FMemory::Memcpy(camera.projection, view.Projection, sizeof(camera.projection));
    const auto reader = [&read](const liberafx::ribbon_adapter::Id& id, double* values,
        std::uint8_t& width) -> LiberaResult { return read(id.data(), values, width); };
    const auto particleReader = definition_.native.particles && readParticles
        ? liberafx::ribbon_adapter::ReadParticles([&readParticles](std::uint32_t first, LiberaCpuParticleSnapshot* output,
            std::uint32_t capacity, std::uint32_t& written) -> LiberaResult { return readParticles(first, output, capacity, written); })
        : liberafx::ribbon_adapter::ReadParticles{};
    // #109: Scalability in the ribbon's Render Graph follows the live tier (High when it is not Known).
    auto quality = liberafx::HostQualitySnapshot{};
    ReadLiberaQualitySnapshot(GFrameCounter, quality);
    geometry_.setQuality(quality);
    const auto result = geometry_.update(definition_.native, history, reader, time, camera, particleReader);
    if (result != LIBERA_OK)
    {
        error = FString::Printf(TEXT("Ribbon native evaluation failed: %d."), result);
        return false;
    }
    for (const auto& matInput : definition_.materialInputs)
    {
        auto values = std::array<double, 4>{ matInput.Native.defaults[0], matInput.Native.defaults[1],
            matInput.Native.defaults[2], matInput.Native.defaults[3] };
        if (matInput.Native.connected)
        {
            auto readWidth = std::uint8_t{};
            const auto readResult = read(matInput.Native.source.data(), values.data(), readWidth);
            if (readResult != LIBERA_OK || matInput.Native.component + matInput.Native.width > readWidth)
            {
                error = TEXT("Ribbon material parameter evaluation failed.");
                return false;
            }
            if (matInput.Native.component != 0)
            {
                for (auto c = 0u; c < matInput.Native.width; ++c)
                {
                    values[c] = values[matInput.Native.component + c];
                }
            }
        }
        if (matInput.bScalar)
        {
            materialInstance_->SetScalarParameterValue(matInput.ParameterName, static_cast<float>(values[0]));
        }
        else
        {
            materialInstance_->SetVectorParameterValue(matInput.ParameterName,
                FLinearColor(static_cast<float>(values[0]), static_cast<float>(values[1]),
                    static_cast<float>(values[2]), static_cast<float>(values[3])));
        }
    }
    auto& upload = geometryUploadBuffers_[nextGeometryUploadBuffer_];
    if (!upload.Fence.IsFenceComplete())
    {
        upload.Fence.Wait();
    }
    upload.Vertices.Reset();
    upload.Indices.Reset();
    const auto counts = geometry_.counts();
    upload.Vertices.Reserve(static_cast<int32>(counts.vertices));
    upload.Indices.Reserve(static_cast<int32>(counts.indices));
    for (auto index = 0u; index < counts.vertices; ++index)
    {
        auto vertex = geometry_.vertices()[index];
        if (definition_.native.particles)
        {
            // Particle colors may be HDR; the dynamic mesh stores 8-bit vertex colors.
            vertex.r = FMath::Clamp(vertex.r, 0.f, 1.f);
            vertex.g = FMath::Clamp(vertex.g, 0.f, 1.f);
            vertex.b = FMath::Clamp(vertex.b, 0.f, 1.f);
            vertex.a = FMath::Clamp(vertex.a, 0.f, 1.f);
        }
        if (vertex.r < 0 || vertex.r > 1 || vertex.g < 0 || vertex.g > 1 ||
            vertex.b < 0 || vertex.b > 1 || vertex.a < 0 || vertex.a > 1)
        {
            error = TEXT("Unreal Ribbon vertex colors must be in [0,1] for the dynamic mesh.");
            return false;
        }
        const auto pair = index & ~1u;
        const auto other = pair + 2 < counts.vertices ? pair + 2 : pair - 2;
        const auto& left = geometry_.vertices()[pair];
        const auto& right = geometry_.vertices()[pair + 1];
        const auto& neighbor = geometry_.vertices()[other];
        auto tangent = FVector3f(neighbor.x - left.x, neighbor.y - left.y, neighbor.z - left.z);
        if (other < pair)
        {
            tangent = -tangent;
        }
        tangent = tangent.GetSafeNormal();
        const auto side = FVector3f(right.x - left.x, right.y - left.y, right.z - left.z).GetSafeNormal();
        auto normal = FVector3f::CrossProduct(side, tangent).GetSafeNormal();
        if (tangent.IsNearlyZero())
        {
            tangent = FVector3f(1, 0, 0);
        }
        if (normal.IsNearlyZero())
        {
            normal = FVector3f(0, 0, 1);
        }
        upload.Vertices.Emplace(FVector3f(vertex.x, vertex.y, vertex.z), tangent, normal,
            FVector2f(vertex.u, vertex.v), FLinearColor(vertex.r, vertex.g, vertex.b, vertex.a).ToFColor(false));
    }
    for (auto index = 0u; index < counts.indices; ++index)
    {
        upload.Indices.Add(geometry_.indices()[index]);
    }
    if (!primitive_->SetGeometry(upload.Vertices, upload.Indices, upload.Fence, worldTransform))
    {
        error = TEXT("Ribbon scene geometry was not accepted.");
        return false;
    }
    nextGeometryUploadBuffer_ = (nextGeometryUploadBuffer_ + 1) %
        UE_ARRAY_COUNT(geometryUploadBuffers_);
    return true;
}

FGuid FLiberaRibbonRenderer::ParticleSystem() const
{
    const auto& id = definition_.native.source;
    auto word = [&id](int first) {
        return (static_cast<uint32>(id[first]) << 24) | (static_cast<uint32>(id[first + 1]) << 16) |
            (static_cast<uint32>(id[first + 2]) << 8) | static_cast<uint32>(id[first + 3]);
    };
    return FGuid(word(0), word(4), word(8), word(12));
}
