#include "LibraSpawnableAsset.h"
#include "LibraSpawnableGpuRibbonManifest.h"
#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "LibraCpuSpriteTopologyPackage.h"
#include "LibraCpuRibbonMaterialContract.h"
#include "Render/LibraPrivateCpuRibbonScene.h"
#include "LibraRibbonMaterialAuthority.h"
#include "LibraRibbonProjectAuthority.h"
#include "Materials/Material.h"

#include "LibraNativeState.h"
#include "LibraFluid2DJson.h"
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
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"

#if LIBRA_WITH_EDITOR_TRANSPORT && WITH_SSL
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#endif

namespace
{
#if WITH_EDITOR
TFunction<bool(const FGuid&, FString&)>& CpuRibbonProjectValidator()
{
    static auto validator = TFunction<bool(const FGuid&, FString&)>{};
    return validator;
}
#endif
FString LibraPackageJsonText(const std::vector<std::uint8_t>& bytes)
{
    if (bytes.empty()) return {};
    auto converted = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.data()), bytes.size());
    return FString(converted.Length(), converted.Get());
}

bool LibraReadFluidNumber(const TSharedPtr<FJsonObject>& object, const TCHAR* name, float& value)
{
    auto number = double{};
    if (!object->TryGetNumberField(name, number) || !FMath::IsFinite(number) ||
        number < -double(MAX_flt) || number > double(MAX_flt)) return false;
    value = static_cast<float>(number);
    return FMath::IsFinite(value);
}

bool LibraReadFluidInteger(const TSharedPtr<FJsonObject>& object, const TCHAR* name,
    uint32 minimum, uint32 maximum, uint32& value)
{
    auto number = double{};
    if (!object->TryGetNumberField(name, number) || !FMath::IsFinite(number) ||
        number < minimum || number > maximum || FMath::FloorToDouble(number) != number) return false;
    value = static_cast<uint32>(number);
    return true;
}

bool LibraValidateFluidSettings(const TSharedPtr<FJsonObject>& object)
{
    using namespace liberafx::gpu;
    auto settings = Fluid2DSettings{};
    if (!LibraReadFluidModelProperties(object, settings))
    {
        return false;
    }
    return LibraReadFluidInteger(object, TEXT("version"), 1, 1, settings.version) &&
        LibraReadFluidInteger(object, TEXT("width"), 8, 1024, settings.width) &&
        LibraReadFluidInteger(object, TEXT("height"), 8, 1024, settings.height) &&
        LibraReadFluidNumber(object, TEXT("domainWidth"), settings.domainWidth) &&
        LibraReadFluidNumber(object, TEXT("domainHeight"), settings.domainHeight) &&
        LibraReadFluidInteger(object, TEXT("pressureIterations"), 1, 128, settings.pressureIterations) &&
        LibraReadFluidNumber(object, TEXT("maximumStep"), settings.maximumStep) &&
        LibraReadFluidInteger(object, TEXT("maximumSubsteps"), 1, 64, settings.maximumSubsteps) &&
        LibraReadFluidNumber(object, TEXT("velocityDissipation"), settings.velocityDissipation) &&
        LibraReadFluidNumber(object, TEXT("densityDissipation"), settings.densityDissipation) &&
        object->TryGetBoolField(TEXT("sourceEnabled"), settings.sourceEnabled) &&
        LibraReadFluidNumber(object, TEXT("sourceX"), settings.sourceX) &&
        LibraReadFluidNumber(object, TEXT("sourceY"), settings.sourceY) &&
        LibraReadFluidNumber(object, TEXT("sourceRadius"), settings.sourceRadius) &&
        LibraReadFluidNumber(object, TEXT("sourceDensity"), settings.sourceDensity) &&
        LibraReadFluidNumber(object, TEXT("sourceVelocityX"), settings.sourceVelocityX) &&
        LibraReadFluidNumber(object, TEXT("sourceVelocityY"), settings.sourceVelocityY) &&
        LibraReadFluidNumber(object, TEXT("buoyancy"), settings.buoyancy) &&
        LibraReadFluidNumber(object, TEXT("colorR"), settings.colorR) &&
        LibraReadFluidNumber(object, TEXT("colorG"), settings.colorG) &&
        LibraReadFluidNumber(object, TEXT("colorB"), settings.colorB) &&
        LibraReadFluidNumber(object, TEXT("colorA"), settings.colorA) &&
        (!object->HasField(TEXT("vorticity")) || LibraReadFluidNumber(object, TEXT("vorticity"), settings.vorticity)) &&
        validFluid2DSettings(settings);
}

