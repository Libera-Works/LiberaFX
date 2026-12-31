#include "LiberaSpawnableAsset.h"
#include "LiberaPackageDependencies.h"
#include "LiberaEditorServices.h"
#include "LiberaLibraryAsset.h"
#include "LiberaLibraryBinding.h"
#include "LiberaMadeTexture.h"
#include "Engine/Texture2D.h"
#include "Misc/SecureHash.h"
#include "Materials/Material.h"

#include "LiberaNativeState.h"
#include "Gpu/LiberaGpuEffectAsset.h"
#if WITH_EDITOR
#include "EditorFramework/AssetImportData.h"
#include "UObject/AssetRegistryTagsContext.h"
#endif
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

namespace
{
// A scope's GPU work read by Core (liberafx::gpu_payload::readGpuPayload), as the runtime will read it at play.
liberafx::Result LiberaReadGpuScope(const std::vector<std::uint8_t>& gpu, const std::vector<std::uint8_t>& renderConfiguration,
    liberafx::gpu_payload::ScopePayload& payload, FString& failure)
{
    auto error = liberafx::draw::DescribeError{};
    const auto scope = liberafx::gpu_payload::ScopeSource{gpu.data(), gpu.size(), renderConfiguration.data(), renderConfiguration.size()};
    const auto result = liberafx::gpu_payload::readGpuPayload(scope, payload, &error);
    if (result != liberafx::Result::Ok) failure = UTF8_TO_TCHAR(error.message.c_str());
    return result;
}
}

auto ULiberaSpawnableAsset::ValidatePackage() const -> ELiberaRuntimeResult
{
    return ValidatePackageBuffer(PackageBytes);
}

bool ULiberaSpawnableAsset::TellOnce(const FString& text)
{
    check(IsInGameThread());
    auto known = false;
    Told.Add(text, &known);
    return !known;
}

void ULiberaSpawnableAsset::HoldPlans(std::shared_ptr<const liberafx::host::EffectPlan> own,
    std::shared_ptr<const liberafx::host::EffectPlan> bound)
{
    check(IsInGameThread());
    OwnPlan = std::move(own);
    BoundPlan = std::move(bound);
}

auto ULiberaSpawnableAsset::SetPackageBytes(TConstArrayView<uint8> bytes) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (bytes.Num() <= 0 || bytes.Num() > MaximumPackageBytes)
        return ELiberaRuntimeResult::InvalidBinary;
    auto result = ValidatePackageBuffer(bytes);
    if (result != ELiberaRuntimeResult::Ok) return result;
    ++PackageRevision;
    HoldPlans(nullptr, nullptr);
    PackageBytes.Reset(bytes.Num());
    PackageBytes.Append(bytes.GetData(), bytes.Num());
    Told.Reset();
    (void)LiberaReportPackageDependencies(*this); // #203 stage C
    // #285: at import, the editor sets the instanced-static-mesh usage on the sprite and model materials; any it cannot
    // set would not be drawn and is reported.
    if (auto* editor = ILiberaEditorServices::Get(); editor && GIsEditor && !IsTemplate())
        for (const auto& problem : editor->CheckInstancedMaterials(*this, true))
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s"), *problem);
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

void ULiberaSpawnableAsset::PostEditChangeProperty(FPropertyChangedEvent& event)
{
    Super::PostEditChangeProperty(event);
    if (event.GetMemberPropertyName() != GET_MEMBER_NAME_CHECKED(ULiberaSpawnableAsset, SoftLibraries)) return;
    // #244: a library that does not fit its slot is refused, with the reason.
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) != liberafx::Result::Ok) return;
    for (auto slot = 0; slot < SoftLibraries.Num(); ++slot)
    {
        auto* library = SoftLibraries[slot].LoadSynchronous();
        if (!library) continue;
        const auto error = slot < static_cast<int32>(package.softLibraries.size())
            ? LiberaLibraryFitError(package.softLibraries[slot], *library)
            : FString::Printf(TEXT("%s has %d soft library slots; Soft Libraries[%d] is past them."), *GetName(),
                  static_cast<int32>(package.softLibraries.size()), slot);
        if (error.IsEmpty()) continue;
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX: %s"), *error);
        SoftLibraries[slot].Reset();
    }
}
#endif

