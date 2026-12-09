#include "LiberaSpawnableAsset.h"
#include "Materials/Material.h"

#include "LiberaNativeState.h"
#include "LiberaFluid2DJson.h"
#include "LiberaFluid3DJson.h"
#include "Gpu/LiberaGpuEffectAsset.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "liberafx/gpu/LbFluid2D.h"
#if WITH_EDITORONLY_DATA
#include "EditorFramework/AssetImportData.h"
#endif
#if WITH_EDITOR
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Package.h"
#endif
#include "liberafx/LbSpawnablePackage.h"

#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#endif

namespace
{
FString LiberaPackageJsonText(const std::vector<std::uint8_t>& bytes)
{
    if (bytes.empty()) return {};
    auto converted = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.data()), bytes.size());
    return FString(converted.Length(), converted.Get());
}

bool LiberaReadFluidNumber(const TSharedPtr<FJsonObject>& object, const TCHAR* name, float& value)
{
    auto number = double{};
    if (!object->TryGetNumberField(name, number) || !FMath::IsFinite(number) ||
        number < -double(MAX_flt) || number > double(MAX_flt)) return false;
    value = static_cast<float>(number);
    return FMath::IsFinite(value);
}

bool LiberaReadFluidInteger(const TSharedPtr<FJsonObject>& object, const TCHAR* name,
    uint32 minimum, uint32 maximum, uint32& value)
{
    auto number = double{};
    if (!object->TryGetNumberField(name, number) || !FMath::IsFinite(number) ||
        number < minimum || number > maximum || FMath::FloorToDouble(number) != number) return false;
    value = static_cast<uint32>(number);
    return true;
}

bool LiberaValidateFluidSettings(const TSharedPtr<FJsonObject>& object, const TArray<int32>* worldFieldIndices)
{
    using namespace liberafx::gpu;
    auto settings = Fluid2DSettings{};
    if (!LiberaReadFluidModelProperties(object, settings, worldFieldIndices))
    {
        return false;
    }
    return LiberaReadFluidInteger(object, TEXT("version"), 1, 1, settings.version) &&
        LiberaReadFluidInteger(object, TEXT("width"), 8, 1024, settings.width) &&
        LiberaReadFluidInteger(object, TEXT("height"), 8, 1024, settings.height) &&
        LiberaReadFluidNumber(object, TEXT("domainWidth"), settings.domainWidth) &&
        LiberaReadFluidNumber(object, TEXT("domainHeight"), settings.domainHeight) &&
        LiberaReadFluidInteger(object, TEXT("pressureIterations"), 1, 128, settings.pressureIterations) &&
        LiberaReadFluidNumber(object, TEXT("maximumStep"), settings.maximumStep) &&
        LiberaReadFluidInteger(object, TEXT("maximumSubsteps"), 1, 64, settings.maximumSubsteps) &&
        LiberaReadFluidNumber(object, TEXT("velocityDissipation"), settings.velocityDissipation) &&
        LiberaReadFluidNumber(object, TEXT("densityDissipation"), settings.densityDissipation) &&
        object->TryGetBoolField(TEXT("sourceEnabled"), settings.sourceEnabled) &&
        LiberaReadFluidNumber(object, TEXT("sourceX"), settings.sourceX) &&
        LiberaReadFluidNumber(object, TEXT("sourceY"), settings.sourceY) &&
        LiberaReadFluidNumber(object, TEXT("sourceRadius"), settings.sourceRadius) &&
        LiberaReadFluidNumber(object, TEXT("sourceDensity"), settings.sourceDensity) &&
        LiberaReadFluidNumber(object, TEXT("sourceVelocityX"), settings.sourceVelocityX) &&
        LiberaReadFluidNumber(object, TEXT("sourceVelocityY"), settings.sourceVelocityY) &&
        LiberaReadFluidNumber(object, TEXT("buoyancy"), settings.buoyancy) &&
        LiberaReadFluidNumber(object, TEXT("colorR"), settings.colorR) &&
        LiberaReadFluidNumber(object, TEXT("colorG"), settings.colorG) &&
        LiberaReadFluidNumber(object, TEXT("colorB"), settings.colorB) &&
        LiberaReadFluidNumber(object, TEXT("colorA"), settings.colorA) &&
        (!object->HasField(TEXT("vorticity")) || LiberaReadFluidNumber(object, TEXT("vorticity"), settings.vorticity)) &&
        validFluid2DSettings(settings);
}

