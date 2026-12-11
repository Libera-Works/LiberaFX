// GPU renderer bindings (#139): the GPU program JSON ("rendererBindings", "topologyDraws") is not part of Core's draw
// descriptions yet. Until the GPU payload moves to Core, these adapters turn a binding's target, placement, model and
// Engine Material entries into Core's description types and hand them to the same engine readers as the CPU
// renderers (LiberaSpawnableRenderDraws.cpp). Delete this file when the GPU bindings arrive as Core descriptions.
#include "LiberaSpawnableRenderStateImpl.h"
#include "Render/LiberaRenderTargets.h"

namespace
{
namespace lbdraw = liberafx::draw;

auto JsonUtf8(const FString& text) -> std::string
{
    const auto converted = FTCHARToUTF8(*text);
    return std::string(converted.Get(), static_cast<std::size_t>(converted.Length()));
}

bool JsonId(const FString& text, lbdraw::Id& out)
{
    auto guid = FGuid{};
    if (!FGuid::Parse(text, guid) || !guid.IsValid()) return false;
    const uint32 words[4]{guid.A, guid.B, guid.C, guid.D};
    for (auto index = 0; index < 16; ++index) out[index] = static_cast<uint8>(words[index / 4] >> (24 - (index % 4) * 8));
    return true;
}

bool JsonWhole(const TSharedPtr<FJsonObject>& object, const TCHAR* name, int32 low, int32 high, int32& out, bool optional = false)
{
    auto number = double{};
    if (!object->HasField(name) && optional) return true;
    if (!object->TryGetNumberField(name, number) || !FMath::IsFinite(number) || FMath::FloorToDouble(number) != number ||
        number < low || number > high) return false;
    out = static_cast<int32>(number);
    return true;
}

// The entries of an optional array field (null or absent: none); false when it is not an array of at most 256.
bool JsonList(const TSharedPtr<FJsonObject>& object, const TCHAR* name, TArray<TSharedPtr<FJsonObject>>& out)
{
    out.Reset();
    const TArray<TSharedPtr<FJsonValue>>* items = nullptr;
    if (!object->HasField(name) || object->HasTypedField(name, EJson::Null)) return true;
    if (!object->TryGetArrayField(name, items) || items->Num() > 256) return false;
    for (const auto& value : *items)
    {
        if (!value.IsValid() || value->Type != EJson::Object) return false;
        out.Add(value->AsObject());
    }
    return true;
}

// A binding's materials, textures and inputs in Core's types (the render configuration's shapes).
bool JsonResources(const TSharedPtr<FJsonObject>& object, std::vector<lbdraw::MaterialSlot>& materials,
    std::vector<lbdraw::Texture>& textures, std::vector<lbdraw::Input>& inputs)
{
    auto entries = TArray<TSharedPtr<FJsonObject>>{};
    if (!JsonList(object, TEXT("materials"), entries)) return false;
    for (const auto& entry : entries)
    {
        auto slot = int32{};
        auto path = FString{};
        if (!JsonWhole(entry, TEXT("slot"), 0, 255, slot) || !entry->TryGetStringField(TEXT("path"), path)) return false;
        materials.push_back({slot, JsonUtf8(path)});
    }
    if (!JsonList(object, TEXT("textures"), entries)) return false;
    for (const auto& entry : entries)
    {
        auto texture = lbdraw::Texture{};
        auto name = FString{}, path = FString{};
        if (!entry->TryGetStringField(TEXT("name"), name) || name.IsEmpty() ||
            !JsonWhole(entry, TEXT("slot"), 0, 255, texture.slot) || !entry->TryGetStringField(TEXT("path"), path) ||
            !JsonWhole(entry, TEXT("association"), 0, 2, texture.association, true) ||
            !JsonWhole(entry, TEXT("index"), -1, 255, texture.index, true)) return false;
        texture.name = JsonUtf8(name);
        texture.path = JsonUtf8(path);
        textures.push_back(MoveTemp(texture));
    }
    if (!JsonList(object, TEXT("inputs"), entries)) return false;
    for (const auto& entry : entries)
    {
        const TArray<TSharedPtr<FJsonValue>>* defaults = nullptr;
        auto input = lbdraw::Input{};
        auto id = FString{}, source = FString{};
        if (!entry->TryGetArrayField(TEXT("defaults"), defaults) || defaults->Num() < 1 || defaults->Num() > 4) return false;
        const auto width = defaults->Num();
        auto declared = width, component = int32{};
        if (!JsonWhole(entry, TEXT("width"), 1, 4, declared, true) || declared != width ||
            !JsonWhole(entry, TEXT("sourceComponent"), 0, 4 - width, component, true)) return false;
        entry->TryGetStringField(TEXT("id"), id);
        input.id = JsonUtf8(id);
        input.width = static_cast<std::uint32_t>(width);
        input.sourceComponent = static_cast<std::uint32_t>(component);
        for (auto lane = 0; lane < width; ++lane)
            if (!(*defaults)[lane].IsValid() || !(*defaults)[lane]->TryGetNumber(input.defaults[lane]) ||
                !FMath::IsFinite(input.defaults[lane])) return false;
        if (entry->TryGetStringField(TEXT("sourceNodeId"), source))
        {
            auto parsed = lbdraw::Id{};
            if (!JsonId(source, parsed)) return false;
            input.source = parsed;
        }
        const TSharedPtr<FJsonObject>* parameter = nullptr;
        if (entry->TryGetObjectField(TEXT("materialParameter"), parameter))
        {
            auto result = lbdraw::MaterialParameter{};
            auto name = FString{}, kind = FString{};
            if (!(*parameter)->TryGetStringField(TEXT("name"), name) || name.IsEmpty() ||
                !JsonWhole(*parameter, TEXT("slot"), 0, 255, result.slot) ||
                !JsonWhole(*parameter, TEXT("association"), 0, 2, result.association, true) ||
                !JsonWhole(*parameter, TEXT("index"), -1, 255, result.index, true)) return false;
            (*parameter)->TryGetStringField(TEXT("kind"), kind);
            if (!kind.IsEmpty() && kind != TEXT("scalar") && kind != TEXT("vector")) return false;
            result.name = JsonUtf8(name);
            result.vector = kind.IsEmpty() ? width > 1 : kind == TEXT("vector");
            input.parameter = MoveTemp(result);
        }
        inputs.push_back(MoveTemp(input));
    }
    return true;
}
}

