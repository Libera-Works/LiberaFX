#include "Samples/LiberaClipSampleCommandlet.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Factories/WorldFactory.h"
#include "HAL/FileManager.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Samples/LiberaClipSample.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"

int32 ULiberaClipSampleCommandlet::Main(const FString& Params)
{
    FString folder;
    if (!FParse::Value(*Params, TEXT("Packages="), folder)) return 1;
    TArray<TStrongObjectPtr<UPackage>> packages;
    const auto home = [&](const TCHAR* name) -> UObject*
    {
        auto* package = CreatePackage(*(FString(FLiberaClipSample::Folder) + name));
        packages.Emplace(package);
        return package;
    };
    const auto effect = [&](const TCHAR* file, const TCHAR* name) -> ULiberaSpawnableAsset*
    {
        TArray<uint8> bytes;
        if (!FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(folder, file))) return nullptr;
        auto* asset = NewObject<ULiberaSpawnableAsset>(home(name), name, RF_Public | RF_Standalone);
        return asset->SetPackageBytes(bytes) == ELiberaRuntimeResult::Ok ? asset : nullptr;
    };
    auto* trail = effect(TEXT("SwordTrail.lfxp"), TEXT("FX_SwordTrail"));
    auto* dust = effect(TEXT("FootstepDust.lfxp"), TEXT("FX_FootstepDust"));
    FLiberaClipSample sample;
    if (!trail || !dust || !sample.Make(home, trail, dust))
    {
        UE_LOG(LogTemp, Error, TEXT("The clip sample cannot be made from %s."), *folder);
        return 1;
    }

    auto* factory = NewObject<UWorldFactory>();
    factory->WorldType = EWorldType::Inactive;
    factory->bInformEngineOfWorld = false;
    auto* level = CastChecked<UWorld>(factory->FactoryCreateNew(UWorld::StaticClass(), home(FLiberaClipSample::Level), FLiberaClipSample::Level,
        RF_Public | RF_Standalone, nullptr, GWarn));
    USkeletalMeshComponent* fighter = nullptr;
    USkeletalMeshComponent* walker = nullptr;
    sample.Place(*level, fighter, walker);
    sample.PlaceView(*level);

    for (const auto& package : packages)
    {
        const auto map = package.Get() == level->GetPackage();
        const auto file = FPackageName::LongPackageNameToFilename(package->GetName(),
            map ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(file), true);
        FSavePackageArgs arguments;
        arguments.TopLevelFlags = RF_Public | RF_Standalone;
        if (!UPackage::SavePackage(package.Get(), map ? level : nullptr, *file, arguments)) return 1;
        UE_LOG(LogTemp, Display, TEXT("Saved %s"), *file);
    }
    level->CleanupWorld();
    return 0;
}
