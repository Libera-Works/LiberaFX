#include "LiberaShippedMaterials.h"

#include "Components/LiberaSpawnableComponent.h"
#include "HAL/FileManager.h"
#include "LiberaMaterialGraph.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaSpriteMaterials.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "UObject/SavePackage.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"

namespace LiberaShippedMaterials
{
bool Save(UPackage* package, UObject* asset, FString& error)
{
    package->MarkPackageDirty();
    auto arguments = FSavePackageArgs{};
    arguments.TopLevelFlags = RF_Public | RF_Standalone;
    arguments.SaveFlags = SAVE_NoError;
    const auto filename = FPackageName::LongPackageNameToFilename(package->GetName(), FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(filename), true);
    if (!UPackage::SavePackage(package, asset, *filename, arguments))
    {
        error = TEXT("Cannot save the shipped asset ") + filename;
        return false;
    }
    UE_LOG(LogTemp, Display, TEXT("Generated the shipped asset %s with Unreal %s. Commit it only when saved by the oldest supported Unreal (#248)."), *filename, *FEngineVersion::Current().ToString());
    return true;
}

UMaterialFunction* NewFunction(const FString& name, UPackage*& package, const TCHAR* description)
{
    package = CreatePackage(*(MaterialFolder + name));
    auto* function = NewObject<UMaterialFunction>(package, *name, RF_Public | RF_Standalone);
    function->Description = description;
    function->bExposeToLibrary = true;
    return function;
}

UMaterialFunction* Finish(UMaterialFunction* function, UPackage* package, FString& error)
{
    function->UpdateInputOutputTypes();
    function->PostEditChange();
    return Save(package, function, error) ? function : nullptr;
}

UObject* Make(const FString& packageName, FString& error)
{
    const auto name = FPackageName::GetShortName(packageName);
    if (auto* asset = MakeSpriteAsset(name, error)) return asset;
    if (auto* asset = error.IsEmpty() ? MakeProceduralAsset(name, error) : nullptr) return asset;
    return error.IsEmpty() ? MakePostProcessAsset(name, error) : nullptr;
}

UMaterialFunction* LoadFunction(const TCHAR* name, FString& error)
{
    return Asset<UMaterialFunction>(MaterialFolder, name, error);
}
}

bool FLiberaShippedMasters::LoadAll(FString& error)
{
    using liberafx::procedural_adapter::Blend;
    const auto keep = [](UMaterialInterface* master) { GetMutableDefault<ULiberaSpawnableComponent>()->ProceduralMaterialMasters.AddUnique(master); };
    for (const auto ribbon : {false, true})
    {
        for (const auto blend : {Blend::Alpha, Blend::Additive, Blend::Opaque, Blend::Masked})
        {
            for (auto side = 0; side < 2; ++side)
            {
                auto* material = LiberaProceduralMaterial::Resolve(blend, side == 0, error, ribbon);
                if (!material)
                {
                    return false;
                }
                keep(material);
            }
        }
    }
    // Sprites through materials: the procedural sprite masters and the built-in sprite materials.
    for (const auto blend : {Blend::Alpha, Blend::Additive, Blend::Opaque, Blend::Masked})
    {
        for (const auto doubleSided : {false, true})
        {
            for (const auto moving : {false, true}) // #351: the models of a Vertex Animation
            {
                auto* procedural = LiberaProceduralMaterial::ResolveSprite(blend, error, doubleSided, moving);
                if (!procedural) return false;
                keep(procedural);
            }
        }
    }
    for (const auto additive : {false, true})
    {
        auto* sprite = LiberaSpriteMaterials::Default(additive, error);
        if (!sprite) return false;
        keep(sprite);
    }
    auto* decal = LiberaSpriteMaterials::DefaultDecal(error);
    if (!decal) return false;
    keep(decal);
    return true;
}
