#include "LiberaTextureAssets.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "LiberaMadeTexture.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "Procedural/LiberaProceduralGpu.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "AssetRegistry/AssetData.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaTextureAssets, Log, All);

namespace LiberaTextureAssetsDetail
{
// The asset registry finds a made texture by this tag without loading it.
static const FName TagName(TEXT("LiberaFxTexture"));
static FDelegateHandle TagsHandle, ChangedHandle;

// A texture of the effect that does not change.
struct FConstantTexture
{
    FString NodeId, Id, Name, Content;
    liberafx::procedural_adapter::Definition Definition;
};

static FString Hex(const std::array<std::uint8_t, 16>& id) { return BytesToHexLower(id.data(), 16); }

static bool ReadTextures(const ULiberaSpawnableAsset& effect, FString& effectId, TArray<FConstantTexture>& textures)
{
    const auto bytes = effect.GetPackageBytes();
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok) return false;
    effectId = package.assetId == decltype(package.assetId){} ? FString() : Hex(package.assetId);
    const auto collect = [&](const std::vector<std::uint8_t>& render)
    {
        auto description = liberafx::draw::RenderDescription{};
        if (render.empty() || liberafx::draw::describeRender(render.data(), render.size(), description, true) != liberafx::Result::Ok) return;
        for (const auto& resource : description.procedural)
        {
            if (resource.kind != liberafx::draw::ProceduralKind::Texture || resource.identity.empty()) continue;
            const auto node = Hex(resource.nodeId);
            if (textures.ContainsByPredicate([&](const auto& item) { return item.NodeId == node; })) continue;
            textures.Add({node, effectId + TEXT("-") + node, UTF8_TO_TCHAR(liberafx::draw::assetName(resource).c_str()),
                ULiberaSpawnableAsset::TextureContent(resource.identity.data(), resource.identity.size()), resource.definition});
        }
    };
    collect(package.rootRenderConfiguration);
    for (const auto& entry : package.templates) collect(entry.renderConfiguration);
    return true;
}

static ULiberaMadeTexture* Made(UTexture2D& texture)
{
    return Cast<ULiberaMadeTexture>(texture.GetAssetUserDataOfClass(ULiberaMadeTexture::StaticClass()));
}

// Hash of the picture in the asset. Compression, mip levels and the other settings are not in it: they are the user's to choose.
static FString PictureHash(UTexture2D& texture)
{
    auto data = TArray64<uint8>{};
    if (!texture.Source.IsValid() || !texture.Source.GetMipData(data, 0)) return FString();
    auto sha = FSHA1{};
    const int64 shape[3] = {texture.Source.GetSizeX(), texture.Source.GetSizeY(), static_cast<int64>(texture.Source.GetFormat())};
    sha.Update(reinterpret_cast<const uint8*>(shape), sizeof(shape));
    sha.Update(data.GetData(), data.Num());
    sha.Final();
    auto hash = FSHAHash{};
    sha.GetHash(hash.Hash);
    return hash.ToString();
}

// An asset without its record is the user's own.
static bool IsEdited(UTexture2D& texture, const ULiberaMadeTexture* made) { return !made || PictureHash(texture) != made->Written; }

// The picture as the effect draws it.
static bool Bake(const FConstantTexture& texture, TArray<FFloat16Color>& pixels, FString& error)
{
    auto resource = liberafx::procedural_adapter::Resource(texture.Definition);
    auto dirty = false;
    if (resource.initialize() != LIBERA_OK || resource.update({}, 0, dirty, {}) != LIBERA_OK)
    {
        error = TEXT("the texture cannot be evaluated");
        return false;
    }
    const auto rows = TConstArrayView<float>(resource.rows().data(), static_cast<int32>(resource.rows().size()));
    UTexture* none[4]{};
    auto gpu = FLiberaProceduralGpu{};
    if (!gpu.Initialize(resource.definition().pixel, rows, MakeArrayView(none), error)) return false;
    if (!gpu.Update(rows, 0))
    {
        error = TEXT("the texture cannot be drawn");
        return false;
    }
    FlushRenderingCommands();
    auto* target = CastChecked<UTextureRenderTarget2D>(gpu.GetTexture())->GameThread_GetRenderTargetResource();
    const auto size = static_cast<int32>(resource.definition().pixel.resolution);
    if (!target || !target->ReadFloat16Pixels(pixels) || pixels.Num() != size * size)
    {
        error = TEXT("the picture cannot be read back");
        return false;
    }
    return true;
}