bool LiberaValidateFluidScope(const std::vector<std::uint8_t>& snapshotBytes,
    const std::vector<std::uint8_t>& manifestBytes, FString& failure)
{
    const auto reject = [&failure](const TCHAR* message)
    {
        failure = message;
        return false;
    };
    if (manifestBytes.empty())
    {
        if (snapshotBytes.empty()) return true;
        auto legacySnapshots = TArray<TSharedPtr<FJsonValue>>{};
        auto legacyReader = TJsonReaderFactory<>::Create(LiberaPackageJsonText(snapshotBytes));
        if (!FJsonSerializer::Deserialize(legacyReader, legacySnapshots))
            return reject(TEXT("legacy GPU container snapshot JSON is invalid"));
        for (const auto& value : legacySnapshots)
        {
            auto node = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
            const TSharedPtr<FJsonObject>* gpuState = nullptr;
            if (node && node->TryGetObjectField(TEXT("gpuState"), gpuState) && gpuState->IsValid() &&
                ((*gpuState)->HasField(TEXT("fluid2D")) || (*gpuState)->HasField(TEXT("fluid3D"))))
                return reject(TEXT("GPU snapshots contain a fluid without an executable manifest"));
        }
        return true;
    }
    auto manifest = TSharedPtr<FJsonObject>{};
    auto manifestReader = TJsonReaderFactory<>::Create(LiberaPackageJsonText(manifestBytes));
    if (!FJsonSerializer::Deserialize(manifestReader, manifest) || !manifest)
        return reject(TEXT("GPU executable manifest JSON is invalid"));
    auto version = double{};
    if (!manifest->TryGetNumberField(TEXT("version"), version) || version != 1)
        return reject(TEXT("GPU executable manifest must use version 4"));
    if (manifest->HasField(TEXT("ribbonPrograms")))
        return reject(TEXT("The experimental GPU Ribbon payload is no longer supported"));
    TArray<TSharedPtr<FJsonValue>> snapshots;
    if (!snapshotBytes.empty())
    {
        auto snapshotReader = TJsonReaderFactory<>::Create(LiberaPackageJsonText(snapshotBytes));
        if (!FJsonSerializer::Deserialize(snapshotReader, snapshots) || snapshots.Num() > 16)
            return reject(TEXT("GPU container snapshot JSON is invalid or exceeds 16 entries"));
    }
    auto expectedParticles = TSet<FGuid>{};
    auto expectedFluids = TSet<FGuid>{};
    auto expectedVolumes = TSet<FGuid>{};
    auto allIds = TSet<FGuid>{};
    for (const auto& value : snapshots)
    {
        auto node = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto id = FString{}, kind = FString{};
        auto guid = FGuid{};
        if (!node || !node->TryGetStringField(TEXT("id"), id) ||
            !node->TryGetStringField(TEXT("kind"), kind) || !LiberaIsGpuSnapshotKind(kind) ||
            !FGuid::Parse(id, guid) || !guid.IsValid() || allIds.Contains(guid))
            return reject(TEXT("GPU container snapshot has an invalid, duplicate, or non-GpuParticle node ID"));
        allIds.Add(guid);
        // The node kind classifies (#82); a top-level gpuState marker is the older form.
        auto isFluid = kind == TEXT("Fluid2D");
        const auto isVolume = kind == TEXT("Fluid3D");
        const TSharedPtr<FJsonObject>* gpuState = nullptr;
        if (node->HasField(TEXT("gpuState")))
        {
            if (!node->TryGetObjectField(TEXT("gpuState"), gpuState) || !gpuState->IsValid())
                return reject(TEXT("GPU container snapshot gpuState is not an object"));
            if ((*gpuState)->HasField(TEXT("fluid2D")))
            {
                const auto* marker = (*gpuState)->Values.Find(TEXT("fluid2D"));
                if (!marker || !marker->IsValid() ||
                    !((*marker)->Type == EJson::Object ||
                        ((*marker)->Type == EJson::Boolean && (*marker)->AsBool())))
                    return reject(TEXT("GPU container snapshot has an invalid fluid2D marker"));
                if (isVolume) return reject(TEXT("GPU container snapshot kind does not match its fluid marker"));
                isFluid = true;
            }
            // Fluid 3D (docs/design/fluid-3d.md): always marked by its settings object.
            if ((*gpuState)->HasField(TEXT("fluid3D")))
            {
                const TSharedPtr<FJsonObject>* marker = nullptr;
                if (!isVolume || !(*gpuState)->TryGetObjectField(TEXT("fluid3D"), marker) || !marker->IsValid())
                    return reject(TEXT("GPU container snapshot has an invalid fluid3D marker"));
            }
        }
        if (isVolume)
        {
            expectedVolumes.Add(guid);
            continue;
        }
        (isFluid ? expectedFluids : expectedParticles).Add(guid);
    }
    const auto markedFluids = expectedFluids;
    const TArray<TSharedPtr<FJsonValue>>* programs = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* fluids = nullptr;
    auto emptyFluids = TArray<TSharedPtr<FJsonValue>>{};
    if (!manifest->TryGetArrayField(TEXT("programs"), programs))
        return reject(TEXT("GPU executable manifest is missing its programs array"));
    if (manifest->HasField(TEXT("fluidPrograms")))
    {
        if (!manifest->TryGetArrayField(TEXT("fluidPrograms"), fluids))
            return reject(TEXT("GPU executable manifest fluidPrograms must be an array when present"));
    }
    else
    {
        if (!expectedFluids.IsEmpty())
            return reject(TEXT("GPU snapshots contain Fluid2D nodes but the manifest has no fluidPrograms"));
        fluids = &emptyFluids;
    }
    auto manifestFluidIds = TSet<FGuid>{};
    for (const auto& value : *fluids)
    {
        auto fluid = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto id = FString{};
        auto guid = FGuid{};
        if (!fluid || !fluid->TryGetStringField(TEXT("nodeId"), id) ||
            !FGuid::Parse(id, guid) || !allIds.Contains(guid) || manifestFluidIds.Contains(guid))
            return reject(TEXT("Fluid2D program nodeId is invalid, duplicated, or absent from GPU snapshots"));
        manifestFluidIds.Add(guid);
    }
    if (markedFluids.IsEmpty())
    {
        for (const auto& guid : manifestFluidIds)
        {
            if (!expectedParticles.Remove(guid))
                return reject(TEXT("Fluid2D manifest nodeId is already classified as a particle"));
            expectedFluids.Add(guid);
        }
    }
    else
    {
        if (markedFluids.Num() != manifestFluidIds.Num())
            return reject(TEXT("snapshot gpuState.fluid2D markers do not match Fluid2D manifest entries"));
        for (const auto& guid : manifestFluidIds)
            if (!markedFluids.Contains(guid))
                return reject(TEXT("snapshot gpuState.fluid2D markers do not match Fluid2D manifest entries"));
    }
    if (programs->Num() != expectedParticles.Num() || fluids->Num() != expectedFluids.Num())
    {
        failure = FString::Printf(
            TEXT("GPU manifest/snapshot count mismatch (particles %d/%d, fluids %d/%d)"),
            programs->Num(), expectedParticles.Num(), fluids->Num(), expectedFluids.Num());
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* volumes = nullptr;
    auto emptyVolumes = TArray<TSharedPtr<FJsonValue>>{};
    if (manifest->HasField(TEXT("fluid3DPrograms")))
    {
        if (!manifest->TryGetArrayField(TEXT("fluid3DPrograms"), volumes))
            return reject(TEXT("GPU executable manifest fluid3DPrograms must be an array when present"));
    }
    else
        volumes = &emptyVolumes;
    if (volumes->Num() != expectedVolumes.Num())
        return reject(TEXT("snapshot gpuState.fluid3D markers do not match Fluid3D manifest entries"));
    if (programs->Num() + fluids->Num() + volumes->Num() > 16)
        return reject(TEXT("GPU manifest exceeds the 16-program scope limit"));
    const auto volumeIds = expectedVolumes;
    for (const auto& value : *volumes)
    {
        auto volume = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto id = FString{};
        auto guid = FGuid{};
        const TSharedPtr<FJsonObject>* settings = nullptr;
        TArray<int32> indices;
        liberafx::gpu::Fluid3DSettings parsed;
        if (!volume || !volume->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, guid) ||
            !expectedVolumes.Remove(guid) || !volume->TryGetObjectField(TEXT("settings"), settings) ||
            !LiberaReadFluid3DWorldFieldIndices(volume, indices) ||
            !LiberaReadFluid3DSettings(*settings, indices.IsEmpty() ? nullptr : &indices, parsed))
            return reject(TEXT("Fluid3D program has an invalid ID, settings, or World force lowering"));
        if (volume->Values.Num() != 2 + (volume->HasField(TEXT("worldFieldIndices")) ? 1 : 0) +
            (volume->HasField(TEXT("fieldSource")) ? 1 : 0) + (volume->HasField(TEXT("fieldGrid")) ? 1 : 0))
            return reject(TEXT("Fluid3D program has an unknown field"));
        auto source = FLiberaGpuFieldSource{};
        auto sourceError = FString{};
        if (!LiberaReadGpuFieldSource(volume, source, sourceError))
        {
            failure = TEXT("Fluid3D ") + sourceError;
            return false;
        }
        auto grid = FLiberaGpuFluidField{};
        if (!LiberaReadGpuFluidField(volume, parsed.width, parsed.height, parsed.depth, grid, sourceError))
        {
            failure = TEXT("Fluid3D ") + sourceError;
            return false;
        }
    }
    for (const auto& value : *programs)
    {
        auto program = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto id = FString{};
        auto guid = FGuid{};
        if (!program || !program->TryGetStringField(TEXT("nodeId"), id) ||
            !FGuid::Parse(id, guid) || !expectedParticles.Remove(guid))
            return reject(TEXT("particle program nodeId is invalid, duplicated, or absent from GPU snapshots"));
    }
    for (const auto& value : *fluids)
    {
        auto fluid = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto id = FString{}, material = FString{};
        auto guid = FGuid{};
        const TSharedPtr<FJsonObject>* settings = nullptr;
        const TSharedPtr<FJsonObject>* renderer = nullptr;
        auto sizeScale = double{};
        TArray<int32> worldFieldIndices;
        if (!fluid || !fluid->TryGetStringField(TEXT("nodeId"), id) ||
            !FGuid::Parse(id, guid) || !expectedFluids.Remove(guid) ||
            !fluid->TryGetObjectField(TEXT("settings"), settings) ||
            !LiberaReadFluidWorldFieldIndices(fluid, worldFieldIndices) ||
            !LiberaValidateFluidSettings(*settings, &worldFieldIndices) ||
            !fluid->TryGetObjectField(TEXT("renderer"), renderer) || !renderer->IsValid() ||
            !(*renderer)->TryGetStringField(TEXT("material"), material) ||
            !LiberaFluidMaterialMatches(*settings, material) ||
            !(*renderer)->TryGetNumberField(TEXT("sizeScale"), sizeScale) ||
            !FMath::IsFinite(sizeScale) || sizeScale <= 0 || sizeScale > 10000)
            return reject(TEXT("Fluid2D program has an invalid ID, settings, or renderer"));
        if (fluid->HasField(TEXT("automaticPlane")))
        {
            bool automaticPlane;
            if (!fluid->TryGetBoolField(TEXT("automaticPlane"), automaticPlane))
                return reject(TEXT("Fluid automaticPlane must be a boolean when present"));
        }
        if (fluid->HasField(TEXT("fieldGrid")))
        {
            auto width = 0.0, height = 0.0;
            auto grid = FLiberaGpuFluidField{};
            auto gridError = FString{};
            if (!(*settings)->TryGetNumberField(TEXT("width"), width) || !(*settings)->TryGetNumberField(TEXT("height"), height) ||
                width < 1 || height < 1 || !LiberaReadGpuFluidField(fluid, uint32(width), uint32(height), 1, grid, gridError))
                return reject(*(TEXT("Fluid2D ") + gridError));
        }
    }
    // Local Field: fluids of ancestor scopes this scope reads (resolved through the parent instance at spawn).
    auto ancestorFluids = TSet<FGuid>{}, ancestorVolumes = TSet<FGuid>{};
    if (manifest->HasField(TEXT("ancestorProducers")))
    {
        const TArray<TSharedPtr<FJsonValue>>* ancestors = nullptr;
        if (!manifest->TryGetArrayField(TEXT("ancestorProducers"), ancestors) || ancestors->Num() > 64)
            return reject(TEXT("GPU executable manifest ancestorProducers must be a bounded array"));
        for (const auto& item : *ancestors)
        {
            const auto ancestor = item.IsValid() && item->Type == EJson::Object ? item->AsObject() : nullptr;
            FString id, kind;
            FGuid guid;
            if (!ancestor || !ancestor->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, guid) || !guid.IsValid() ||
                allIds.Contains(guid) || !ancestor->TryGetStringField(TEXT("kind"), kind) ||
                (kind != TEXT("Fluid2D") && kind != TEXT("Fluid3D")))
                return reject(TEXT("GPU executable manifest has an invalid ancestor producer"));
            (kind == TEXT("Fluid3D") ? ancestorVolumes : ancestorFluids).Add(guid);
        }
    }
    for (const auto& value : *programs)
    {
        const auto program = value->AsObject();
        const TSharedPtr<FJsonObject>* delivery = nullptr;
        const TSharedPtr<FJsonObject>* generated = nullptr;
        if (!program || !program->TryGetObjectField(TEXT("delivery"), delivery))
            return reject(TEXT("GPU particle delivery is missing"));
        if (!(*delivery)->HasField(TEXT("generatedResources")))
            continue;
        if (!(*delivery)->TryGetObjectField(TEXT("generatedResources"), generated) || (*generated)->Values.Num() > 64)
            return reject(TEXT("Generated resources must be an object with bounded bindings"));
        for (const auto& binding : (*generated)->Values)
        {
            const auto reference = binding.Value->AsObject();
            FString producerId, output;
            FGuid producer;
            if (!reference || reference->Values.Num() != 2 ||
                !reference->TryGetStringField(TEXT("producerNodeId"), producerId) || !FGuid::Parse(producerId, producer) ||
                !reference->TryGetStringField(TEXT("outputId"), output) ||
                (output == TEXT("VolumeOutput") ? !volumeIds.Contains(producer) && !ancestorVolumes.Contains(producer)
                    : (!manifestFluidIds.Contains(producer) && !ancestorFluids.Contains(producer)) ||
                    (output != TEXT("DyeOutput") && output != TEXT("ColorOutput") && output != TEXT("FieldOutput"))))
                return reject(TEXT("Generated texture producer/output does not match this execution scope"));
        }
    }
    return expectedParticles.IsEmpty() && expectedFluids.IsEmpty()
        ? true : reject(TEXT("GPU container snapshots contain programs missing from the manifest"));
}
}

