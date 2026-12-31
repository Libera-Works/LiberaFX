#pragma once

#include "LiberaEditorServices.h"
#include "Materials/Material.h"
#include "UObject/StrongObjectPtr.h"

// An asset that ships with the plugin. An editor that does not find it makes and saves it.
template<class T> T* LiberaShippedAsset(const TCHAR* folder, const FString& name, FString& error)
{
    const auto package = folder + name;
    auto* asset = LoadObject<T>(nullptr, *(package + TEXT(".") + name), nullptr, LOAD_NoWarn);
    auto* editor = ILiberaEditorServices::Get();
    if (!asset && editor) asset = Cast<T>(editor->MakeShippedAsset(package, error));
    if (!asset && error.IsEmpty()) error = TEXT("The shipped asset was not cooked: ") + package;
    return asset;
}

// One of the masters in Content/Materials, kept once it is loaded. They match the runtime that ships with them: no version in the name.
inline UMaterialInterface* LiberaShippedMaster(TStrongObjectPtr<UMaterialInterface>& kept, const FString& name, FString& error)
{
    if (kept.IsValid()) return kept.Get();
    auto* material = LiberaShippedAsset<UMaterial>(TEXT("/LiberaRuntimeForUnreal/Materials/"), name, error);
    if (auto* editor = ILiberaEditorServices::Get(); editor && material) editor->PrepareMaster(*material);
    kept.Reset(material);
    return material;
}