bool LibraValidateFluidScope(const std::vector<std::uint8_t>& snapshotBytes,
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
        auto legacyReader = TJsonReaderFactory<>::Create(LibraPackageJsonText(snapshotBytes));
        if (!FJsonSerializer::Deserialize(legacyReader, legacySnapshots))
            return reject(TEXT("legacy GPU container snapshot JSON is invalid"));
        for (const auto& value : legacySnapshots)
        {
            auto node = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
            const TSharedPtr<FJsonObject>* gpuState = nullptr;
            if (node && node->TryGetObjectField(TEXT("gpuState"), gpuState) && gpuState->IsValid() &&
                (*gpuState)->HasField(TEXT("fluid2D")))
                return reject(TEXT("GPU snapshots contain Fluid2D without an executable manifest"));
        }
        return true;
    }
    auto manifest = TSharedPtr<FJsonObject>{};
    auto manifestReader = TJsonReaderFactory<>::Create(LibraPackageJsonText(manifestBytes));
    if (!FJsonSerializer::Deserialize(manifestReader, manifest) || !manifest)
        return reject(TEXT("GPU executable manifest JSON is invalid"));
    auto version = double{};
    if (!manifest->TryGetNumberField(TEXT("version"), version) || (version != 4 && version != 5))
        return reject(TEXT("GPU executable manifest must use version 4 or scoped Ribbon version 5"));
    auto ribbons = TArray<LibraSpawnableGpuRibbon::FReference>{};
    if (!LibraSpawnableGpuRibbon::Read(manifest, static_cast<int32>(version), ribbons, failure))
    {
        return false;
    }
    TArray<TSharedPtr<FJsonValue>> snapshots;
    if (!snapshotBytes.empty())
    {
        auto snapshotReader = TJsonReaderFactory<>::Create(LibraPackageJsonText(snapshotBytes));
        if (!FJsonSerializer::Deserialize(snapshotReader, snapshots) || snapshots.Num() > 16)
            return reject(TEXT("GPU container snapshot JSON is invalid or exceeds 16 entries"));
    }
    auto expectedParticles = TSet<FGuid>{};
    auto expectedFluids = TSet<FGuid>{};
    auto allIds = TSet<FGuid>{};
    for (const auto& value : snapshots)
    {
        auto node = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto id = FString{}, kind = FString{};
        auto guid = FGuid{};
        if (!node || !node->TryGetStringField(TEXT("id"), id) ||
            !node->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("GpuParticle") ||
            !FGuid::Parse(id, guid) || !guid.IsValid() || allIds.Contains(guid))
            return reject(TEXT("GPU container snapshot has an invalid, duplicate, or non-GpuParticle node ID"));
        allIds.Add(guid);
        auto isFluid = false;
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
                isFluid = true;
            }
        }
        (isFluid ? expectedFluids : expectedParticles).Add(guid);
    }
    const auto markedFluids = expectedFluids;
    for (const auto& ribbon : ribbons)
    {
        if (!expectedParticles.Remove(ribbon.SystemId))
        {
            return reject(TEXT("GPU Ribbon prototype must match a unique non-fluid snapshot in this scope"));
        }
    }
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
    if (programs->Num() + fluids->Num() + ribbons.Num() > 16)
        return reject(TEXT("GPU manifest exceeds the 16-program scope limit"));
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
        if (!fluid || !fluid->TryGetStringField(TEXT("nodeId"), id) ||
            !FGuid::Parse(id, guid) || !expectedFluids.Remove(guid) ||
            !fluid->TryGetObjectField(TEXT("settings"), settings) ||
            !LibraValidateFluidSettings(*settings) ||
            !fluid->TryGetObjectField(TEXT("renderer"), renderer) || !renderer->IsValid() ||
            !(*renderer)->TryGetStringField(TEXT("material"), material) ||
            !LibraFluidMaterialMatches(*settings, material) ||
            !(*renderer)->TryGetNumberField(TEXT("sizeScale"), sizeScale) ||
            !FMath::IsFinite(sizeScale) || sizeScale <= 0 || sizeScale > 10000)
            return reject(TEXT("Fluid2D program has an invalid ID, settings, or renderer"));
        if (fluid->HasField(TEXT("automaticPlane")))
        {
            bool automaticPlane;
            if (!fluid->TryGetBoolField(TEXT("automaticPlane"), automaticPlane))
                return reject(TEXT("Fluid automaticPlane must be a boolean when present"));
        }
    }
    for (const auto& value : *programs)
    {
        const auto program = value->AsObject();
        const TSharedPtr<FJsonObject>* delivery = nullptr;
        const TSharedPtr<FJsonObject>* generated = nullptr;
        if (!program || !program->TryGetObjectField(TEXT("unreal"), delivery))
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
                !manifestFluidIds.Contains(producer) || !reference->TryGetStringField(TEXT("outputId"), output) ||
                (output != TEXT("DyeOutput") && output != TEXT("ColorOutput") && output != TEXT("FieldOutput") && output != TEXT("VelocityOutput") && output != TEXT("DensityOutput")))
                return reject(TEXT("Generated texture producer/output does not match this execution scope"));
        }
    }
    return expectedParticles.IsEmpty() && expectedFluids.IsEmpty()
        ? true : reject(TEXT("GPU container snapshots contain programs missing from the manifest"));
}
}

ULibraGpuRibbonCookedAsset* ULibraSpawnableAsset::FindGpuRibbonSource(FGuid containerId, FGuid systemId) const
{
    auto source = static_cast<ULibraGpuRibbonCookedAsset*>(nullptr);
    auto found = false;
    for (const auto& binding : GpuRibbonSources)
    {
        if (binding.ContainerId == containerId && binding.SystemId == systemId)
        {
            if (found)
            {
                return nullptr;
            }
            found = true;
            source = binding.Source.Get();
        }
    }
    return IsValid(source) ? source : nullptr;
}

auto ULibraSpawnableAsset::ValidatePackage() const -> ELibraRuntimeResult
{
    if (bPrivateRibbonColorPreviewOnly)
    {
        return ELibraRuntimeResult::UnsupportedBinary;
    }
    if (IsPrivateCpuRibbonEffect())
    {
        auto package = liberafx::SpawnablePackage{};
        auto entries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
        auto materials = TArray<UMaterialInterface*>{};
        auto error = FString{};
        return LoadPrivateCpuRibbonEffect(package, entries, materials, error)
            ? ELibraRuntimeResult::Ok : ELibraRuntimeResult::InvalidBinary;
    }
    if (PrivateRibbonAuthority)
    {
        auto package = liberafx::SpawnablePackage{};
        auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
        auto* material = static_cast<UMaterialInterface*>(nullptr);
        auto error = FString{};
        return LoadPrivateCpuRibbon(package, descriptor, material, error)
            ? ELibraRuntimeResult::Ok : ELibraRuntimeResult::InvalidBinary;
    }
    return ValidatePackageBuffer(PackageBytes);
}

auto ULibraSpawnableAsset::SetPackageBytes(TConstArrayView<uint8> bytes) -> ELibraRuntimeResult
{
    check(IsInGameThread());
    RevokePrivateCpuRibbonApprovalsFor(this);
    if (bPrivateRibbonColorPreviewOnly)
    {
        return ELibraRuntimeResult::UnsupportedBinary;
    }
    if (bytes.Num() <= 0 || bytes.Num() > MaximumPackageBytes)
        return ELibraRuntimeResult::InvalidBinary;
    auto result = ValidatePackageBuffer(bytes);
    if (result != ELibraRuntimeResult::Ok) return result;
    ++PrivateSpriteTopologyRevision;
    PackageBytes.Reset(bytes.Num());
    PackageBytes.Append(bytes.GetData(), bytes.Num());
    PrivateRibbonAuthority = nullptr;
    PrivateRibbonMaterial = nullptr;
    PrivateRibbonEffectMaterials.Reset();
    PrivateRibbonProjectId.Invalidate();
    PrivateRibbonResourceId.Invalidate();
    PrivateRibbonMaterialStateId.Invalidate();
    PrivateRibbonBinding.Reset();
    PrivateRibbonPackageSha256.Reset();
    PrivateRibbonContract = ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1;
#if WITH_EDITOR
    bPrivateRibbonEditorPreview = false;
#endif
    return ELibraRuntimeResult::Ok;
}

bool ULibraSpawnableAsset::TryComputePrivateRibbonSha256(TConstArrayView<uint8> bytes, FString& digest)
{
    digest.Reset();
#if LIBRA_WITH_EDITOR_TRANSPORT && WITH_SSL
    if (bytes.IsEmpty())
    {
        return false;
    }
    uint8 hash[SHA256_DIGEST_LENGTH]{};
    if (!SHA256(bytes.GetData(), static_cast<size_t>(bytes.Num()), hash))
    {
        return false;
    }
    for (const auto value : hash)
    {
        digest += FString::Printf(TEXT("%02x"), value);
    }
    return true;
#else
    return false;
#endif
}

