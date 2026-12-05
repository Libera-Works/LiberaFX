#include "LibraCpuSpriteTopologyPackage.h"
#include "LibraNativeState.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/PackageName.h"
#include <algorithm>
#include <initializer_list>

namespace {
bool UniqueSceneJson(const FString& text)
{
    struct FScope
    {
        bool Object = false;
        TSet<FString> Keys;
    };
    auto stack = TArray<FScope>{};
    auto reader = TJsonReaderFactory<>::Create(text);
    auto notation = EJsonNotation::Error;
    auto root = false;
    while (reader->ReadNext(notation))
    {
        if (notation == EJsonNotation::Error)
        {
            return false;
        }
        if (notation == EJsonNotation::ObjectEnd || notation == EJsonNotation::ArrayEnd)
        {
            if (stack.IsEmpty())
            {
                return false;
            }
            stack.Pop();
            continue;
        }
        if (!stack.IsEmpty() && stack.Last().Object)
        {
            const auto& key = reader->GetIdentifier();
            if (key.IsEmpty() || stack.Last().Keys.Contains(key))
            {
                return false;
            }
            stack.Last().Keys.Add(key);
        }
        if (notation == EJsonNotation::ObjectStart || notation == EJsonNotation::ArrayStart)
        {
            if (stack.IsEmpty())
            {
                if (root || notation != EJsonNotation::ObjectStart)
                {
                    return false;
                }
                root = true;
            }
            if (stack.Num() >= 8)
            {
                return false;
            }
            auto scope = FScope{};
            scope.Object = notation == EJsonNotation::ObjectStart;
            stack.Add(MoveTemp(scope));
        }
    }
    return root && stack.IsEmpty() && reader->GetErrorMessage().IsEmpty();
}

bool Fields(const TSharedPtr<FJsonObject>& object, std::initializer_list<const TCHAR*> names)
{
    if (!object || object->Values.Num() != static_cast<int32>(names.size()))
    {
        return false;
    }
    for (const auto* name : names)
    {
        auto found = false;
        for (const auto& entry : object->Values)
        {
            if (entry.Key.Equals(name, ESearchCase::CaseSensitive))
            {
                found = true;
                break;
            }
        }
        if (!found)
        {
            return false;
        }
    }
    return true;
}

bool MatchesGuid(const TSharedPtr<FJsonObject>& object, const TCHAR* name,
    const std::array<std::uint8_t, 16>& expected)
{
    auto text = FString{};
    auto id = FGuid{};
    if (!object->TryGetStringField(name, text) ||
        !FGuid::ParseExact(text, EGuidFormats::DigitsWithHyphens, id) || !id.IsValid())
    {
        return false;
    }
    auto bytes = std::array<uint8, 16>{};
    LibraNodeIdBytes(id, bytes);
    return std::equal(bytes.begin(), bytes.end(), expected.begin());
}

bool IsNull(const TSharedPtr<FJsonObject>& object, const TCHAR* name)
{
    const auto* field = object->Values.Find(name);
    return field && field->IsValid() && (*field)->Type == EJson::Null;
}

bool MatchesResource(const FString& text, const std::array<std::uint8_t, 16>& expected)
{
    const auto prefix = FString(TEXT("libera:resource:"));
    if (!text.StartsWith(prefix, ESearchCase::CaseSensitive))
    {
        return false;
    }
    const auto idText = text.Mid(prefix.Len());
    auto id = FGuid{};
    if (!FGuid::ParseExact(idText, EGuidFormats::DigitsWithHyphens, id) || !id.IsValid() ||
        !idText.Equals(id.ToString(EGuidFormats::DigitsWithHyphensLower), ESearchCase::CaseSensitive))
    {
        return false;
    }
    auto bytes = std::array<uint8, 16>{};
    LibraNodeIdBytes(id, bytes);
    return std::equal(bytes.begin(), bytes.end(), expected.begin());
}

bool MatchesCanonicalGuid(const TSharedPtr<FJsonObject>& object, const TCHAR* name,
    const std::array<std::uint8_t, 16>& expected)
{
    auto text = FString{};
    auto id = FGuid{};
    return object->TryGetStringField(name, text) &&
        FGuid::ParseExact(text, EGuidFormats::DigitsWithHyphens, id) && id.IsValid() &&
        text.Equals(id.ToString(EGuidFormats::DigitsWithHyphensLower), ESearchCase::CaseSensitive) &&
        MatchesGuid(object, name, expected);
}
}