auto ULiberaSpawnableAsset::ValidatePackage() const -> ELiberaRuntimeResult
{
    return ValidatePackageBuffer(PackageBytes);
}

auto ULiberaSpawnableAsset::SetPackageBytes(TConstArrayView<uint8> bytes) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (bytes.Num() <= 0 || bytes.Num() > MaximumPackageBytes)
        return ELiberaRuntimeResult::InvalidBinary;
    auto result = ValidatePackageBuffer(bytes);
    if (result != ELiberaRuntimeResult::Ok) return result;
    ++PackageRevision;
    PackageBytes.Reset(bytes.Num());
    PackageBytes.Append(bytes.GetData(), bytes.Num());
    return ELiberaRuntimeResult::Ok;
}

#if WITH_EDITOR
void ULiberaSpawnableAsset::PreEditChange(FProperty* propertyAboutToChange)
{
    ++PackageRevision;
    Super::PreEditChange(propertyAboutToChange);
}

void ULiberaSpawnableAsset::PreEditUndo()
{
    ++PackageRevision;
    Super::PreEditUndo();
}

#endif

auto ULiberaSpawnableAsset::ValidatePackageBuffer(TConstArrayView<uint8> bytes) -> ELiberaRuntimeResult
{
    if (bytes.Num() <= 0 || bytes.Num() > MaximumPackageBytes)
        return ELiberaRuntimeResult::InvalidBinary;
    auto package = liberafx::SpawnablePackage{};
    auto result = liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package);
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    // #97: an exported package names the engine its asset references are for (Name.<engine>.lfxp).
    if (!package.targetEngine.empty() && package.targetEngine != "Unreal")
    {
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX: this package was exported for '%s', not Unreal. Import the .unreal.lfxp file the editor wrote."),
            *FString(UTF8_TO_TCHAR(package.targetEngine.c_str())));
        return ELiberaRuntimeResult::UnsupportedBinary;
    }
    auto failure = FString{};
    if (!LiberaValidateFluidScope(package.rootGpuContainersJson, package.rootGpuProgramsJson, failure))
    {
        UE_LOG(LogTemp, Error, TEXT("Libera GPU root scope rejected: %s"), *failure);
        return ELiberaRuntimeResult::InvalidBinary;
    }
    for (const auto& entry : package.templates)
    {
        failure.Reset();
        if (!LiberaValidateFluidScope(entry.gpuContainersJson, entry.gpuProgramsJson, failure))
        {
            UE_LOG(LogTemp, Error, TEXT("Libera GPU template scope rejected: %s"), *failure);
            return ELiberaRuntimeResult::InvalidBinary;
        }
    }
    return ELiberaRuntimeResult::Ok;
}