bool ULibraSpawnableAsset::LoadPrivateCpuRibbon(liberafx::SpawnablePackage& package,
    liberafx::topology::internal::CpuRibbonPackageDescriptor& descriptor,
    UMaterialInterface*& material, FString& error) const
{
    check(IsInGameThread());
    if (bPrivateRibbonColorPreviewOnly || !IsPrivateRibbonAuthorityCurrent(PrivateRibbonMaterial, error) ||
        PackageBytes.IsEmpty() || PrivateRibbonPackageSha256.Len() != 64)
    {
        error = TEXT("CPU Ribbon import authority is missing, invalid or changed.");
        return false;
    }
    auto signature = FString{};
    if (!TryComputePrivateRibbonSha256(PackageBytes, signature) ||
        signature != PrivateRibbonPackageSha256)
    {
        error = TEXT("CPU Ribbon package does not match the authorized import.");
        return false;
    }
    uint8 projectBytes[16]{};
    LibraNodeIdBytes(PrivateRibbonProjectId, projectBytes);
    auto candidate = liberafx::SpawnablePackage{};
    auto candidateDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    const auto status = liberafx::topology::internal::loadCpuRibbonUnrealArtifactPackage(
        PackageBytes.GetData(), PackageBytes.Num(), "Unreal", "unreal.object-path",
        projectBytes, candidate, candidateDescriptor);
    uint8 resourceBytes[16]{};
    LibraNodeIdBytes(PrivateRibbonResourceId, resourceBytes);
    const auto text = FUTF8ToTCHAR(candidateDescriptor.materialBinding.data(),
        static_cast<int32>(candidateDescriptor.materialBinding.size()));
    const auto binding = FString(text.Length(), text.Get());
    if (status != liberafx::Result::Ok ||
        !LibraCpuRibbonContractMatches(candidateDescriptor, PrivateRibbonContract) ||
        FMemory::Memcmp(candidateDescriptor.materialResourceId.data(), resourceBytes, 16) != 0 ||
        binding != PrivateRibbonBinding)
    {
        error = TEXT("CPU Ribbon descriptor does not match the authorized project material.");
        return false;
    }
    auto sharedSpriteMaterial = FString{};
    if (candidateDescriptor.sharedSprite &&
        !LibraValidateCpuRibbonSharedSpriteScene(candidateDescriptor.spriteScene, candidateDescriptor.systemId,
            candidateDescriptor.spriteRendererId, sharedSpriteMaterial, error))
    {
        error = TEXT("CPU Ribbon shared Sprite scene is not the explicitly selected billboard Sprite: ") + error;
        return false;
    }
    package = MoveTemp(candidate);
    descriptor = MoveTemp(candidateDescriptor);
    material = PrivateRibbonMaterial;
    return true;
}

bool ULibraSpawnableAsset::IsPrivateRibbonAuthorityCurrent(UMaterialInterface* material, FString& error) const
{
    check(IsInGameThread());
    if (bPrivateRibbonColorPreviewOnly || !IsValid(PrivateRibbonAuthority) || !IsValid(PrivateRibbonMaterial) ||
        material != PrivateRibbonMaterial ||
        !PrivateRibbonProjectId.IsValid() || !PrivateRibbonResourceId.IsValid() ||
        !PrivateRibbonMaterialStateId.IsValid() ||
        !PrivateRibbonAuthority->Validate(error) ||
        PrivateRibbonAuthority->Contract != PrivateRibbonContract ||
        (PrivateRibbonContract != ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1 &&
         PrivateRibbonContract != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1) ||
        PrivateRibbonAuthority->ProjectId != PrivateRibbonProjectId ||
        PrivateRibbonAuthority->MaterialResourceId != PrivateRibbonResourceId ||
        PrivateRibbonAuthority->Material != PrivateRibbonMaterial ||
        PrivateRibbonAuthority->ObjectPath.ToString() != PrivateRibbonBinding ||
        PrivateRibbonMaterial->GetMaterial()->StateId != PrivateRibbonMaterialStateId)
    {
        error = TEXT("CPU Ribbon import authority is missing, invalid or changed.");
        return false;
    }
    return true;
}

bool ULibraSpawnableAsset::IsPrivateRibbonAuthorizedBy(
    const ULibraRibbonProjectAuthority* authority, FString& error) const
{
    check(IsInGameThread());
    if (IsPrivateCpuRibbonEffect())
    {
        auto materials = TArray<UMaterialInterface*>{};
        for (const auto& entry : PrivateRibbonEffectMaterials)
        {
            materials.Add(entry.Material);
        }
        if (!IsPrivateRibbonEffectAuthorityCurrent(materials, error))
        {
            return false;
        }
        if (!IsValid(authority))
        {
            error = TEXT("A separate CPU Ribbon project authority is required.");
            return false;
        }
        for (const auto& entry : PrivateRibbonEffectMaterials)
        {
            if (entry.Material == nullptr && entry.Authority == nullptr)
            {
                continue;
            }
            if (!authority->AuthorizesCpuDirectMaterial(PrivateRibbonProjectId, entry.ResourceId,
                entry.Authority, error))
            {
                return false;
            }
        }
        return true;
    }
    if (!IsPrivateRibbonAuthorityCurrent(PrivateRibbonMaterial, error))
    {
        return false;
    }
    if (!IsValid(authority))
    {
        error = TEXT("A separate CPU Ribbon project authority is required.");
        return false;
    }
    if (PrivateRibbonContract == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
    {
        return authority->AuthorizesCpuDirectMaterial(PrivateRibbonProjectId, PrivateRibbonResourceId,
            PrivateRibbonAuthority, error);
    }
    return authority->AuthorizesCpu(PrivateRibbonProjectId, PrivateRibbonResourceId, PrivateRibbonAuthority, error);
}

bool ULibraSpawnableAsset::IsPrivateRibbonEffectAuthorityCurrent(
    TConstArrayView<UMaterialInterface*> materials, FString& error) const
{
    check(IsInGameThread());
    if (bPrivateRibbonColorPreviewOnly || PrivateRibbonEffectMaterials.IsEmpty() ||
        PrivateRibbonEffectMaterials.Num() > static_cast<int32>(liberafx::topology::internal::cpuRibbonEffectMaxEntries) ||
        materials.Num() != PrivateRibbonEffectMaterials.Num() || !PrivateRibbonProjectId.IsValid() ||
        PrivateRibbonAuthority != nullptr || PrivateRibbonMaterial != nullptr ||
        PrivateRibbonContract != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
    {
        error = TEXT("CPU Ribbon effect import authority is missing, invalid or changed.");
        return false;
    }
    for (auto index = 0; index < PrivateRibbonEffectMaterials.Num(); ++index)
    {
        const auto& entry = PrivateRibbonEffectMaterials[index];
        if (entry.Material == nullptr && entry.Authority == nullptr && materials[index] == nullptr)
        {
            continue;
        }
        if (!IsValid(entry.Authority) || !IsValid(entry.Material) || materials[index] != entry.Material ||
            !entry.ResourceId.IsValid() || !entry.MaterialStateId.IsValid() ||
            !entry.Authority->Validate(error) ||
            entry.Authority->Contract != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1 ||
            entry.Authority->ProjectId != PrivateRibbonProjectId ||
            entry.Authority->MaterialResourceId != entry.ResourceId ||
            entry.Authority->Material != entry.Material ||
            entry.Authority->ObjectPath.ToString() != entry.Binding ||
            entry.Material->GetMaterial()->StateId != entry.MaterialStateId)
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d material authority is missing, invalid or changed."), index);
            return false;
        }
    }
    return true;
}

// Shared by import and load: every LFRD 18/19 entry must match the approved
// per-entry material snapshot in order, and every shared Sprite scene must be
// the explicitly selected billboard. Nothing is substituted on mismatch.
static bool LibraValidateCpuRibbonEffectEntries(
    const std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>& entries,
    TConstArrayView<FGuid> resources, TConstArrayView<FString> bindings, FString& error)
{
    if (entries.empty() || entries.size() > liberafx::topology::internal::cpuRibbonEffectMaxEntries ||
        entries.size() != static_cast<std::size_t>(resources.Num()) ||
        entries.size() != static_cast<std::size_t>(bindings.Num()))
    {
        error = TEXT("CPU Ribbon effect entry count does not match the approved materials.");
        return false;
    }
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        uint8 resourceBytes[16]{};
        LibraNodeIdBytes(resources[static_cast<int32>(index)], resourceBytes);
        const auto text = FUTF8ToTCHAR(entry.materialBinding.data(), static_cast<int32>(entry.materialBinding.size()));
        const auto contractOk = entry.hasProceduralMaterial
            ? (entry.materialContract == "unreal.cpu-procedural-material-v1" &&
               entry.bindingFormat == "libera.procedural-material")
            : LibraCpuRibbonContractMatches(entry, ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1);
        if ((entry.schemaVersion != 18 && entry.schemaVersion != 19) ||
            entry.schemaVersion != entries.front().schemaVersion ||
            !contractOk ||
            FMemory::Memcmp(entry.materialResourceId.data(), resourceBytes, 16) != 0 ||
            FString(text.Length(), text.Get()) != bindings[static_cast<int32>(index)])
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d does not match its approved material."),
                static_cast<int32>(index));
            return false;
        }
        auto spriteMaterial = FString{};
        if (entry.sharedSprite &&
            !LibraValidateCpuRibbonSharedSpriteScene(entry.spriteScene, entry.systemId,
                entry.spriteRendererId, spriteMaterial, error))
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d shared Sprite is not the selected billboard: %s"),
                static_cast<int32>(index), *error);
            return false;
        }
    }
    return true;
}

