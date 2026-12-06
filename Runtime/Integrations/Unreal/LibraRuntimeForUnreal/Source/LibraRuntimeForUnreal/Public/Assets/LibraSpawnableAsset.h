#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LibraRuntimeTypes.h"
#include "LibraRibbonMaterialAuthority.h"
#include "UObject/SoftObjectPath.h"
#include <vector>
#include "LibraSpawnableAsset.generated.h"

class UAssetImportData;
class ULibraRibbonMaterialAuthority;
class UMaterialInterface;
class ULibraGpuRibbonCookedAsset;
namespace liberafx { struct SpawnablePackage; }

UENUM()
enum class ELibraPackageResourceKind : uint8 { Model, Texture, Material };

// Engine-side prototype binding, not another approval record. One binding is
// shared by every live instance of the same (template, GPU system).
USTRUCT()
struct FLibraSpawnableGpuRibbonSource
{
    GENERATED_BODY()

    // Zero denotes the effect scope; otherwise the saved Spawnable UUID.
    UPROPERTY(EditAnywhere, Category = "GPU Ribbon",
        meta = (ToolTip = "Saved Spawnable template UUID from the export index. Zero GUID is the effect scope, not a wildcard."))
    FGuid ContainerId;

    UPROPERTY(EditAnywhere, Category = "GPU Ribbon",
        meta = (ToolTip = "Stable GPU system UUID from the export index, not its display name or renderer UUID."))
    FGuid SystemId;

    UPROPERTY(EditAnywhere, Category = "GPU Ribbon",
        meta = (ToolTip = "Exact imported cooked prototype and companion, using its existing material owner registration. Shared by instances; not a new approval."))
    TObjectPtr<ULibraGpuRibbonCookedAsset> Source;
};

// Identity is the exact key emitted into this package's engine delivery, not
// a portable Libera resource ID. Kind is part of the key.
USTRUCT()
struct FLibraPackageResourceOverride
{
    GENERATED_BODY()

    UPROPERTY()
    FString Identity;

    UPROPERTY()
    ELibraPackageResourceKind Kind = ELibraPackageResourceKind::Model;

    UPROPERTY()
    TObjectPtr<UObject> Asset;
};

UCLASS(BlueprintType)
class LIBRARUNTIMEFORUNREAL_API ULibraSpawnableAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    static constexpr int32 MaximumPackageBytes = 128 * 1024 * 1024;

    UFUNCTION(BlueprintPure, Category = "Libra Runtime")
    ELibraRuntimeResult ValidatePackage() const;

    ELibraRuntimeResult SetPackageBytes(TConstArrayView<uint8> bytes);
    static ELibraRuntimeResult ValidatePackageBuffer(TConstArrayView<uint8> bytes);
    TConstArrayView<uint8> GetPackageBytes() const { return PackageBytes; }
    // The existing transient revision also advances on package replacement.
    uint64 GetGpuRibbonPackageRevision() const { return PackageRevision; }
    // Null also means duplicate bindings. No implicit root/template fallback.
    ULibraGpuRibbonCookedAsset* FindGpuRibbonSource(FGuid containerId, FGuid systemId) const;
    // Exact carrier/companion hashes in the package must match this source;
    // its existing cooked owner registration is independently required.
    UPROPERTY(EditAnywhere, Category = "LIBERA FX GPU Ribbon",
        meta = (DisplayName = "GPU Ribbon Prototypes (Experimental World / Cooked Only)",
            ToolTip = "Match the export index's template/system UUIDs. World/identity placement only; no Local or actual-material PIE. Instances share this asset but own independent GPU scopes and retirement."))
    TArray<FLibraSpawnableGpuRibbonSource> GpuRibbonSources;
    UObject* FindResourceOverride(const FString& identity, ELibraPackageResourceKind kind) const;
    // Checks the selected key without changing the existing lookup behavior.
    bool HasUniqueResourceOverride(const FString& identity, ELibraPackageResourceKind kind) const;
    virtual void PostLoad() override;
#if WITH_EDITOR
    virtual void PreEditChange(FProperty* propertyAboutToChange) override;
    virtual void PreEditUndo() override;
    bool GetPackageResourceKeys(TArray<FLibraPackageResourceOverride>& keys, FString& error) const;
    TConstArrayView<FLibraPackageResourceOverride> GetResourceOverrides() const { return ResourceOverrides; }
    static UClass* GetResourceClass(ELibraPackageResourceKind kind);
    // Validate before the transactional mutation. Null clears an override,
    // including an orphan left by reimport. Never modifies the embedded bytes.
    bool SetResourceOverride(const FString& identity, ELibraPackageResourceKind kind, UObject* asset, FString& error);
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
    TArray<FLibraPackageResourceOverride> ResourceOverrides;

};