bool LibraInspectCpuSpriteExternalScene(TConstArrayView<uint8> bytes,
    const liberafx::topology::internal::CpuSpriteTopologyDescriptor& descriptor,
    FString& error)
{
    error.Reset();
    const auto nonzero = [](const auto& value) {
        return std::any_of(value.begin(), value.end(), [](auto byte) { return byte != 0; });
    };
    if (descriptor.schemaVersion != 2 || !nonzero(descriptor.projectId) ||
        !nonzero(descriptor.textureResourceId) || !nonzero(descriptor.materialResourceId) ||
        descriptor.textureResourceId == descriptor.materialResourceId ||
        bytes.IsEmpty() || bytes.Num() > 1024 * 1024)
    {
        error = TEXT("External Sprite candidate requires LFSA2 and a bounded scene.");
        return false;
    }
    auto decoded = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.GetData()), bytes.Num());
    const auto text = FString(decoded.Length(), decoded.Get());
    auto encoded = FTCHARToUTF8(*text, text.Len());
    if (encoded.Length() != bytes.Num() || FMemory::Memcmp(encoded.Get(), bytes.GetData(), bytes.Num()) != 0 ||
        !UniqueSceneJson(text))
    {
        error = TEXT("External Sprite candidate is not unique, valid UTF-8 JSON.");
        return false;
    }
    auto root = TSharedPtr<FJsonObject>{};
    const TArray<TSharedPtr<FJsonValue>>* nodes = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* draws = nullptr;
    auto type = FString{};
    auto sequence = double{}, version = double{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), root) ||
        !Fields(root, {TEXT("type"), TEXT("programSequence"), TEXT("nodes"),
            TEXT("cpuParticles"), TEXT("cpuParticleVersion")}) ||
        !root->TryGetStringField(TEXT("type"), type) ||
        !type.Equals(TEXT("render_config"), ESearchCase::CaseSensitive) ||
        !root->TryGetNumberField(TEXT("programSequence"), sequence) || sequence != 0 ||
        !root->TryGetNumberField(TEXT("cpuParticleVersion"), version) || version != 8 ||
        !root->TryGetArrayField(TEXT("nodes"), nodes) || !nodes || !nodes->IsEmpty() ||
        !root->TryGetArrayField(TEXT("cpuParticles"), draws) || !draws || draws->Num() != 1 ||
        !(*draws)[0].IsValid() || (*draws)[0]->Type != EJson::Object)
    {
        error = TEXT("External Sprite candidate requires one version 8 Sprite scene.");
        return false;
    }
    const auto draw = (*draws)[0]->AsObject();
    const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
    auto texture = FString{}, blend = FString{};
    auto scale = double{};
    auto renderGraph = FString{};
    if (!Fields(draw, {TEXT("nodeId"), TEXT("rendererId"), TEXT("assetPath"), TEXT("blendMode"),
            TEXT("drawScale"), TEXT("renderGraph"), TEXT("drawMatrixRowNodeIds"),
            TEXT("spriteAnimation"), TEXT("materials")}) ||
        !MatchesCanonicalGuid(draw, TEXT("nodeId"), descriptor.systemId) ||
        !MatchesCanonicalGuid(draw, TEXT("rendererId"), descriptor.rendererId) ||
        !draw->TryGetStringField(TEXT("assetPath"), texture) ||
        !MatchesResource(texture, descriptor.textureResourceId) ||
        !draw->TryGetStringField(TEXT("blendMode"), blend) ||
        !blend.Equals(TEXT("Alpha"), ESearchCase::CaseSensitive) ||
        !draw->TryGetStringField(TEXT("renderGraph"), renderGraph) || renderGraph.IsEmpty() ||
        !draw->TryGetNumberField(TEXT("drawScale"), scale) || !FMath::IsFinite(scale) ||
        scale <= 0 || scale > static_cast<double>(MAX_flt) || static_cast<float>(scale) <= 0 ||
        !IsNull(draw, TEXT("drawMatrixRowNodeIds")) || !IsNull(draw, TEXT("spriteAnimation")) ||
        !draw->TryGetArrayField(TEXT("materials"), materials) || !materials || materials->Num() != 1 ||
        !(*materials)[0].IsValid() || (*materials)[0]->Type != EJson::Object)
    {
        error = TEXT("External Sprite candidate identities, blend or renderer are unsupported.");
        return false;
    }
    const auto material = (*materials)[0]->AsObject();
    auto slot = double{};
    auto path = FString{};
    if (!Fields(material, {TEXT("slot"), TEXT("path")}) ||
        !material->TryGetNumberField(TEXT("slot"), slot) || slot != 0 ||
        !material->TryGetStringField(TEXT("path"), path) ||
        !MatchesResource(path, descriptor.materialResourceId))
    {
        error = TEXT("External Sprite candidate requires one matching material at slot zero.");
        return false;
    }
    return true;
}