bool ULibraSpawnableAsset::LoadPrivateCpuRibbonEffect(liberafx::SpawnablePackage& package,
    std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>& entries,
    TArray<UMaterialInterface*>& materials, FString& error) const
{
    check(IsInGameThread());
    auto current = TArray<UMaterialInterface*>{};
    auto resources = TArray<FGuid>{};
    auto bindings = TArray<FString>{};
    for (const auto& entry : PrivateRibbonEffectMaterials)
    {
        current.Add(entry.Material);
        resources.Add(entry.ResourceId);
        bindings.Add(entry.Binding);
    }
    if (!IsPrivateRibbonEffectAuthorityCurrent(current, error) ||
        PackageBytes.IsEmpty() || PrivateRibbonPackageSha256.Len() != 64)
    {
        error = TEXT("CPU Ribbon effect import authority is missing, invalid or changed.");
        return false;
    }
    auto signature = FString{};
    if (!TryComputePrivateRibbonSha256(PackageBytes, signature) || signature != PrivateRibbonPackageSha256)
    {
        error = TEXT("CPU Ribbon effect package does not match the authorized import.");
        return false;
    }
    uint8 projectBytes[16]{};
    LibraNodeIdBytes(PrivateRibbonProjectId, projectBytes);
    auto candidate = liberafx::SpawnablePackage{};
    auto candidateEntries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
    const auto status = liberafx::topology::internal::loadCpuRibbonUnrealEffectPackage(
        PackageBytes.GetData(), PackageBytes.Num(), "Unreal", "unreal.object-path",
        projectBytes, candidate, candidateEntries);
    if (status != liberafx::Result::Ok)
    {
        error = TEXT("CPU Ribbon effect package was rejected by the runtime reader.");
        return false;
    }
    if (!LibraValidateCpuRibbonEffectEntries(candidateEntries, resources, bindings, error))
    {
        return false;
    }
    package = MoveTemp(candidate);
    entries = std::move(candidateEntries);
    materials = MoveTemp(current);
    return true;
}

#if WITH_EDITOR
void ULibraSpawnableAsset::SetPrivateCpuRibbonProjectValidator(
    TFunction<bool(const FGuid&, FString&)> validator)
{
    check(IsInGameThread());
    RevokeAllPrivateCpuRibbonColorPreviews();
    CpuRibbonProjectValidator() = MoveTemp(validator);
}

bool ULibraSpawnableAsset::LoadPrivateCpuRibbonColorPreview(const FGuid& expectedProject,
    liberafx::SpawnablePackage& package,
    liberafx::topology::internal::CpuRibbonPackageDescriptor& descriptor, FString& error) const
{
    check(IsInGameThread());
    const auto& validateProject = CpuRibbonProjectValidator();
    if (!validateProject || !validateProject(expectedProject, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("CPU Ribbon diagnostic requires the currently registered Unreal project identity.");
        }
        return false;
    }
    auto digest = FString{};
    if (!bPrivateRibbonColorPreviewOnly || !expectedProject.IsValid() || expectedProject != PrivateRibbonProjectId ||
        !PrivateRibbonResourceId.IsValid() ||
        PrivateRibbonContract != ELibraRibbonMaterialContract::None ||
        PackageBytes.IsEmpty() || PrivateRibbonPackageSha256.Len() != 64 ||
        !TryComputePrivateRibbonSha256(PackageBytes, digest) || digest != PrivateRibbonPackageSha256)
    {
        error = TEXT("CPU Ribbon color-only preview requires a matching preview-only diagnostic descriptor and digest.");
        return false;
    }
    uint8 projectBytes[16]{};
    uint8 resourceBytes[16]{};
    LibraNodeIdBytes(expectedProject, projectBytes);
    LibraNodeIdBytes(PrivateRibbonResourceId, resourceBytes);
    auto candidate = liberafx::SpawnablePackage{};
    auto candidateDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    const auto status = liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(
        PackageBytes.GetData(), PackageBytes.Num(), "Unreal", "unreal.object-path",
        projectBytes, candidate, candidateDescriptor);
    const auto text = FUTF8ToTCHAR(candidateDescriptor.materialBinding.data(),
        static_cast<int32>(candidateDescriptor.materialBinding.size()));
    if (status != liberafx::Result::Ok ||
        (candidateDescriptor.schemaVersion != 3 && candidateDescriptor.schemaVersion != 5 &&
         candidateDescriptor.schemaVersion != 7 && candidateDescriptor.schemaVersion != 9 &&
         candidateDescriptor.schemaVersion != 11) ||
        candidateDescriptor.materialContract != "unreal.cpu-pie-vertex-color-diagnostic-v1" ||
        FMemory::Memcmp(candidateDescriptor.materialResourceId.data(), resourceBytes, 16) != 0 ||
        FString(text.Length(), text.Get()) != PrivateRibbonBinding)
    {
        error = TEXT("CPU Ribbon color-only preview descriptor is invalid or belongs to another project.");
        return false;
    }
    package = MoveTemp(candidate);
    descriptor = MoveTemp(candidateDescriptor);
    return true;
}

