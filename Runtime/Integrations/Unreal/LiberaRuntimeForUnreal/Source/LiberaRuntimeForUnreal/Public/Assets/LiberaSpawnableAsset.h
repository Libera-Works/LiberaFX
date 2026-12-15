#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/SoftObjectPath.h"
#include <vector>
#include "LiberaSpawnableAsset.generated.h"

class UAssetImportData;
class UMaterialInterface;
class ULiberaLibraryAsset;
namespace liberafx { struct SpawnablePackage; }

UENUM()
enum class ELiberaPackageResourceKind : uint8 { Model, Texture, Material };

// Identity is the exact key emitted into this package's engine delivery, not
// a portable Libera resource ID. Kind is part of the key.
USTRUCT()
struct FLiberaPackageResourceOverride
{
    GENERATED_BODY()

    UPROPERTY()
    FString Identity;

    UPROPERTY()
    ELiberaPackageResourceKind Kind = ELiberaPackageResourceKind::Model;

    UPROPERTY()
    TObjectPtr<UObject> Asset;
};

UCLASS(BlueprintType)
class LIBERARUNTIMEFORUNREAL_API ULiberaSpawnableAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    static constexpr int32 MaximumPackageBytes = 128 * 1024 * 1024;

    UFUNCTION(BlueprintPure, Category = "Libera Runtime")
    ELiberaRuntimeResult ValidatePackage() const;

    ELiberaRuntimeResult SetPackageBytes(TConstArrayView<uint8> bytes);
    static ELiberaRuntimeResult ValidatePackageBuffer(TConstArrayView<uint8> bytes);
    TConstArrayView<uint8> GetPackageBytes() const { return PackageBytes; }
    UObject* FindResourceOverride(const FString& identity, ELiberaPackageResourceKind kind) const;
    /** #217: an override of any kind replaces the engine asset named identity. */
    bool HasResourceOverride(const FString& identity) const;

    /** #217 (dependency-graph.md §7): checks the hard dependencies of the package's dependency table without loading
        anything: every engine resource it names must exist in this project (or be replaced by a resource override),
        and a resource the package names only by its display name has no Unreal asset (the effect was not exported
        for Unreal). Embedded effects are inside the package. Fills Problems with one line each; returns their count.
        The same lines are logged as warnings when the asset loads or gets new bytes. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    int32 CheckDependencies(TArray<FString>& Problems) const;
    // Checks the selected key without changing the existing lookup behavior.
    bool HasUniqueResourceOverride(const FString& identity, ELiberaPackageResourceKind kind) const;
    virtual void PostLoad() override;
#if WITH_EDITOR
    virtual void PreEditChange(FProperty* propertyAboutToChange) override;
    virtual void PreEditUndo() override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent& event) override;
    bool GetPackageResourceKeys(TArray<FLiberaPackageResourceOverride>& keys, FString& error) const;
    TConstArrayView<FLiberaPackageResourceOverride> GetResourceOverrides() const { return ResourceOverrides; }
    static UClass* GetResourceClass(ELiberaPackageResourceKind kind);
    // Validate before the transactional mutation. Null clears an override,
    // including an orphan left by reimport. Never modifies the embedded bytes.
    bool SetResourceOverride(const FString& identity, ELiberaPackageResourceKind kind, UObject* asset, FString& error);
    virtual void GetAssetRegistryTags(FAssetRegistryTagsContext context) const override;
#endif

    /** #215/#244: the library bound to each soft Point Set library slot of the package (entry i = slot i; imported .lfxpts
        assets). Any library with the slot's output name and point kind fits, so another shape can be swapped in; one
        that does not fit is refused with the reason. Importing the effect's .lfxbundle fills this. The component loads
        the bound assets with the streamable manager before it plays. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime")
    TArray<TSoftObjectPtr<ULiberaLibraryAsset>> SoftLibraries;

    /** #244: the package's soft library slots (what each reads: library name and id, output name). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    int32 GetSoftLibrarySlots(TArray<FString>& Slots) const;
    /** #244: binds Library to soft library slot Slot (null unbinds). False, with Error saying why, when it does not fit. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    bool SetSoftLibrary(int32 Slot, ULiberaLibraryAsset* Library, FString& Error);

#if WITH_EDITORONLY_DATA
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Import Settings")
    TObjectPtr<UAssetImportData> AssetImportData;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Source", meta = (FilePathFilter = "lfxproj"))
    FFilePath SourceProjectPath;
#endif

private:
    // Transient invalidation token for an already-playing LFSA16 owner.
    uint64 PackageRevision = 1;
    UPROPERTY()
    TArray<uint8> PackageBytes;

    // Hard references keep editor-selected assets in the cook and follow UE renames.
    UPROPERTY()
    TArray<FLiberaPackageResourceOverride> ResourceOverrides;

};