// One version 7 billboard Sprite with the builtin:white texture. allowMaterial
// additionally admits exactly one slot-0 Unreal material object path (LFRD 16
// shared Sprite only); every other key, including textures/inputs, is refused.
static bool ValidateCpuSpriteWhiteSceneCore(const std::string& scene,
    const std::array<std::uint8_t, 16>& systemId, const std::array<std::uint8_t, 16>& rendererId,
    bool allowMaterial, FString& materialPath, FString& error)
{
    materialPath.Reset();
    if (scene.empty() || scene.size() > 1024 * 1024)
    {
        error = TEXT("CPU Sprite topology scene size is invalid.");
        return false;
    }
    auto decoded = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(scene.data()), scene.size());
    const auto text = FString(decoded.Length(), decoded.Get());
    auto encoded = FTCHARToUTF8(*text, text.Len());
    if (static_cast<std::size_t>(encoded.Length()) != scene.size() ||
        FMemory::Memcmp(encoded.Get(), scene.data(), scene.size()) != 0 || !UniqueSceneJson(text))
    {
        error = TEXT("CPU Sprite topology scene is not unique, valid UTF-8 JSON.");
        return false;
    }
    auto root = TSharedPtr<FJsonObject>{};
    const TArray<TSharedPtr<FJsonValue>>* nodes = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* draws = nullptr;
    auto type = FString{};
    auto sequence = double{};
    auto version = double{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), root) ||
        !Fields(root, {TEXT("type"), TEXT("programSequence"), TEXT("nodes"),
            TEXT("cpuParticles"), TEXT("cpuParticleVersion")}) ||
        !root->TryGetStringField(TEXT("type"), type) ||
        !type.Equals(TEXT("render_config"), ESearchCase::CaseSensitive) ||
        !root->TryGetNumberField(TEXT("programSequence"), sequence) || sequence != 0 ||
        !root->TryGetNumberField(TEXT("cpuParticleVersion"), version) || version != 7 ||
        !root->TryGetArrayField(TEXT("nodes"), nodes) || !nodes || !nodes->IsEmpty() ||
        !root->TryGetArrayField(TEXT("cpuParticles"), draws) || !draws || draws->Num() != 1 ||
        !(*draws)[0].IsValid() || (*draws)[0]->Type != EJson::Object)
    {
        error = TEXT("CPU Sprite topology requires exactly one version 7 Sprite scene.");
        return false;
    }
    const auto draw = (*draws)[0]->AsObject();
    auto asset = FString{}, blend = FString{};
    auto scale = double{};
    auto renderGraph = FString{};
    const auto hasMaterial = allowMaterial && draw->Values.Contains(TEXT("materials"));
    const auto drawFields = hasMaterial
        ? Fields(draw, {TEXT("nodeId"), TEXT("rendererId"), TEXT("assetPath"), TEXT("blendMode"),
            TEXT("drawScale"), TEXT("renderGraph"), TEXT("drawMatrixRowNodeIds"), TEXT("spriteAnimation"),
            TEXT("materials")})
        : Fields(draw, {TEXT("nodeId"), TEXT("rendererId"), TEXT("assetPath"), TEXT("blendMode"),
            TEXT("drawScale"), TEXT("renderGraph"), TEXT("drawMatrixRowNodeIds"), TEXT("spriteAnimation")});
    if (!drawFields ||
        !MatchesGuid(draw, TEXT("nodeId"), systemId) ||
        !MatchesGuid(draw, TEXT("rendererId"), rendererId) ||
        !draw->TryGetStringField(TEXT("assetPath"), asset) ||
        !asset.Equals(TEXT("builtin:white"), ESearchCase::CaseSensitive) ||
        !draw->TryGetStringField(TEXT("blendMode"), blend) ||
        (!blend.Equals(TEXT("Alpha"), ESearchCase::CaseSensitive) &&
         !blend.Equals(TEXT("Additive"), ESearchCase::CaseSensitive)) ||
        !draw->TryGetStringField(TEXT("renderGraph"), renderGraph) || renderGraph.IsEmpty() ||
        !draw->TryGetNumberField(TEXT("drawScale"), scale) || !FMath::IsFinite(scale) ||
        scale <= 0 || scale > static_cast<double>(MAX_flt) || static_cast<float>(scale) <= 0 ||
        !IsNull(draw, TEXT("drawMatrixRowNodeIds")) || !IsNull(draw, TEXT("spriteAnimation")))
    {
        error = TEXT("CPU Sprite topology scene, identities or material profile do not match.");
        return false;
    }
    if (hasMaterial)
    {
        const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
        if (!draw->TryGetArrayField(TEXT("materials"), materials) || !materials || materials->Num() != 1 ||
            !(*materials)[0].IsValid() || (*materials)[0]->Type != EJson::Object)
        {
            error = TEXT("Shared CPU Sprite requires exactly one material at slot zero.");
            return false;
        }
        const auto material = (*materials)[0]->AsObject();
        auto slot = double{};
        auto path = FString{};
        if (!Fields(material, {TEXT("slot"), TEXT("path")}) ||
            !material->TryGetNumberField(TEXT("slot"), slot) || slot != 0 ||
            !material->TryGetStringField(TEXT("path"), path) ||
            (!path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) &&
             !path.StartsWith(TEXT("/Engine/"), ESearchCase::CaseSensitive)) ||
            !FPackageName::IsValidObjectPath(path))
        {
            error = TEXT("Shared CPU Sprite material must be one Unreal object path at slot zero.");
            return false;
        }
        materialPath = path;
    }
    error.Reset();
    return true;
}