void ULibraSpawnableAsset::PreEditChange(FProperty* propertyAboutToChange)
{
    ++PrivateSpriteTopologyRevision;
    RevokePrivateCpuRibbonApprovalsFor(this);
    Super::PreEditChange(propertyAboutToChange);
}

void ULibraSpawnableAsset::PreEditUndo()
{
    ++PrivateSpriteTopologyRevision;
    RevokePrivateCpuRibbonApprovalsFor(this);
    Super::PreEditUndo();
}

bool ULibraSpawnableAsset::SetPrivateCpuRibbon(TConstArrayView<uint8> bytes,
    const FGuid& expectedProject, const FString& expectedSha256,
    ELibraRibbonMaterialContract expectedContract, ULibraRibbonMaterialAuthority& authority, FString& error)
{
    check(IsInGameThread());
    ++PrivateSpriteTopologyRevision;
    RevokePrivateCpuRibbonApprovalsFor(this);
    if (bPrivateRibbonColorPreviewOnly || bytes.IsEmpty() || bytes.Num() > MaximumPackageBytes || !expectedProject.IsValid() ||
        authority.ProjectId != expectedProject || !authority.Validate(error) ||
        authority.Contract != expectedContract ||
        (expectedContract != ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1 &&
         expectedContract != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1) ||
        expectedSha256.Len() != 64)
    {
        error = TEXT("CPU Ribbon import authority or project is invalid.");
        return false;
    }
    auto signature = FString{};
    if (!TryComputePrivateRibbonSha256(bytes, signature) || signature != expectedSha256)
    {
        error = TEXT("CPU Ribbon companion package digest does not match.");
        return false;
    }
    uint8 projectBytes[16]{};
    LibraNodeIdBytes(expectedProject, projectBytes);
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    const auto status = liberafx::topology::internal::loadCpuRibbonUnrealArtifactPackage(
        bytes.GetData(), bytes.Num(), "Unreal", "unreal.object-path", projectBytes, package, descriptor);
    uint8 resourceBytes[16]{};
    LibraNodeIdBytes(authority.MaterialResourceId, resourceBytes);
    const auto text = FUTF8ToTCHAR(descriptor.materialBinding.data(),
        static_cast<int32>(descriptor.materialBinding.size()));
    const auto binding = FString(text.Length(), text.Get());
    if (status != liberafx::Result::Ok ||
        !LibraCpuRibbonContractMatches(descriptor, expectedContract) ||
        FMemory::Memcmp(descriptor.materialResourceId.data(), resourceBytes, 16) != 0 ||
        binding != authority.ObjectPath.ToString())
    {
        error = TEXT("CPU Ribbon descriptor does not match the approved material authority.");
        return false;
    }
    auto sharedSpriteMaterial = FString{};
    if (descriptor.sharedSprite &&
        !LibraValidateCpuRibbonSharedSpriteScene(descriptor.spriteScene, descriptor.systemId,
            descriptor.spriteRendererId, sharedSpriteMaterial, error))
    {
        error = TEXT("CPU Ribbon shared Sprite scene is not the explicitly selected billboard Sprite: ") + error;
        return false;
    }
    PackageBytes.Reset(bytes.Num());
    PackageBytes.Append(bytes.GetData(), bytes.Num());
    PrivateRibbonAuthority = &authority;
    PrivateRibbonMaterial = authority.Material;
    PrivateRibbonEffectMaterials.Reset();
    PrivateRibbonProjectId = expectedProject;
    PrivateRibbonResourceId = authority.MaterialResourceId;
    PrivateRibbonMaterialStateId = authority.Material->GetMaterial()->StateId;
    PrivateRibbonBinding = binding;
    PrivateRibbonPackageSha256 = expectedSha256;
    PrivateRibbonContract = expectedContract;
    return true;
}

bool ULibraSpawnableAsset::SetPrivateCpuRibbonColorPreview(TConstArrayView<uint8> bytes,
    const FGuid& expectedProject, const FGuid& expectedResource, const FString& expectedBinding,
    const FString& expectedSha256, FString& error)
{
    check(IsInGameThread());
    ++PrivateSpriteTopologyRevision;
    RevokePrivateCpuRibbonApprovalsFor(this);
    if ((!PackageBytes.IsEmpty() && !bPrivateRibbonColorPreviewOnly) || bytes.IsEmpty() ||
        bytes.Num() > MaximumPackageBytes || !expectedProject.IsValid() || !expectedResource.IsValid() ||
        expectedBinding.IsEmpty() || expectedSha256.Len() != 64)
    {
        error = TEXT("CPU Ribbon preview import is invalid or cannot replace a non-preview asset.");
        return false;
    }
    auto digest = FString{};
    if (!TryComputePrivateRibbonSha256(bytes, digest) || digest != expectedSha256)
    {
        error = TEXT("CPU Ribbon preview companion digest mismatch.");
        return false;
    }
    uint8 projectBytes[16]{}, resourceBytes[16]{};
    LibraNodeIdBytes(expectedProject, projectBytes);
    LibraNodeIdBytes(expectedResource, resourceBytes);
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    const auto status = liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(
        bytes.GetData(), bytes.Num(), "Unreal", "unreal.object-path", projectBytes, package, descriptor);
    const auto text = FUTF8ToTCHAR(descriptor.materialBinding.data(),
        static_cast<int32>(descriptor.materialBinding.size()));
    if (status != liberafx::Result::Ok ||
        (descriptor.schemaVersion != 3 && descriptor.schemaVersion != 5 &&
         descriptor.schemaVersion != 7 && descriptor.schemaVersion != 9 && descriptor.schemaVersion != 11) ||
        descriptor.materialContract != "unreal.cpu-pie-vertex-color-diagnostic-v1" ||
        FMemory::Memcmp(descriptor.materialResourceId.data(), resourceBytes, 16) != 0 ||
        FString(text.Length(), text.Get()) != expectedBinding)
    {
        error = TEXT("CPU Ribbon preview descriptor does not match the project and companion.");
        return false;
    }
    PackageBytes.Reset(bytes.Num());
    PackageBytes.Append(bytes.GetData(), bytes.Num());
    PrivateRibbonAuthority = nullptr;
    PrivateRibbonMaterial = nullptr;
    PrivateRibbonEffectMaterials.Reset();
    PrivateRibbonProjectId = expectedProject;
    PrivateRibbonResourceId = expectedResource;
    PrivateRibbonMaterialStateId.Invalidate();
    PrivateRibbonBinding = expectedBinding;
    PrivateRibbonPackageSha256 = expectedSha256;
    PrivateRibbonContract = ELibraRibbonMaterialContract::None;
    bPrivateRibbonColorPreviewOnly = true;
    return true;
}
#endif

