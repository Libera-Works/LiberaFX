#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/SoftObjectPath.h"
#include <vector>
#include "LiberaSpawnableAsset.generated.h"

class UAssetImportData;
class UMaterialInterface;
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
    // Checks the selected key without changing the existing lookup behavior.
    bool HasUniqueResourceOverride(const FString& identity, ELiberaPackageResourceKind kind) const;
    virtual void PostLoad() override;
#if WITH_EDITOR
    virtual void PreEditChange(FProperty* propertyAboutToChange) override;
    virtual void PreEditUndo() override;
    bool GetPackageResourceKeys(TArray<FLiberaPackageResourceOverride>& keys, FString& error) const;
    TConstArrayView<FLiberaPackageResourceOverride> GetResourceOverrides() const { return ResourceOverrides; }
    static UClass* GetResourceClass(ELiberaPackageResourceKind kind);
    // Validate before the transactional mutation. Null clears an override,
    // including an orphan left by reimport. Never modifies the embedded bytes.
    bool SetResourceOverride(const FString& identity, ELiberaPackageResourceKind kind, UObject* asset, FString& error);
    virtual void GetAssetRegistryTags(FAssetRegistryTagsContext context) const override;
#endif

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