// Writes the effect's picture into target, or into a new asset with this package name. The settings of the asset are set for a
// new one only: later they are the user's.
static UTexture2D* Write(ULiberaSpawnableAsset& effect, const FConstantTexture& texture, UTexture2D* target, const FString& packageName)
{
    auto pixels = TArray<FFloat16Color>{};
    auto error = FString{};
    if (!Bake(texture, pixels, error))
    {
        UE_LOG(LogLiberaTextureAssets, Warning, TEXT("LIBERA FX: %s: no asset for the texture '%s': %s. The effect plays with the picture inside it."),
            *effect.GetPathName(), *texture.Name, *error);
        return nullptr;
    }
    const auto isNew = target == nullptr;
    if (isNew)
    {
        auto* package = CreatePackage(*packageName);
        target = NewObject<UTexture2D>(package, *FPackageName::GetShortName(packageName), RF_Public | RF_Standalone | RF_Transactional);
        // The same picture as the effect's own: linear half floats, repeated, no mip levels.
        target->SRGB = false;
        target->CompressionSettings = TC_HDR;
        target->MipGenSettings = TMGS_NoMipmaps;
        target->AddressX = target->AddressY = TA_Wrap;
        target->Filter = TF_Bilinear;
        target->NeverStream = true;
    }
    else
    {
        target->Modify();
        target->PreEditChange(nullptr);
    }
    const auto size = static_cast<int32>(texture.Definition.pixel.resolution);
    target->Source.Init(size, size, 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8*>(pixels.GetData()));
    auto* made = NewObject<ULiberaMadeTexture>(target);
    made->Id = texture.Id;
    made->Content = texture.Content;
    made->Written = PictureHash(*target);
    made->Owner = &effect;
    target->AddAssetUserData(made); // instead of the one before
    target->PostEditChange();
    target->MarkPackageDirty();
    if (isNew) FAssetRegistryModule::AssetCreated(target);
    UE_LOG(LogLiberaTextureAssets, Log, TEXT("LIBERA FX: %s %s for %s."), isNew ? TEXT("made") : TEXT("updated"), *target->GetPathName(), *effect.GetPathName());
    return target;
}

// The assets made for this id from the same content. Only asked before a new one is made.
static TArray<UTexture2D*> Search(const FConstantTexture& texture)
{
    auto& registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
    if (registry.IsLoadingAssets()) registry.WaitForCompletion();
    auto filter = FARFilter{};
    filter.ClassPaths.Add(UTexture2D::StaticClass()->GetClassPathName());
    filter.TagsAndValues.Add(TagName, texture.Id);
    auto assets = TArray<FAssetData>{};
    registry.GetAssets(filter, assets);
    auto found = TArray<UTexture2D*>{};
    for (const auto& asset : assets)
    {
        auto* candidate = Cast<UTexture2D>(asset.GetAsset());
        const auto* made = candidate ? Made(*candidate) : nullptr;
        if (made && made->Id == texture.Id && made->Content == texture.Content) found.AddUnique(candidate);
    }
    return found;
}

// The name of a new asset. Only its first name: the table refers to the asset, wherever it is.
static FString NewPackageName(const ULiberaSpawnableAsset& effect, const FConstantTexture& texture)
{
    const auto base = effect.GetOutermost()->GetName() + TEXT("_") + texture.Name;
    auto name = base;
    for (auto number = 2; FindPackage(nullptr, *name) || FPackageName::DoesPackageExist(name); ++number) name = base + FString::FromInt(number);
    return name;
}

// Why nothing can be made for this effect here, or empty.
static FString Obstacle(const ULiberaSpawnableAsset& effect, const FString& effectId)
{
    if (effectId.IsEmpty()) return TEXT("its project was never saved, so it has no id. Save it and export it again");
    const auto package = effect.GetOutermost()->GetName();
    if (effect.GetOutermost() == GetTransientPackage() || package.StartsWith(TEXT("/Engine/"))) return TEXT("its folder cannot hold assets");
    if (IsRunningCommandlet()) return TEXT("this import runs in a commandlet, and nobody would commit the assets");
    if (!FApp::CanEverRender()) return TEXT("there is no graphics device to draw them");
    return FString();
}

static bool IsGone(const FLiberaTextureRow& row) { return !row.Asset && !row.Replacement && !row.bForgotten; }

static void AddTags(FAssetRegistryTagsContext context)
{
    auto* texture = const_cast<UTexture2D*>(Cast<UTexture2D>(context.GetObject()));
    if (const auto* made = texture ? Made(*texture) : nullptr)
        context.AddTag(UObject::FAssetRegistryTag(TagName, made->Id, UObject::FAssetRegistryTag::TT_Hidden));
}

static void OnChanged(UObject* object, FPropertyChangedEvent& event)
{
    auto* effect = Cast<ULiberaSpawnableAsset>(object);
    if (effect && event.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ULiberaSpawnableAsset, TexturesAndMaterials)) LiberaTextureAssets::Update(*effect);
}
}

void LiberaTextureAssets::Startup()
{
    using namespace LiberaTextureAssetsDetail;
    TagsHandle = UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.AddStatic(&AddTags);
    ChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddStatic(&OnChanged);
}

void LiberaTextureAssets::Shutdown()
{
    using namespace LiberaTextureAssetsDetail;
    UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.Remove(TagsHandle);
    FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ChangedHandle);
}