#if WITH_EDITOR
bool ULibraSpawnableAsset::SetPrivateCpuRibbonEffect(TConstArrayView<uint8> bytes,
    const FGuid& expectedProject, const FString& expectedSha256,
    TConstArrayView<ULibraRibbonMaterialAuthority*> authorities, FString& error)
{
    check(IsInGameThread());
    ++PrivateSpriteTopologyRevision;
    RevokePrivateCpuRibbonApprovalsFor(this);
    if (bPrivateRibbonColorPreviewOnly || bytes.IsEmpty() || bytes.Num() > MaximumPackageBytes ||
        !expectedProject.IsValid() || expectedSha256.Len() != 64 || authorities.IsEmpty() ||
        authorities.Num() > static_cast<int32>(liberafx::topology::internal::cpuRibbonEffectMaxEntries))
    {
        error = TEXT("CPU Ribbon effect import authority or project is invalid.");
        return false;
    }
    auto resources = TArray<FGuid>{};
    auto bindings = TArray<FString>{};
    for (auto index = 0; index < authorities.Num(); ++index)
    {
        auto* authority = authorities[index];
        if (!IsValid(authority) || authority->ProjectId != expectedProject || !authority->Validate(error) ||
            authority->Contract != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d material authority is invalid."), index);
            return false;
        }
        resources.Add(authority->MaterialResourceId);
        bindings.Add(authority->ObjectPath.ToString());
    }
    auto signature = FString{};
    if (!TryComputePrivateRibbonSha256(bytes, signature) || signature != expectedSha256)
    {
        error = TEXT("CPU Ribbon effect companion package digest does not match.");
        return false;
    }
    uint8 projectBytes[16]{};
    LibraNodeIdBytes(expectedProject, projectBytes);
    auto package = liberafx::SpawnablePackage{};
    auto entries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
    const auto status = liberafx::topology::internal::loadCpuRibbonUnrealEffectPackage(
        bytes.GetData(), bytes.Num(), "Unreal", "unreal.object-path", projectBytes, package, entries);
    if (status != liberafx::Result::Ok)
    {
        error = TEXT("CPU Ribbon effect package was rejected by the runtime reader.");
        return false;
    }
    if (!LibraValidateCpuRibbonEffectEntries(entries, resources, bindings, error))
    {
        return false;
    }
    auto stored = TArray<FLibraPrivateCpuRibbonEffectMaterial>{};
    for (auto index = 0; index < authorities.Num(); ++index)
    {
        auto& entry = stored.AddDefaulted_GetRef();
        entry.Authority = authorities[index];
        entry.Material = authorities[index]->Material;
        entry.ResourceId = authorities[index]->MaterialResourceId;
        entry.MaterialStateId = authorities[index]->Material->GetMaterial()->StateId;
        entry.Binding = bindings[index];
    }
    PackageBytes.Reset(bytes.Num());
    PackageBytes.Append(bytes.GetData(), bytes.Num());
    PrivateRibbonAuthority = nullptr;
    PrivateRibbonMaterial = nullptr;
    PrivateRibbonEffectMaterials = MoveTemp(stored);
    PrivateRibbonProjectId = expectedProject;
    PrivateRibbonResourceId.Invalidate();
    PrivateRibbonMaterialStateId.Invalidate();
    PrivateRibbonBinding.Reset();
    PrivateRibbonPackageSha256 = expectedSha256;
    PrivateRibbonContract = ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
    bPrivateRibbonEditorPreview = false;
    return true;
}

ELibraRuntimeResult ULibraSpawnableAsset::SetPrivateCpuRibbonEditorPreviewBytes(TConstArrayView<uint8> bytes)
{
    check(IsInGameThread());
    RevokePrivateCpuRibbonApprovalsFor(this);
    if (bPrivateRibbonColorPreviewOnly)
    {
        return ELibraRuntimeResult::UnsupportedBinary;
    }
    if (bytes.Num() <= 0 || bytes.Num() > MaximumPackageBytes)
    {
        return ELibraRuntimeResult::InvalidBinary;
    }
    auto package = liberafx::SpawnablePackage{};
    auto entries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
    const auto status = liberafx::topology::internal::loadCpuRibbonEditorPreviewEffectPackage(
        bytes.GetData(), bytes.Num(), package, entries);
    if (status != liberafx::Result::Ok)
    {
        return ToLibraResult(status);
    }
    ++PrivateSpriteTopologyRevision;
    PackageBytes.Reset(bytes.Num());
    PackageBytes.Append(bytes.GetData(), bytes.Num());
    PrivateRibbonAuthority = nullptr;
    PrivateRibbonMaterial = nullptr;
    PrivateRibbonEffectMaterials.Reset();
    PrivateRibbonProjectId.Invalidate();
    PrivateRibbonResourceId.Invalidate();
    PrivateRibbonMaterialStateId.Invalidate();
    PrivateRibbonBinding.Reset();
    PrivateRibbonPackageSha256.Reset();
    PrivateRibbonContract = ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
    bPrivateRibbonEditorPreview = true;
    return ELibraRuntimeResult::Ok;
}

bool ULibraSpawnableAsset::LoadPrivateCpuRibbonEditorPreviewEffect(liberafx::SpawnablePackage& package,
    std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>& entries,
    TArray<UMaterialInterface*>& materials, FString& error) const
{
    check(IsInGameThread());
    if (!bPrivateRibbonEditorPreview || bPrivateRibbonColorPreviewOnly || PackageBytes.IsEmpty())
    {
        error = TEXT("EditorPreview CPU Ribbon package is not loaded.");
        return false;
    }
    auto candidate = liberafx::SpawnablePackage{};
    auto candidateEntries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
    const auto status = liberafx::topology::internal::loadCpuRibbonEditorPreviewEffectPackage(
        PackageBytes.GetData(), PackageBytes.Num(), candidate, candidateEntries);
    if (status != liberafx::Result::Ok || candidateEntries.empty())
    {
        error = TEXT("EditorPreview CPU Ribbon package was rejected by the runtime reader.");
        return false;
    }
    auto* defaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
    if (!defaultMaterial)
    {
        error = TEXT("Default surface material is unavailable for EditorPreview CPU Ribbon.");
        return false;
    }
    materials.Reset(static_cast<int32>(candidateEntries.size()));
    for (std::size_t index = 0; index < candidateEntries.size(); ++index)
    {
        materials.Add(defaultMaterial);
    }
    package = MoveTemp(candidate);
    entries = std::move(candidateEntries);
    return true;
}
#endif