bool FLiberaSpawnableRenderState::FImpl::ReadRenderTarget(const TSharedPtr<FJsonObject>& object, FName& slot, int8* blend)
{
    slot = NAME_None;
    if (blend) *blend = -1;
    if (!object || !object->HasField(TEXT("target"))) return true;
    const TSharedPtr<FJsonObject>* entry = nullptr;
    auto kind = FString{}, name = FString{}, blendName = FString{};
    if (!object->TryGetObjectField(TEXT("target"), entry) || !(*entry)->TryGetStringField(TEXT("kind"), kind) ||
        (kind != TEXT("framebuffer") && kind != TEXT("renderTexture")))
        return Fail(TEXT("A renderer's target is framebuffer or renderTexture."));
    auto target = lbdraw::Target{};
    if (kind == TEXT("framebuffer")) return ReadRenderTarget(target, slot, blend);
    if (!(*entry)->TryGetStringField(TEXT("slot"), name) || name.IsEmpty())
        return Fail(TEXT("A renderTexture target needs its slot name."));
    target.kind = lbdraw::TargetKind::RenderTexture;
    target.slot = JsonUtf8(name);
    if ((*entry)->TryGetStringField(TEXT("blend"), blendName))
    {
        target.blend = blendName == TEXT("Add") ? lbdraw::SlotBlend::Add : blendName == TEXT("Max") ? lbdraw::SlotBlend::Max
            : blendName == TEXT("Alpha") ? lbdraw::SlotBlend::Alpha : blendName == TEXT("Multiply") ? lbdraw::SlotBlend::Multiply
            : lbdraw::SlotBlend::Slot;
        if (target.blend == lbdraw::SlotBlend::Slot) return Fail(TEXT("A renderer's target blend is Add, Max, Alpha or Multiply."));
    }
    return ReadRenderTarget(target, slot, blend);
}

bool FLiberaSpawnableRenderState::FImpl::ReadPlacement(const TSharedPtr<FJsonObject>& object, const FDefinition& definition,
    FLiberaDrawPlacement& placement)
{
    auto error = FString{};
    if (!LiberaDrawPlacement::Read(object, definition.SortGroups, placement, error)) return Fail(error);
    placement.View = definition.RenderView;
    placement.ViewToken = definition.RenderViewToken;
    return true;
}

// A GPU Model Renderer's model ("builtin:model" binding).
bool FLiberaSpawnableRenderState::FImpl::ReadDrawNode(const TSharedPtr<FJsonObject>& object, FDraw& draw, TSet<FGuid>& ids)
{
    auto id = FString{}, kind = FString{}, asset = FString{};
    auto nodeId = FGuid{};
    auto model = lbdraw::Model{};
    if (!object || !object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, nodeId) ||
        !nodeId.IsValid() || ids.Contains(nodeId) ||
        !object->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("model") ||
        !object->TryGetStringField(TEXT("assetPath"), asset))
        return Fail(TEXT("Invalid or duplicate render node."));
    if (!object->HasTypedField(TEXT("materials"), EJson::Array) || !object->HasTypedField(TEXT("inputs"), EJson::Array) ||
        !object->HasTypedField(TEXT("textures"), EJson::Array) ||
        !JsonResources(object, model.materials, model.textures, model.inputs))
        return Fail(TEXT("Invalid material overrides, render inputs or texture overrides."));
    model.assetPath = JsonUtf8(asset);
    object->TryGetBoolField(TEXT("billboard"), model.billboard);
    ids.Add(nodeId);
    return ReadModel(model, nodeId, draw);
}

bool FLiberaSpawnableRenderState::FImpl::ReadSpriteMaterialChoice(const TSharedPtr<FJsonObject>& object,
    const FString& material, FCpuParticleDraw& draw)
{
    auto materials = std::vector<lbdraw::MaterialSlot>{};
    auto textures = std::vector<lbdraw::Texture>{};
    auto inputs = std::vector<lbdraw::Input>{};
    // Only an Engine Material reads the binding's materials, textures and inputs.
    if (material == TEXT("builtin:engine-material") && !JsonResources(object, materials, textures, inputs))
        return Fail(TEXT("Invalid sprite material input."));
    auto procedural = FString{};
    auto parsed = FGuid{};
    if (object->TryGetStringField(TEXT("proceduralMaterial"), procedural) && FGuid::Parse(procedural, parsed))
        procedural = parsed.ToString(EGuidFormats::DigitsWithHyphens).ToLower();
    return ReadSpriteMaterialChoice(material, procedural, materials, textures, inputs, draw);
}

bool FLiberaSpawnableRenderState::FImpl::ReadMetaballMaterial(const TSharedPtr<FJsonObject>& object, FDraw& material)
{
    auto materials = std::vector<lbdraw::MaterialSlot>{};
    auto textures = std::vector<lbdraw::Texture>{};
    auto inputs = std::vector<lbdraw::Input>{};
    if (!JsonResources(object, materials, textures, inputs)) return Fail(TEXT("Invalid metaball material input."));
    return ReadEngineMaterial(materials, textures, inputs, false, material);
}