void LiberaTextureAssets::Update(ULiberaSpawnableAsset& effect)
{
    using namespace LiberaTextureAssetsDetail;
    auto effectId = FString{};
    auto textures = TArray<FConstantTexture>{};
    if (!ReadTextures(effect, effectId, textures) || (textures.IsEmpty() && effect.TextureAssets.IsEmpty())) return;
    const auto isInside = effect.TexturesAndMaterials == ELiberaAssetPlace::InsideEffect;
    const auto keepsNewInside = isInside || (effect.TexturesAndMaterials == ELiberaAssetPlace::AsProject && GetDefault<ULiberaImportSettings>()->bKeepInside);
    auto rows = effect.TextureAssets;
    const auto rowOf = [&](const FConstantTexture& texture) { return rows.FindByPredicate([&](const auto& row) { return row.Id == texture.Id; }); };
    if (const auto obstacle = Obstacle(effect, effectId); !obstacle.IsEmpty())
    {
        auto without = 0;
        for (const auto& texture : textures) without += rowOf(texture) ? 0 : 1;
        if (without != 0 && !keepsNewInside)
            UE_LOG(LogLiberaTextureAssets, Log, TEXT("LIBERA FX: %s: %d texture(s) stay inside the effect: %s."), *effect.GetPathName(), without, *obstacle);
        return;
    }

    // A texture that left the effect: its row goes, its asset stays. A replacement is the user's and stays too.
    auto changed = rows.RemoveAll([&](const FLiberaTextureRow& row)
    {
        if (row.Replacement || textures.ContainsByPredicate([&](const auto& texture) { return texture.Id == row.Id; })) return false;
        if (row.Asset)
            UE_LOG(LogLiberaTextureAssets, Log, TEXT("LIBERA FX: %s has no use for %s any more. The asset stays."), *effect.GetPathName(), *row.Asset->GetPathName());
        return true;
    }) != 0;
    for (const auto& texture : textures)
    {
        auto* row = rowOf(texture);
        if (row)
        {
            if (row->Replacement || isInside) continue;
            if (!row->Asset)
            {
                // Gone: never made again by itself. The user deleted it, or a colleague did not commit it.
                if (!row->bForgotten)
                    UE_LOG(LogLiberaTextureAssets, Warning, TEXT("LIBERA FX: %s: the asset of the texture '%s' is gone. The effect plays with the picture inside it. ")
                        TEXT("In the details of the effect: Make Again, or Forget to hear no more of it."), *effect.GetPathName(), *texture.Name);
                continue;
            }
            const auto* made = Made(*row->Asset);
            const auto isEdited = IsEdited(*row->Asset, made);
            changed |= row->bUserPicture != isEdited;
            row->bUserPicture = isEdited;
            if (isEdited)
            {
                if (made && made->Content != texture.Content)
                    UE_LOG(LogLiberaTextureAssets, Log, TEXT("LIBERA FX: %s has a new picture for %s, which you edited. Yours stays; delete the asset and use Make Again for the new one."),
                        *effect.GetPathName(), *row->Asset->GetPathName());
                continue;
            }
            if (made->Content == texture.Content) continue;
            auto* owner = made->Owner.LoadSynchronous();
            if (!owner || owner == &effect)
            {
                (void)Write(effect, texture, row->Asset, FString());
                continue;
            }
            // Another effect made it and shows another picture: this one gets its own.
        }
        else if (keepsNewInside) continue;
        const auto found = Search(texture);
        if (found.Num() > 1)
        {
            auto names = FString{};
            for (const auto* item : found) names += (names.IsEmpty() ? TEXT("") : TEXT(", ")) + item->GetPathName();
            UE_LOG(LogLiberaTextureAssets, Warning, TEXT("LIBERA FX: %s: the texture '%s' stays inside the effect, because several assets were made from it: %s. Keep one, or set it as the replacement."),
                *effect.GetPathName(), *texture.Name, *names);
            continue;
        }
        auto* asset = found.Num() == 1 ? found[0] : Write(effect, texture, nullptr, NewPackageName(effect, texture));
        if (!asset) continue;
        if (!row) row = &rows.AddDefaulted_GetRef();
        row->Id = texture.Id;
        row->NodeId = texture.NodeId;
        row->Asset = asset;
        row->bUserPicture = IsEdited(*asset, Made(*asset));
        row->bForgotten = false;
        changed = true;
    }
    if (!changed) return;
    effect.Modify();
    effect.TextureAssets = MoveTemp(rows);
    effect.MarkPackageDirty();
}

int32 LiberaTextureAssets::CountGone(const ULiberaSpawnableAsset& effect)
{
    auto count = 0;
    for (const auto& row : effect.TextureAssets) count += LiberaTextureAssetsDetail::IsGone(row) ? 1 : 0;
    return count;
}

void LiberaTextureAssets::MakeAgain(ULiberaSpawnableAsset& effect)
{
    effect.Modify();
    effect.TextureAssets.RemoveAll([](const FLiberaTextureRow& row) { return !row.Asset && !row.Replacement; });
    effect.MarkPackageDirty();
    Update(effect);
}

void LiberaTextureAssets::Forget(ULiberaSpawnableAsset& effect)
{
    effect.Modify();
    for (auto& row : effect.TextureAssets) row.bForgotten |= LiberaTextureAssetsDetail::IsGone(row);
    effect.MarkPackageDirty();
}