UObject* ULiberaSpawnableAsset::FindResourceOverride(const FString& identity, ELiberaPackageResourceKind kind) const
{
    check(IsInGameThread());
    const auto* binding = ResourceOverrides.FindByPredicate([&](const auto& entry) {
        return entry.Kind == kind && entry.Identity.Equals(identity, ESearchCase::CaseSensitive);
    });
    return binding ? binding->Asset.Get() : nullptr;
}

bool ULiberaSpawnableAsset::HasUniqueResourceOverride(const FString& identity,
    ELiberaPackageResourceKind kind) const
{
    check(IsInGameThread());
    auto found = false;
    for (const auto& entry : ResourceOverrides)
    {
        if (entry.Kind != kind || !entry.Identity.Equals(identity, ESearchCase::CaseSensitive))
        {
            continue;
        }
        if (found || !entry.Asset)
        {
            return false;
        }
        found = true;
    }
    return true;
}

#if WITH_EDITOR
namespace {
using FLiberaPackageResourceJsonArray = TArray<TSharedPtr<FJsonValue>>;

TSharedPtr<FJsonObject> ReadLiberaPackageResourceObject(const std::vector<std::uint8_t>& bytes)
{
    auto text = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.data()), bytes.size());
    auto root = TSharedPtr<FJsonObject>{};
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(text.Length(), text.Get())), root)
        ? root : nullptr;
}

