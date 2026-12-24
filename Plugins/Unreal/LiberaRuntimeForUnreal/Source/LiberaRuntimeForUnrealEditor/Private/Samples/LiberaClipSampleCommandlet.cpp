#include "Samples/LiberaClipSampleCommandlet.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Factories/WorldFactory.h"
#include "HAL/FileManager.h"
#include "LevelSequence.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Samples/LiberaClipSample.h"
#include "Samples/LiberaHumanoidTable.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectIterator.h"

int32 ULiberaClipSampleCommandlet::Main(const FString& Params)
{
    FString folder, model;
    if (!FParse::Value(*Params, TEXT("Packages="), folder) || !FParse::Value(*Params, TEXT("Model="), model)) return 1;
    const auto home = [](const TCHAR* name) { return CreatePackage(*(FString(FLiberaClipSample::Folder) + name)); };
    const auto effect = [&](const TCHAR* file, const TCHAR* name) -> ULiberaSpawnableAsset*
    {
        TArray<uint8> bytes;
        if (!FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(folder, file))) return nullptr;
        auto* asset = NewObject<ULiberaSpawnableAsset>(home(name), name, RF_Public | RF_Standalone);
        return asset->SetPackageBytes(bytes) == ELiberaRuntimeResult::Ok ? asset : nullptr;
    };
    auto* trail = effect(TEXT("SwordTrail.lfxp"), TEXT("FX_SwordTrail"));
    auto* dust = effect(TEXT("FootstepDust.lfxp"), TEXT("FX_FootstepDust"));

    auto* factory = NewObject<UWorldFactory>();
    factory->WorldType = EWorldType::Inactive;
    factory->bInformEngineOfWorld = false;
    auto* level = CastChecked<UWorld>(factory->FactoryCreateNew(UWorld::StaticClass(), home(FLiberaClipSample::Level), FLiberaClipSample::Level,
        RF_Public | RF_Standalone, nullptr, GWarn));
    auto* sequence = NewObject<ULevelSequence>(home(FLiberaClipSample::Sequence), FLiberaClipSample::Sequence, RF_Public | RF_Standalone);
    FLiberaHumanoidTable table;
    if (!trail || !dust || !table.Read(model) || !FLiberaClipSample::AddEffects(table, trail, dust) || !FLiberaClipSample::Place(*level, table, *sequence))
    {
        UE_LOG(LogTemp, Error, TEXT("The clip sample cannot be made from %s and %s."), *folder, *model);
        return 1;
    }

    // Everything in the folder is the sample's, the imported figure too.
    TArray<UPackage*> packages;
    for (TObjectIterator<UPackage> package; package; ++package)
        if (package->GetName().StartsWith(FLiberaClipSample::Folder)) packages.Add(*package);
    for (auto* package : packages)
    {
        const auto map = package == level->GetPackage();
        const auto file = FPackageName::LongPackageNameToFilename(package->GetName(),
            map ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(file), true);
        FSavePackageArgs arguments;
        arguments.TopLevelFlags = RF_Public | RF_Standalone;
        if (!UPackage::SavePackage(package, map ? level : nullptr, *file, arguments)) return 1;
        UE_LOG(LogTemp, Display, TEXT("Saved %s"), *file);
    }
    level->CleanupWorld();
    return 0;
}