UTexture2D* ULiberaSpawnableAsset::FindTextureAsset(const FString& nodeId, const FString& content) const
{
    const auto* row = TextureAssets.FindByPredicate([&](const FLiberaTextureRow& item) { return item.NodeId == nodeId; });
    if (!row) return nullptr;
    if (row->Replacement) return row->Replacement;
    if (!row->Asset || TexturesAndMaterials == ELiberaAssetPlace::InsideEffect) return nullptr;
    if (row->bUserPicture) return row->Asset;
    const auto* made = Cast<ULiberaMadeTexture>(row->Asset->GetAssetUserDataOfClass(ULiberaMadeTexture::StaticClass()));
    return made && made->Content == content ? row->Asset.Get() : nullptr;
}

FString ULiberaSpawnableAsset::TextureContent(const uint8* identity, uint64 byteCount)
{
    return FSHA1::HashBuffer(identity, byteCount).ToString();
}

int32 ULiberaSpawnableAsset::GetSoftLibrarySlots(TArray<FString>& slots) const
{
    slots.Reset();
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) != liberafx::Result::Ok) return 0;
    for (const auto& slot : package.softLibraries) slots.Add(LiberaLibrarySlotLabel(slot));
    return slots.Num();
}

bool ULiberaSpawnableAsset::SetSoftLibrary(int32 slot, ULiberaLibraryAsset* library, FString& error)
{
    error.Reset();
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) != liberafx::Result::Ok ||
        slot < 0 || slot >= static_cast<int32>(package.softLibraries.size()))
    {
        error = FString::Printf(TEXT("%s has no soft library slot %d."), *GetName(), slot);
        return false;
    }
    if (library) error = LiberaLibraryFitError(package.softLibraries[slot], *library);
    if (!error.IsEmpty()) return false;
    Modify();
    if (SoftLibraries.Num() <= slot) SoftLibraries.SetNum(slot + 1);
    SoftLibraries[slot] = library;
    ++PackageRevision;
    return true;
}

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
    auto payload = liberafx::gpu_payload::ScopePayload{};
    result = LiberaReadGpuScope(package.rootGpuBlock, package.rootRenderConfiguration, payload, failure);
    if (result != liberafx::Result::Ok)
    {
        UE_LOG(LogTemp, Error, TEXT("Libera GPU root scope rejected: %s"), *failure);
        return ToLiberaResult(result);
    }
    for (const auto& entry : package.templates)
    {
        result = LiberaReadGpuScope(entry.gpuBlock, entry.renderConfiguration, payload, failure);
        if (result != liberafx::Result::Ok)
        {
            UE_LOG(LogTemp, Error, TEXT("Libera GPU template scope rejected: %s"), *failure);
            return ToLiberaResult(result);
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

bool ULiberaSpawnableAsset::HasResourceOverride(const FString& identity) const
{
    return ResourceOverrides.ContainsByPredicate([&](const auto& entry) {
        return entry.Asset != nullptr && entry.Identity.Equals(identity, ESearchCase::CaseSensitive);
    });
}

int32 ULiberaSpawnableAsset::CheckDependencies(TArray<FString>& Problems) const
{
    Problems = LiberaCheckPackageDependencies(*this);
    if (auto* editor = ILiberaEditorServices::Get()) Problems.Append(editor->CheckInstancedMaterials(*this, false)); // #285
    return Problems.Num();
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
void ULiberaSpawnableAsset::GetAssetRegistryTags(FAssetRegistryTagsContext context) const
{
    Super::GetAssetRegistryTags(context);
    if (AssetImportData)
        context.AddTag(FAssetRegistryTag(SourceFileTagName(), AssetImportData->GetSourceData().ToJson(),
            FAssetRegistryTag::TT_Hidden));
}
#endif

void ULiberaSpawnableAsset::PostLoad()
{
    Super::PostLoad();
#if WITH_EDITORONLY_DATA
    if (!AssetImportData) AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
#endif
    // #203 stage C: the dependency table at load (resource overrides load with the asset, so they count).
    if (!PackageBytes.IsEmpty() && !IsTemplate() && IsInGameThread()) (void)LiberaReportPackageDependencies(*this);
}