auto ULibraSpawnableAsset::ValidatePackageBuffer(TConstArrayView<uint8> bytes) -> ELibraRuntimeResult
{
    if (bytes.Num() <= 0 || bytes.Num() > MaximumPackageBytes)
        return ELibraRuntimeResult::InvalidBinary;
    auto package = liberafx::SpawnablePackage{};
    if (bytes.Num() >= 6 && FMemory::Memcmp(bytes.GetData(), "LFXP", 4) == 0 &&
        bytes[4] == 16 && bytes[5] == 0)
    {
        auto descriptor = liberafx::topology::internal::CpuSpriteTopologyDescriptor{};
        auto error = FString{};
        return LibraReadCpuSpriteTopologyPackage(bytes, package, descriptor, error)
            ? ELibraRuntimeResult::Ok : ELibraRuntimeResult::InvalidBinary;
    }
    auto result = liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package);
    if (result != liberafx::Result::Ok) return ToLibraResult(result);
    auto failure = FString{};
    if (!LibraValidateFluidScope(package.rootGpuContainersJson, package.rootGpuProgramsJson, failure))
    {
        UE_LOG(LogTemp, Error, TEXT("Libra GPU root scope rejected: %s"), *failure);
        return ELibraRuntimeResult::InvalidBinary;
    }
    for (const auto& entry : package.templates)
    {
        failure.Reset();
        if (!LibraValidateFluidScope(entry.gpuContainersJson, entry.gpuProgramsJson, failure))
        {
            UE_LOG(LogTemp, Error, TEXT("Libra GPU template scope rejected: %s"), *failure);
            return ELibraRuntimeResult::InvalidBinary;
        }
    }
    return ELibraRuntimeResult::Ok;
}

UObject* ULibraSpawnableAsset::FindResourceOverride(const FString& identity, ELibraPackageResourceKind kind) const
{
    check(IsInGameThread());
    const auto* binding = ResourceOverrides.FindByPredicate([&](const auto& entry) {
        return entry.Kind == kind && entry.Identity.Equals(identity, ESearchCase::CaseSensitive);
    });
    return binding ? binding->Asset.Get() : nullptr;
}

bool ULibraSpawnableAsset::HasUniqueResourceOverride(const FString& identity,
    ELibraPackageResourceKind kind) const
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
using FLibraPackageResourceJsonArray = TArray<TSharedPtr<FJsonValue>>;

TSharedPtr<FJsonObject> ReadLibraPackageResourceObject(const std::vector<std::uint8_t>& bytes)
{
    auto text = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.data()), bytes.size());
    auto root = TSharedPtr<FJsonObject>{};
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(text.Length(), text.Get())), root)
        ? root : nullptr;
}

bool AddLibraPackageResourceKey(TArray<FLibraPackageResourceOverride>& keys, const FString& identity,
    ELibraPackageResourceKind kind)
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

bool ReadLibraPackageResourceDrawKeys(const std::vector<std::uint8_t>& bytes,
    TArray<FLibraPackageResourceOverride>& keys, bool privateSpriteTopology = false)
{
    if (bytes.empty()) return true;
    const auto root = ReadLibraPackageResourceObject(bytes);
    const FLibraPackageResourceJsonArray* nodes = nullptr;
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
            !AddLibraPackageResourceKey(keys, identity, kind == TEXT("model")
                ? ELibraPackageResourceKind::Model : ELibraPackageResourceKind::Texture))
            return false;
        auto hasMaterialZero = false;
        for (auto field : { TEXT("materials"), TEXT("textures") })
        {
            const FLibraPackageResourceJsonArray* entries = nullptr;
            if (!node->TryGetArrayField(field, entries) || entries->Num() > 256) return false;
            const auto isMaterial = FCString::Strcmp(field, TEXT("materials")) == 0;
            for (const auto& entry : *entries)
            {
                auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                auto slot = double{};
                if (!object || !object->TryGetStringField(TEXT("path"), identity) ||
                    !AddLibraPackageResourceKey(keys, identity, isMaterial
                        ? ELibraPackageResourceKind::Material : ELibraPackageResourceKind::Texture))
                    return false;
                if (isMaterial && object->TryGetNumberField(TEXT("slot"), slot) && slot == 0)
                    hasMaterialZero = true;
            }
        }
        if (kind == TEXT("sprite") && !hasMaterialZero &&
            !AddLibraPackageResourceKey(keys, TEXT("builtin:sprite"), ELibraPackageResourceKind::Material))
            return false;
    }
    const FLibraPackageResourceJsonArray* cpuParticles = nullptr;
    if (root->HasField(TEXT("cpuParticles")) &&
        !root->TryGetArrayField(TEXT("cpuParticles"), cpuParticles))
        return false;
    if (cpuParticles)
    {
        auto cpuVersion = double{};
        if (cpuParticles->Num() > 128 ||
            (!cpuParticles->IsEmpty() && (!root->TryGetNumberField(TEXT("cpuParticleVersion"), cpuVersion) ||
                (cpuVersion != 1 && cpuVersion != 2 && cpuVersion != 3 && cpuVersion != 4 &&
                 cpuVersion != 5 && !(privateSpriteTopology && cpuVersion == 7)))))
        {
            return false;
        }
        for (const auto& value : *cpuParticles)
        {
            auto particle = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto identity = FString{}, blendMode = FString{};
            if (!particle || !particle->TryGetStringField(TEXT("assetPath"), identity) ||
                !particle->TryGetStringField(TEXT("blendMode"), blendMode) ||
                (blendMode != TEXT("Alpha") && blendMode != TEXT("Additive")) ||
                (identity != TEXT("builtin:white") && identity != TEXT("builtin:radial-glow") &&
                 identity != TEXT("builtin:procedural-material") && identity != TEXT("builtin:procedural-texture") &&
                    !AddLibraPackageResourceKey(keys, identity, ELibraPackageResourceKind::Texture)))
            {
                return false;
            }
            const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
            auto hasCustomMaterial = false;
            if (particle->TryGetArrayField(TEXT("materials"), materials) && materials && !materials->IsEmpty())
            {
                for (const auto& matVal : *materials)
                {
                    auto matObj = matVal.IsValid() && matVal->Type == EJson::Object ? matVal->AsObject() : nullptr;
                    auto matPath = FString{};
                    if (matObj && matObj->TryGetStringField(TEXT("path"), matPath) && !matPath.IsEmpty())
                    {
                        if (!AddLibraPackageResourceKey(keys, matPath, ELibraPackageResourceKind::Material))
                            return false;
                        hasCustomMaterial = true;
                    }
                }
            }
            if (!hasCustomMaterial)
            {
                const auto* materialIdentity = blendMode == TEXT("Additive")
                    ? TEXT("builtin:cpu-particle-additive") : TEXT("builtin:cpu-particle-alpha");
                if (!AddLibraPackageResourceKey(keys, materialIdentity, ELibraPackageResourceKind::Material))
                {
                    return false;
                }
            }
        }
    }
    return true;
}

