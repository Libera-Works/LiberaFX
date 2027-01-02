#include "LiberaSpawnableAsset.h"
#include "LiberaAssetOverride.h"
#include "LiberaPackageDependencies.h"
#include "LiberaEditorServices.h"
#include "LiberaLibraryAsset.h"
#include "LiberaLibraryBinding.h"
#include "LiberaMadeTexture.h"
#include "Engine/Texture2D.h"
#include "Misc/SecureHash.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "LiberaNativeState.h"
#include "Misc/App.h"
#include "Render/LiberaGraphics.h"
#include "Transport/LiberaNativeNodesInternal.h"
#include "Transport/LiberaTaskScheduler.h"
#include "Gpu/LiberaGpuEffect.h"
#if WITH_EDITOR
#include "Cooker/CookEvents.h"
#include "EditorFramework/AssetImportData.h"
#include "UObject/AssetRegistryTagsContext.h"
#endif
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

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
    if (!own || KeptOf.lock() != own) LetGo(); // of another package
    KeptOf = own;
    OwnPools = liberafx::host::PreparedPools::of(own);
    BoundPools = liberafx::host::PreparedPools::of(bound);
    OwnPlan = std::move(own);
    BoundPlan = std::move(bound);
    AtLoad.reset(); // after them: the same plan stays
}

void ULiberaSpawnableAsset::ReadAtLoad()
{
    check(IsInGameThread());
    const auto registry = LiberaNativeNodeSnapshot();
    const auto nodes = registry->ProjectDescriptors();
    const auto name = std::string(TCHAR_TO_UTF8(*GetName()));
    const auto pictures = !LiberaWithoutGraphics();
    const auto renderer = pictures ? LiberaRendererId(nullptr) : std::string();
    AtLoad = liberafx::host::processEffectPlans().readAtLoad(PackageBytes.GetData(), static_cast<std::size_t>(PackageBytes.Num()),
        {name, true, pictures, true, renderer, nodes.GetData(), static_cast<std::size_t>(nodes.Num())}, FLiberaTaskScheduler::GetGameThreads());
}

std::shared_ptr<const liberafx::host::EffectPlan> ULiberaSpawnableAsset::PlayedPlan() const
{
    check(IsInGameThread());
    const auto played = LiberaPlayedPackage(*this);
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{};
    auto problem = FString{};
    if (played.Bytes.IsEmpty() || LiberaReadPlayedPackage(*this, played, plan, problem) != liberafx::Result::Ok) return nullptr;
    OwnPlan = plan;
    return plan;
}

void ULiberaSpawnableAsset::KeepFor(const liberafx::CoordinateBasis& basis)
{
    check(IsInGameThread());
    const auto asked = TArray<double, TInlineAllocator<4>>{double(basis.axes[0]), double(basis.axes[1]), double(basis.axes[2]), basis.unitsPerMetre};
    if (KeptBasis == asked) return;
    LetGo();
    KeptBasis = asked;
}

void ULiberaSpawnableAsset::Keep(const liberafx::CoordinateBasis& basis, std::shared_ptr<const void> made)
{
    KeepFor(basis);
    if (made) Kept.insert(std::move(made));
}

void ULiberaSpawnableAsset::Keep(const liberafx::CoordinateBasis& basis, UMaterialInstanceDynamic& made)
{
    KeepFor(basis);
    KeptMaterials.Add(&made);
}

void ULiberaSpawnableAsset::LetGo()
{
    Kept.clear();
    KeptMaterials.Reset();
}

void ULiberaSpawnableAsset::BeginDestroy()
{
    HoldPlans(nullptr, nullptr);
    Super::BeginDestroy();
}

auto ULiberaSpawnableAsset::SetPackageBytes(TConstArrayView<uint8> bytes) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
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
    auto error = std::string{};
    const auto result = liberafx::host::packageMayBeImported(bytes.GetData(), static_cast<std::size_t>(bytes.Num()), "Unreal", error);
    if (result != liberafx::Result::Ok) UE_LOG(LogTemp, Error, TEXT("LIBERA FX: %s"), UTF8_TO_TCHAR(error.c_str()));
    return ToLiberaResult(result);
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

UObject* ULiberaSpawnableAsset::FindNamedResource(const FString& identity) const
{
    const auto* found = NamedResources.Find(identity);
    return found ? found->Get() : nullptr;
}

int32 ULiberaSpawnableAsset::CheckDependencies(TArray<FString>& Problems) const
{
    Problems = LiberaCheckPackageDependencies(*this);
    if (auto* editor = ILiberaEditorServices::Get()) Problems.Append(editor->CheckInstancedMaterials(*this, false)); // #285
    return Problems.Num();
}

#if WITH_EDITOR
void ULiberaSpawnableAsset::KeepNamedResources()
{
    check(IsInGameThread());
    auto kept = TMap<FString, TObjectPtr<UObject>>{};
    for (const auto& name : LiberaNamedObjects(*this))
    {
        auto* asset = StaticLoadObject(UObject::StaticClass(), nullptr, *name, nullptr, LOAD_NoWarn | LOAD_Quiet);
        // Not at its path any more: the one that the import before this one found there.
        if (!asset) asset = FindNamedResource(name);
        if (asset) kept.Add(name, asset);
    }
    NamedResources = MoveTemp(kept);
}

void ULiberaSpawnableAsset::OnCookEvent(UE::Cook::ECookEvent event, UE::Cook::FCookEventContext& context)
{
    Super::OnCookEvent(event, context);
    if (event != UE::Cook::ECookEvent::PlatformCookDependencies || !context.IsCooking()) return;
    for (const auto& name : LiberaNamedObjects(*this))
        if (!HasResourceOverride(name) && !FindNamedResource(name)) context.AddRuntimeDependency(FSoftObjectPath(name));
}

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
    if (PackageBytes.IsEmpty() || IsTemplate() || !IsInGameThread()) return;
    if (FApp::IsGame() && !IsRunningCommandlet()) ReadAtLoad();
#if !NO_LOGGING
    // #203 stage C: the dependency table at load (resource overrides load with the asset, so they count). It is for the log alone.
    (void)LiberaReportPackageDependencies(*this);
#endif
}
