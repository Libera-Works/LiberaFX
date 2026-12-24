#include "LiberaPictureImport.h"

#include "AssetImportTask.h"
#include "AssetToolsModule.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/Texture2D.h"
#include "Factories/TextureFactory.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"

namespace LiberaPictureImport
{
UTexture2D* Import(const FString& file, FString& error)
{
    check(IsInGameThread());
    auto full = FPaths::ConvertRelativePathToFull(file);
    FPaths::NormalizeFilename(full);
    if (FPaths::GetExtension(full).ToLower() != TEXT("png") || !FPaths::IsUnderDirectory(full, FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())))
    {
        error = FString::Printf(TEXT("The file is not a PNG in this project's folder: %s"), *full);
        return nullptr;
    }
    if (!IFileManager::Get().FileExists(*full))
    {
        error = FString::Printf(TEXT("The file does not exist: %s"), *full);
        return nullptr;
    }
    const auto name = ObjectTools::SanitizeObjectName(FPaths::GetBaseFilename(full));
    const auto folder = FString(TEXT("/Game/LiberaPictures"));
    const auto package = folder / name;
    auto* old = FPackageName::DoesPackageExist(package) || FindPackage(nullptr, *package)
        ? LoadObject<UObject>(nullptr, *(package + TEXT(".") + name), nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
    if (old)
    {
        const auto* texture = Cast<UTexture2D>(old);
        const auto source = texture && texture->AssetImportData ? FPaths::ConvertRelativePathToFull(texture->AssetImportData->GetFirstFilename()) : FString{};
        if (!FPaths::IsSamePath(source, full))
        {
            error = FString::Printf(TEXT("%s exists already and was not made from this file. Write the pictures with another name."), *package);
            return nullptr;
        }
    }
    auto* factory = NewObject<UTextureFactory>();
    factory->SuppressImportOverwriteDialog();
    auto* task = NewObject<UAssetImportTask>();
    task->Filename = full;
    task->DestinationPath = folder;
    task->DestinationName = name;
    task->bAutomated = true;
    task->bReplaceExisting = true;
    task->bReplaceExistingSettings = false;
    task->bSave = false;
    task->Factory = factory;
    factory->AddToRoot();
    task->AddToRoot();
    FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().ImportAssetTasks({task});
    UTexture2D* made = nullptr;
    for (auto* object : task->GetObjects())
        if (auto* texture = Cast<UTexture2D>(object)) made = texture;
    task->RemoveFromRoot();
    factory->RemoveFromRoot();
    if (!made)
    {
        error = FString::Printf(TEXT("Unreal could not import %s. The Output Log has the reason."), *full);
        return nullptr;
    }
    if (!old)
    {
        // Straight alpha, colours in sRGB, and no neighbour from the other side of the sheet at its edge.
        made->SRGB = true;
        made->AddressX = TA_Clamp;
        made->AddressY = TA_Clamp;
        made->PostEditChange();
    }
    made->MarkPackageDirty();
    return made;
}
}
