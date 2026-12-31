#pragma once

#include "LiberaSpawnableAsset.h"

/** The engine assets that a package's renderers name, for the import, the details panel and the checks of an effect asset. */
struct LIBERAUNCOOKED_API FLiberaPackageResources
{
    static bool GetKeys(const ULiberaSpawnableAsset& asset, TArray<FLiberaPackageResourceOverride>& keys, FString& error);
    static UClass* GetClass(ELiberaPackageResourceKind kind);
    // Validate before the transactional mutation. Null clears an override, including an orphan left by reimport. Never modifies the
    // embedded bytes.
    static bool SetOverride(ULiberaSpawnableAsset& asset, const FString& identity, ELiberaPackageResourceKind kind, UObject* replacement, FString& error);
    // #285: the sprite and model materials without "Used with Instanced Static Meshes", one line each naming the material and the fix (those
    // renderers are not drawn). Loads the materials and meshes. setFlag: sets it first where the editor allows it.
    static TArray<FString> CheckInstancedMaterials(const ULiberaSpawnableAsset& asset, bool setFlag);
};