bool AddLiberaPackageResourceKey(TArray<FLiberaPackageResourceOverride>& keys, const FString& identity,
    ELiberaPackageResourceKind kind)
{
    if (identity.IsEmpty()) return true; // An unassigned source is not an identity.
    if (identity.Len() > 4096) return false;
    if (!keys.ContainsByPredicate([&](const auto& key) {
        return key.Kind == kind && key.Identity.Equals(identity, ESearchCase::CaseSensitive);
    }))
    {
        if (keys.Num() >= 4096) return false;
        auto& key = keys.AddDefaulted_GetRef();
        key.Identity = identity;
        key.Kind = kind;
    }
    return true;
}

bool ReadLiberaPackageResourceDrawKeys(const std::vector<std::uint8_t>& bytes,
    TArray<FLiberaPackageResourceOverride>& keys)
{
    if (bytes.empty()) return true;
    const auto root = ReadLiberaPackageResourceObject(bytes);
    const FLiberaPackageResourceJsonArray* nodes = nullptr;
    auto type = FString{};
    if (!root || !root->TryGetStringField(TEXT("type"), type) || type != TEXT("render_config") ||
        !root->TryGetArrayField(TEXT("nodes"), nodes) || nodes->Num() > 128) return false;
    for (const auto& value : *nodes)
    {
        auto node = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto kind = FString{}, identity = FString{};
        if (!node || !node->TryGetStringField(TEXT("kind"), kind) ||
            (kind != TEXT("model") && kind != TEXT("sprite")) ||
            !node->TryGetStringField(TEXT("assetPath"), identity) ||
            !AddLiberaPackageResourceKey(keys, identity, kind == TEXT("model")
                ? ELiberaPackageResourceKind::Model : ELiberaPackageResourceKind::Texture))
            return false;
        auto hasMaterialZero = false;
        for (auto field : { TEXT("materials"), TEXT("textures") })
        {
            const FLiberaPackageResourceJsonArray* entries = nullptr;
            if (!node->TryGetArrayField(field, entries) || entries->Num() > 256) return false;
            const auto isMaterial = FCString::Strcmp(field, TEXT("materials")) == 0;
            for (const auto& entry : *entries)
            {
                auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                auto slot = double{};
                if (!object || !object->TryGetStringField(TEXT("path"), identity) ||
                    !AddLiberaPackageResourceKey(keys, identity, isMaterial
                        ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                    return false;
                if (isMaterial && object->TryGetNumberField(TEXT("slot"), slot) && slot == 0)
                    hasMaterialZero = true;
            }
        }
        if (kind == TEXT("sprite") && !hasMaterialZero &&
            !AddLiberaPackageResourceKey(keys, TEXT("builtin:sprite"), ELiberaPackageResourceKind::Material))
            return false;
    }
    const FLiberaPackageResourceJsonArray* cpuParticles = nullptr;
    if (root->HasField(TEXT("cpuParticles")) &&
        !root->TryGetArrayField(TEXT("cpuParticles"), cpuParticles))
        return false;
    if (cpuParticles)
    {
        auto cpuVersion = double{};
        if (cpuParticles->Num() > 128 ||
            (!cpuParticles->IsEmpty() && (!root->TryGetNumberField(TEXT("cpuParticleVersion"), cpuVersion) ||
                cpuVersion != 1)))
        {
            return false;
        }
        for (const auto& value : *cpuParticles)
        {
            auto particle = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto identity = FString{}, blendMode = FString{}, particleKind = FString{};
            if (particle && particle->TryGetStringField(TEXT("kind"), particleKind) && particleKind == TEXT("model"))
            {
                // A CPU Model Renderer: its model and the materials and textures of its model draw.
                const TSharedPtr<FJsonObject>* model = nullptr;
                if (!particle->TryGetObjectField(TEXT("model"), model) || !(*model)->TryGetStringField(TEXT("assetPath"), identity) ||
                    !AddLiberaPackageResourceKey(keys, identity, ELiberaPackageResourceKind::Model))
                    return false;
                for (auto field : { TEXT("materials"), TEXT("textures") })
                {
                    const FLiberaPackageResourceJsonArray* entries = nullptr;
                    if (!(*model)->TryGetArrayField(field, entries)) return false;
                    for (const auto& entry : *entries)
                    {
                        auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                        if (!object || !object->TryGetStringField(TEXT("path"), identity) ||
                            !AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                                ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                            return false;
                    }
                }
                // The renderer's Material pin (an Engine Material replacing the model's slots).
                for (auto field : { TEXT("materials"), TEXT("textures") })
                {
                    const FLiberaPackageResourceJsonArray* entries = nullptr;
                    if (!particle->TryGetArrayField(field, entries)) continue;
                    for (const auto& entry : *entries)
                    {
                        auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                        if (!object || !object->TryGetStringField(TEXT("path"), identity)) return false;
                        if (identity.IsEmpty()) continue;
                        if (!AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                                ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                            return false;
                    }
                }
                continue;
            }
            // A CPU Sprite Renderer: its material (an Engine Material's slot and textures; the built-in
            // and procedural materials ship with the plugin).
            auto material = FString{};
            if (!particle || !particle->TryGetStringField(TEXT("material"), material) ||
                !particle->TryGetStringField(TEXT("blendMode"), blendMode) ||
                (blendMode != TEXT("Alpha") && blendMode != TEXT("Additive")))
                return false;
            if (material != TEXT("builtin:engine-material")) continue;
            for (auto field : { TEXT("materials"), TEXT("textures") })
            {
                const FLiberaPackageResourceJsonArray* entries = nullptr;
                if (!particle->TryGetArrayField(field, entries)) continue;
                for (const auto& entry : *entries)
                {
                    auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                    if (!object || !object->TryGetStringField(TEXT("path"), identity)) return false;
                    if (identity.IsEmpty() || identity.StartsWith(TEXT("builtin:"))) continue;
                    if (!AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                            ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                        return false;
                }
            }
        }
    }
    return true;
}

bool ReadLiberaPackageResourceGpuKeys(const std::vector<std::uint8_t>& bytes,
    TArray<FLiberaPackageResourceOverride>& keys)
{
    if (bytes.empty()) return true;
    const auto root = ReadLiberaPackageResourceObject(bytes);
    const FLiberaPackageResourceJsonArray* programs = nullptr;
    const FLiberaPackageResourceJsonArray* fluids = nullptr;
    auto version = double{};
    if (!root || !root->TryGetNumberField(TEXT("version"), version) || version != 1 ||
        root->HasField(TEXT("ribbonPrograms")) ||
        !root->TryGetArrayField(TEXT("programs"), programs) || programs->Num() > 16)
        return false;
    auto emptyFluids = FLiberaPackageResourceJsonArray{};
    if (root->HasField(TEXT("fluidPrograms")))
    {
        if (!root->TryGetArrayField(TEXT("fluidPrograms"), fluids)) return false;
    }
    else
    {
        fluids = &emptyFluids;
    }
    const FLiberaPackageResourceJsonArray* volumes = nullptr;
    if (root->HasField(TEXT("fluid3DPrograms")) && !root->TryGetArrayField(TEXT("fluid3DPrograms"), volumes)) return false;
    if (programs->Num() + fluids->Num() + (volumes ? volumes->Num() : 0) > 16) return false;
    for (const auto& value : *programs)
    {
        auto program = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        const TSharedPtr<FJsonObject>* delivery = nullptr;
        const TSharedPtr<FJsonObject>* paths = nullptr;
        if (!program || !program->TryGetObjectField(TEXT("delivery"), delivery) ||
            !(*delivery)->TryGetObjectField(TEXT("resourceAssetPaths"), paths))
            return false;
        for (const auto& entry : (*paths)->Values)
        {
            auto identity = FString{};
            if (!entry.Value || !entry.Value->TryGetString(identity) ||
                (identity != TEXT("builtin:white") && identity != TEXT("builtin:sceneDepth") &&
                    !AddLiberaPackageResourceKey(keys, identity, ELiberaPackageResourceKind::Texture)))
                return false;
        }
        // A GPU Model Renderer: its model and the materials and textures of its model draw.
        const FLiberaPackageResourceJsonArray* bindings = nullptr;
        if ((*delivery)->TryGetArrayField(TEXT("rendererBindings"), bindings))
        {
            for (const auto& binding : *bindings)
            {
                auto object = binding && binding->Type == EJson::Object ? binding->AsObject() : nullptr;
                auto renderer = FString{}, identity = FString{};
                if (!object || !object->TryGetStringField(TEXT("renderer"), renderer)) continue;
                if (renderer == TEXT("builtin:sprite"))
                {
                    // A GPU Sprite Renderer's Engine Material: its slot and textures.
                    for (auto field : { TEXT("materials"), TEXT("textures") })
                    {
                        const FLiberaPackageResourceJsonArray* entries = nullptr;
                        if (!object->TryGetArrayField(field, entries)) continue;
                        for (const auto& entry : *entries)
                        {
                            auto item = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                            if (!item || !item->TryGetStringField(TEXT("path"), identity)) return false;
                            if (identity.IsEmpty() || identity.StartsWith(TEXT("builtin:"))) continue;
                            if (!AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                                    ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                                return false;
                        }
                    }
                    continue;
                }
                if (renderer != TEXT("builtin:model")) continue;
                const TSharedPtr<FJsonObject>* model = nullptr;
                if (!object->TryGetObjectField(TEXT("model"), model) || !(*model)->TryGetStringField(TEXT("assetPath"), identity) ||
                    !AddLiberaPackageResourceKey(keys, identity, ELiberaPackageResourceKind::Model))
                    return false;
                for (auto field : { TEXT("materials"), TEXT("textures") })
                {
                    const FLiberaPackageResourceJsonArray* entries = nullptr;
                    if (!(*model)->TryGetArrayField(field, entries)) return false;
                    for (const auto& entry : *entries)
                    {
                        auto item = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                        if (!item || !item->TryGetStringField(TEXT("path"), identity) ||
                            !AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                                ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                            return false;
                    }
                }
            }
        }
    }
    for (const auto& value : *fluids)
    {
        auto fluid = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        const TSharedPtr<FJsonObject>* settings = nullptr;
        const TSharedPtr<FJsonObject>* renderer = nullptr;
        FString nodeId, material;
        double sizeScale = 0;
        if (!fluid || !fluid->TryGetStringField(TEXT("nodeId"), nodeId) ||
            !fluid->TryGetObjectField(TEXT("settings"), settings) ||
            !fluid->TryGetObjectField(TEXT("renderer"), renderer) ||
            !(*renderer)->TryGetStringField(TEXT("material"), material) ||
            !LiberaFluidMaterialMatches(*settings, material) ||
            !(*renderer)->TryGetNumberField(TEXT("sizeScale"), sizeScale) ||
            !FMath::IsFinite(sizeScale) || sizeScale <= 0 || sizeScale > 10000)
            return false;
    }
    return true;
}
}

bool ULiberaSpawnableAsset::GetPackageResourceKeys(TArray<FLiberaPackageResourceOverride>& keys, FString& error) const
{
    check(IsInGameThread());
    error.Reset();
    auto package = liberafx::SpawnablePackage{};
    auto candidate = TArray<FLiberaPackageResourceOverride>{};
    auto valid = !PackageBytes.IsEmpty() &&
        liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) == liberafx::Result::Ok &&
        ReadLiberaPackageResourceDrawKeys(package.rootRenderConfiguration, candidate) &&
        ReadLiberaPackageResourceGpuKeys(package.rootGpuProgramsJson, candidate);
    if (valid)
        for (const auto& entry : package.templates)
            if (!ReadLiberaPackageResourceDrawKeys(entry.renderConfiguration, candidate) ||
                !ReadLiberaPackageResourceGpuKeys(entry.gpuProgramsJson, candidate))
            {
                valid = false;
                break;
            }
    if (!valid)
    {
        error = TEXT("Cannot read the embedded renderer resource list. Export a valid .lfxp and reimport it.");
        return false;
    }
    keys = MoveTemp(candidate);
    return true;
}

UClass* ULiberaSpawnableAsset::GetResourceClass(ELiberaPackageResourceKind kind)
{
    switch (kind)
    {
        case ELiberaPackageResourceKind::Model: return UStaticMesh::StaticClass();
        case ELiberaPackageResourceKind::Texture: return UTexture2D::StaticClass();
        case ELiberaPackageResourceKind::Material: return UMaterialInterface::StaticClass();
        default: return nullptr;
    }
}

bool ULiberaSpawnableAsset::SetResourceOverride(const FString& identity, ELiberaPackageResourceKind kind,
    UObject* asset, FString& error)
{
    check(IsInGameThread());
    ++PackageRevision;
    error.Reset();
    auto matches = [&](const auto& key) {
        return key.Kind == kind && key.Identity.Equals(identity, ESearchCase::CaseSensitive);
    };
    auto index = ResourceOverrides.IndexOfByPredicate(matches);
    if (asset)
    {
        auto* expectedClass = GetResourceClass(kind);
        if (!IsValid(asset) || !expectedClass || !asset->IsA(expectedClass) || !asset->IsAsset() ||
            asset->GetOutermost()->HasAnyPackageFlags(PKG_EditorOnly) ||
            !FPackageName::IsValidObjectPath(asset->GetPathName()))
        {
            error = TEXT("Select a persistent Unreal asset of the required type (Static Mesh, Texture2D or Material).");
            return false;
        }
        auto keys = TArray<FLiberaPackageResourceOverride>{};
        if (!GetPackageResourceKeys(keys, error)) return false;
        if (!keys.ContainsByPredicate(matches))
        {
            error = TEXT("This resource is no longer in the package. Clear the override or refresh the inspector after reimport.");
            return false;
        }
        if (index != INDEX_NONE && ResourceOverrides[index].Asset == asset) return true;
        SetFlags(RF_Transactional);
        Modify();
        if (index == INDEX_NONE)
        {
            index = ResourceOverrides.AddDefaulted();
            ResourceOverrides[index].Identity = identity;
            ResourceOverrides[index].Kind = kind;
        }
        ResourceOverrides[index].Asset = asset;
    }
    else if (index != INDEX_NONE)
    {
        SetFlags(RF_Transactional);
        Modify();
        ResourceOverrides.RemoveAt(index);
    }
    return true;
}

void ULiberaSpawnableAsset::GetAssetRegistryTags(FAssetRegistryTagsContext context) const
{
    Super::GetAssetRegistryTags(context);
#if WITH_EDITORONLY_DATA
    if (AssetImportData)
        context.AddTag(FAssetRegistryTag(SourceFileTagName(), AssetImportData->GetSourceData().ToJson(),
            FAssetRegistryTag::TT_Hidden));
#endif
}
#endif

void ULiberaSpawnableAsset::PostLoad()
{
    Super::PostLoad();
#if WITH_EDITORONLY_DATA
    if (!AssetImportData) AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
#endif
}
