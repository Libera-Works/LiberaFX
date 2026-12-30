#include "LiberaProjectFactory.h"

#include "EditorFramework/AssetImportData.h"
#include "LiberaProjectAsset.h"
#include "LiberaRenderTargets.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Renderer/LbTargetSlotBlock.h"
#include <string>
#include <string_view>
#include <vector>

DEFINE_LOG_CATEGORY_STATIC(LogLiberaProjectImport, Log, All);

namespace LiberaProjectImport
{
struct FBlocks
{
    TArray<uint8> Slots, Globals;
    void Give(ULiberaProjectAsset& asset)
    {
        asset.SetRenderTargetSlots(MoveTemp(Slots));
        asset.SetGlobals(MoveTemp(Globals));
    }
};

bool Read(const FString& filename, FBlocks& blocks)
{
    auto json = TArray<uint8>{};
    auto error = FString(TEXT("The file cannot be read."));
    if (FFileHelper::LoadFileToArray(json, *filename, FILEREAD_Silent) && ConvertLiberaRenderTargetSlots(json, blocks.Slots, error) &&
        ConvertLiberaGlobals(json, blocks.Globals, error)) return true;
    UE_LOG(LogLiberaProjectImport, Error, TEXT("Cannot import the LIBERA FX project settings '%s': %s"), *filename, *error);
    return false;
}

void Changed(const ULiberaProjectAsset& asset)
{
    if (GetDefault<ULiberaRenderTargetSettings>()->ProjectAsset.ToSoftObjectPath() == FSoftObjectPath(&asset)) ReloadLiberaRenderTargetSlots();
}
}

bool ConvertLiberaRenderTargetSlots(TConstArrayView<uint8> Json, TArray<uint8>& OutBlock, FString& OutError)
{
    OutBlock.Reset();
    auto slots = std::vector<liberafx::draw::TargetSlot>{};
    auto block = std::vector<std::uint8_t>{};
    auto error = std::string{};
    if (!liberafx::draw::readTargetSlots(std::string_view(reinterpret_cast<const char*>(Json.GetData()), Json.Num()), slots, error) ||
        !liberafx::draw::writeTargetSlots(slots, block, error))
    {
        OutError = UTF8_TO_TCHAR(error.c_str());
        return false;
    }
    OutBlock.Append(block.data(), int32(block.size()));
    return true;
}

bool ConvertLiberaGlobals(TConstArrayView<uint8> Json, TArray<uint8>& OutBlock, FString& OutError)
{
    OutBlock.Reset();
    auto block = std::vector<std::uint8_t>{};
    auto error = std::string{};
    if (!liberafx::convertGlobalList(std::string_view(reinterpret_cast<const char*>(Json.GetData()), Json.Num()), block, error))
    {
        OutError = UTF8_TO_TCHAR(error.c_str());
        return false;
    }
    OutBlock.Append(block.data(), int32(block.size()));
    return true;
}

void CookLiberaProjectAsset(TArray<UE::Cook::FPackageCookRule>& Rules)
{
    const auto& setting = GetDefault<ULiberaRenderTargetSettings>()->ProjectAsset;
    if (setting.IsNull()) return;
    if (!FPackageName::DoesPackageExist(setting.GetLongPackageName()))
    {
        UE_LOG(LogLiberaProjectImport, Error, TEXT("There is no asset '%s' (Project Settings > Plugins > Libera Render Targets > Project Asset): the "
            "game would have no render target slots and no globals of effects that do not play."), *setting.ToString());
        return;
    }
    auto& rule = Rules.AddDefaulted_GetRef();
    rule.PackageName = FName(*setting.GetLongPackageName());
    rule.InstigatorName = TEXT("LiberaFxProjectAsset");
    rule.CookRule = UE::Cook::EPackageCookRule::AddToCook;
}

ULiberaProjectFactory::ULiberaProjectFactory()
{
    SupportedClass = ULiberaProjectAsset::StaticClass();
    bEditorImport = true;
    bCreateNew = false;
    Formats.Add(TEXT("lfxsettings;LIBERA FX project settings"));
}

bool ULiberaProjectFactory::FactoryCanImport(const FString& filename)
{
    return FPaths::GetExtension(filename).Equals(TEXT("lfxsettings"), ESearchCase::IgnoreCase);
}

UObject* ULiberaProjectFactory::FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName, EObjectFlags flags,
    const FString& filename, const TCHAR*, FFeedbackContext*, bool& outOperationCanceled)
{
    outOperationCanceled = false;
    auto blocks = LiberaProjectImport::FBlocks{};
    if (!inClass || !inClass->IsChildOf(ULiberaProjectAsset::StaticClass()) || !LiberaProjectImport::Read(filename, blocks)) return nullptr;
    auto* asset = NewObject<ULiberaProjectAsset>(inParent, inClass, inName, flags);
    blocks.Give(*asset);
    asset->AssetImportData = NewObject<UAssetImportData>(asset, TEXT("AssetImportData"));
    asset->AssetImportData->Update(filename);
    if (GetDefault<ULiberaRenderTargetSettings>()->ProjectAsset.IsNull())
        UE_LOG(LogLiberaProjectImport, Display, TEXT("Choose %s in Project Settings > Plugins > Libera Render Targets > Project Asset, so that games use its render "
            "target slots and globals."), *asset->GetPathName());
    LiberaProjectImport::Changed(*asset);
    return asset;
}

bool ULiberaProjectFactory::CanReimport(UObject* object, TArray<FString>& outFilenames)
{
    const auto* asset = Cast<ULiberaProjectAsset>(object);
    if (!asset || !asset->AssetImportData) return false;
    asset->AssetImportData->ExtractFilenames(outFilenames);
    return outFilenames.Num() == 1;
}

void ULiberaProjectFactory::SetReimportPaths(UObject* object, const TArray<FString>& newPaths)
{
    auto* asset = Cast<ULiberaProjectAsset>(object);
    if (!asset || !asset->AssetImportData || newPaths.Num() != 1) return;
    asset->Modify();
    asset->AssetImportData->UpdateFilenameOnly(newPaths[0]);
}

EReimportResult::Type ULiberaProjectFactory::Reimport(UObject* object)
{
    auto* asset = Cast<ULiberaProjectAsset>(object);
    if (!asset || !asset->AssetImportData) return EReimportResult::Failed;
    const auto filename = asset->AssetImportData->GetFirstFilename();
    auto blocks = LiberaProjectImport::FBlocks{};
    if (!LiberaProjectImport::Read(filename, blocks)) return EReimportResult::Failed;
    asset->Modify();
    blocks.Give(*asset);
    asset->AssetImportData->Update(filename);
    asset->MarkPackageDirty();
    LiberaProjectImport::Changed(*asset);
    return EReimportResult::Succeeded;
}