bool LibraValidateCpuSpriteWhiteScene(const std::string& scene,
    const std::array<std::uint8_t, 16>& systemId, const std::array<std::uint8_t, 16>& rendererId,
    FString& error)
{
    auto unusedMaterial = FString{};
    return ValidateCpuSpriteWhiteSceneCore(scene, systemId, rendererId, false, unusedMaterial, error);
}

bool LibraValidateCpuRibbonSharedSpriteScene(const std::string& scene,
    const std::array<std::uint8_t, 16>& systemId, const std::array<std::uint8_t, 16>& rendererId,
    FString& materialPath, FString& error)
{
    return ValidateCpuSpriteWhiteSceneCore(scene, systemId, rendererId, true, materialPath, error);
}

bool LibraReadCpuSpriteTopologyPackage(TConstArrayView<uint8> bytes,
    liberafx::SpawnablePackage& package,
    liberafx::topology::internal::CpuSpriteTopologyDescriptor& descriptor,
    FString& error)
{
    auto candidate = liberafx::SpawnablePackage{};
    auto operation = liberafx::topology::internal::CpuSpriteTopologyDescriptor{};
    const auto status = liberafx::topology::internal::parseCpuSpriteTopologyPackage(
        bytes.GetData(), bytes.Num(), candidate, operation);
    if (status != liberafx::Result::Ok)
    {
        error = TEXT("Invalid or unsupported CPU Sprite topology carrier.");
        return false;
    }
    // LFSA2 contains external resources. It is not safe to treat it as the
    // legacy white scene until independent authority and draw lifetime are
    // available. Core parsing alone never grants playback authorization.
    if (operation.schemaVersion != 1)
    {
        error = TEXT("CPU Sprite topology external material profile is not yet authorized.");
        return false;
    }
    const std::string whiteScene(
        reinterpret_cast<const char*>(candidate.rootRenderConfiguration.data()),
        candidate.rootRenderConfiguration.size());
    if (!LibraValidateCpuSpriteWhiteScene(whiteScene,
            operation.systemId, operation.rendererId, error))
    {
        return false;
    }
    package = MoveTemp(candidate);
    descriptor = MoveTemp(operation);
    error.Reset();
    return true;
}