bool ReadLibraPackageResourceGpuKeys(const std::vector<std::uint8_t>& bytes,
    TArray<FLibraPackageResourceOverride>& keys)
{
    if (bytes.empty()) return true;
    const auto root = ReadLibraPackageResourceObject(bytes);
    const FLibraPackageResourceJsonArray* programs = nullptr;
    const FLibraPackageResourceJsonArray* fluids = nullptr;
    auto version = double{};
    if (!root || !root->TryGetNumberField(TEXT("version"), version) || (version != 4 && version != 5) ||
        !root->TryGetArrayField(TEXT("programs"), programs) || programs->Num() > 16)
        return false;
    auto ribbons = TArray<LibraSpawnableGpuRibbon::FReference>{};
    auto error = FString{};
    if (!LibraSpawnableGpuRibbon::Read(root, static_cast<int32>(version), ribbons, error))
    {
        return false;
    }
    auto emptyFluids = FLibraPackageResourceJsonArray{};
    if (root->HasField(TEXT("fluidPrograms")))
    {
        if (!root->TryGetArrayField(TEXT("fluidPrograms"), fluids)) return false;
    }
    else
    {
        fluids = &emptyFluids;
    }
    if (programs->Num() + fluids->Num() + ribbons.Num() > 16) return false;
    // Ribbon material dependencies are owned by the exact prototype and its
    // existing authority, not mutable parent-package texture/material overrides.
    for (const auto& value : *programs)
    {
        auto program = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        const TSharedPtr<FJsonObject>* delivery = nullptr;
        const TSharedPtr<FJsonObject>* paths = nullptr;
        if (!program || !program->TryGetObjectField(TEXT("unreal"), delivery) ||
            !(*delivery)->TryGetObjectField(TEXT("resourceAssetPaths"), paths))
            return false;
        for (const auto& entry : (*paths)->Values)
        {
            auto identity = FString{};
            if (!entry.Value || !entry.Value->TryGetString(identity) ||
                (identity != TEXT("builtin:white") &&
                    !AddLibraPackageResourceKey(keys, identity, ELibraPackageResourceKind::Texture)))
                return false;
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
            !LibraFluidMaterialMatches(*settings, material) ||
            !(*renderer)->TryGetNumberField(TEXT("sizeScale"), sizeScale) ||
            !FMath::IsFinite(sizeScale) || sizeScale <= 0 || sizeScale > 10000)
            return false;
    }
    return true;
}
}

bool ULibraSpawnableAsset::GetPackageResourceKeys(TArray<FLibraPackageResourceOverride>& keys, FString& error) const
{
    check(IsInGameThread());
    error.Reset();
    auto package = liberafx::SpawnablePackage{};
    auto candidate = TArray<FLibraPackageResourceOverride>{};
    if (PrivateRibbonAuthority && !bPrivateRibbonColorPreviewOnly)
    {
        // LFRD 16 and LFRD 17 bit 3 (Spawnable): the Ribbon material is fixed
        // by its approved authority, so
        // only the shared Sprite's material is listed: its own slot-0 Unreal
        // material, or the builtin CPU Sprite material. It resolves through
        // the normal Component binding or this override.
        auto ribbonDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
        auto* ribbonMaterial = static_cast<UMaterialInterface*>(nullptr);
        auto ribbonError = FString{};
        if (LoadPrivateCpuRibbon(package, ribbonDescriptor, ribbonMaterial, ribbonError) &&
            ribbonDescriptor.sharedSprite)
        {
            const auto scene = std::vector<std::uint8_t>(ribbonDescriptor.spriteScene.begin(),
                ribbonDescriptor.spriteScene.end());
            if (!ReadLibraPackageResourceDrawKeys(scene, candidate, true))
            {
                error = TEXT("Cannot read the shared CPU Sprite resource list. Export a valid .lfxp and reimport it.");
                return false;
            }
            keys = MoveTemp(candidate);
            return true;
        }
        package = liberafx::SpawnablePackage{};
    }
    if (IsPrivateCpuRibbonEffect() && !bPrivateRibbonColorPreviewOnly)
    {
        // LFRD 18/19: list every shared Sprite's material across all CPU
        // entries so the asset details and ResourceOverrides keep hard cook
        // references for shared Sprite materials just like LFRD 16/17.
        auto effectEntries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
        auto effectMaterials = TArray<UMaterialInterface*>{};
        auto effectError = FString{};
        if (!LoadPrivateCpuRibbonEffect(package, effectEntries, effectMaterials, effectError))
        {
            error = effectError.IsEmpty()
                ? TEXT("Cannot read the CPU Ribbon effect resource list. Export a valid .lfxp and reimport it.")
                : effectError;
            return false;
        }
        for (const auto& entry : effectEntries)
        {
            if (!entry.sharedSprite)
            {
                continue;
            }
            const auto scene = std::vector<std::uint8_t>(entry.spriteScene.begin(),
                entry.spriteScene.end());
            if (!ReadLibraPackageResourceDrawKeys(scene, candidate, true))
            {
                error = TEXT("Cannot read a shared CPU Sprite resource list in the CPU Ribbon effect. Export a valid .lfxp and reimport it.");
                return false;
            }
        }
        keys = MoveTemp(candidate);
        return true;
    }
    const auto privateSprite = PackageBytes.Num() >= 6 &&
        FMemory::Memcmp(PackageBytes.GetData(), "LFXP", 4) == 0 &&
        PackageBytes[4] == 16 && PackageBytes[5] == 0;
    auto descriptor = liberafx::topology::internal::CpuSpriteTopologyDescriptor{};
    auto valid = !PackageBytes.IsEmpty() &&
        (privateSprite ? LibraReadCpuSpriteTopologyPackage(PackageBytes, package, descriptor, error) :
            liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) == liberafx::Result::Ok) &&
        ReadLibraPackageResourceDrawKeys(package.rootRenderConfiguration, candidate, privateSprite) &&
        ReadLibraPackageResourceGpuKeys(package.rootGpuProgramsJson, candidate);
    if (valid)
        for (const auto& entry : package.templates)
            if (!ReadLibraPackageResourceDrawKeys(entry.renderConfiguration, candidate) ||
                !ReadLibraPackageResourceGpuKeys(entry.gpuProgramsJson, candidate))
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

UClass* ULibraSpawnableAsset::GetResourceClass(ELibraPackageResourceKind kind)
{
    switch (kind)
    {
        case ELibraPackageResourceKind::Model: return UStaticMesh::StaticClass();
        case ELibraPackageResourceKind::Texture: return UTexture2D::StaticClass();
        case ELibraPackageResourceKind::Material: return UMaterialInterface::StaticClass();
        default: return nullptr;
    }
}

bool ULibraSpawnableAsset::SetResourceOverride(const FString& identity, ELibraPackageResourceKind kind,
    UObject* asset, FString& error)
{
    check(IsInGameThread());
    ++PrivateSpriteTopologyRevision;
    RevokePrivateCpuRibbonApprovalsFor(this);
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
        auto keys = TArray<FLibraPackageResourceOverride>{};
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

void ULibraSpawnableAsset::GetAssetRegistryTags(FAssetRegistryTagsContext context) const
{
    Super::GetAssetRegistryTags(context);
#if WITH_EDITORONLY_DATA
    if (AssetImportData)
        context.AddTag(FAssetRegistryTag(SourceFileTagName(), AssetImportData->GetSourceData().ToJson(),
            FAssetRegistryTag::TT_Hidden));
#endif
}
#endif

void ULibraSpawnableAsset::PostLoad()
{
    Super::PostLoad();
#if WITH_EDITORONLY_DATA
    if (!AssetImportData) AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
#endif
}
