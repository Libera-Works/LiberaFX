#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LibraRuntimeTypes.h"
#include "LibraRibbonMaterialAuthority.h"
#include "UObject/SoftObjectPath.h"
#include "LibraSpawnableAsset.generated.h"

class UAssetImportData;
class ULibraRibbonMaterialAuthority;
class ULibraRibbonProjectAuthority;
class UMaterialInterface;
namespace liberafx { struct SpawnablePackage; namespace topology { namespace internal { struct CpuRibbonPackageDescriptor; } } }

UENUM()
enum class ELibraPackageResourceKind : uint8 { Model, Texture, Material };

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
    // Returns false on platforms without the plugin's SHA-256 provider.
    static bool TryComputePrivateRibbonSha256(TConstArrayView<uint8> bytes, FString& digest);
    TConstArrayView<uint8> GetPackageBytes() const { return PackageBytes; }
    uint64 GetPrivateSpriteTopologyRevision() const { return PrivateSpriteTopologyRevision; }
    const FString& GetPrivateRibbonSha256() const { return PrivateRibbonPackageSha256; }
    UObject* FindResourceOverride(const FString& identity, ELibraPackageResourceKind kind) const;
    // Checks the selected key without changing the existing lookup behavior.
    bool HasUniqueResourceOverride(const FString& identity, ELibraPackageResourceKind kind) const;
    // The private reader consumes only an imported authorization snapshot;
    // the package's own project ID is never used as the expected ID.
    bool LoadPrivateCpuRibbon(liberafx::SpawnablePackage& package,
        liberafx::topology::internal::CpuRibbonPackageDescriptor& descriptor,
        UMaterialInterface*& material, FString& error) const;
    bool IsPrivateRibbonAuthorityCurrent(UMaterialInterface* material, FString& error) const;
    bool IsPrivateRibbonAuthorizedBy(const ULibraRibbonProjectAuthority* authority, FString& error) const;
    ELibraRibbonMaterialContract GetPrivateRibbonContract() const { return PrivateRibbonContract; }
    bool IsPrivateRibbonColorPreviewOnly() const { return bPrivateRibbonColorPreviewOnly; }
    ULibraRibbonMaterialAuthority* GetPrivateRibbonAuthority() const { return PrivateRibbonAuthority; }
    virtual bool IsEditorOnly() const override { return bPrivateRibbonColorPreviewOnly || Super::IsEditorOnly(); }
    virtual void PostLoad() override;
#if WITH_EDITOR
    // Installed by the editor bridge; absent validator means diagnostic play
    // fails closed. It does not grant material or cooked-host approval.
    static void SetPrivateCpuRibbonProjectValidator(TFunction<bool(const FGuid&, FString&)> validator);
    // Diagnostic preview only: validates imported bytes/descriptor against
    // an explicit project, without reading or approving the artist material.
    bool LoadPrivateCpuRibbonColorPreview(const FGuid& expectedProject,
        liberafx::SpawnablePackage& package,
        liberafx::topology::internal::CpuRibbonPackageDescriptor& descriptor,
        FString& error) const;
    virtual void PreEditChange(FProperty* propertyAboutToChange) override;
    virtual void PreEditUndo() override;
    // Called only after the editor has checked the local project identity and
    // strict companion manifest against its independent authority asset.
    bool SetPrivateCpuRibbon(TConstArrayView<uint8> bytes, const FGuid& expectedProject,
        const FString& expectedSha256, ELibraRibbonMaterialContract expectedContract,
        ULibraRibbonMaterialAuthority& authority, FString& error);
    // Caller must validate the companion and independently selected project first.
    bool SetPrivateCpuRibbonColorPreview(TConstArrayView<uint8> bytes, const FGuid& expectedProject,
        const FGuid& expectedResource, const FString& expectedBinding, const FString& expectedSha256, FString& error);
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
    uint64 PrivateSpriteTopologyRevision = 1;
    // Serialized in all configurations: a preview import must never become
    // an ordinary or cooked material playback asset on load.
    UPROPERTY(VisibleAnywhere, Category = "LIBERA FX Diagnostic")
    bool bPrivateRibbonColorPreviewOnly = false;

    UPROPERTY()
    TArray<uint8> PackageBytes;

    // Hard references keep editor-selected assets in the cook and follow UE renames.
    UPROPERTY()
    TArray<FLibraPackageResourceOverride> ResourceOverrides;

    UPROPERTY()
    TObjectPtr<ULibraRibbonMaterialAuthority> PrivateRibbonAuthority;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> PrivateRibbonMaterial;
    UPROPERTY()
    FGuid PrivateRibbonProjectId;
    UPROPERTY()
    FGuid PrivateRibbonResourceId;
    UPROPERTY()
    FGuid PrivateRibbonMaterialStateId;
    UPROPERTY()
    FString PrivateRibbonBinding;
    UPROPERTY()
    FString PrivateRibbonPackageSha256;
    // Missing property on older private imports retains the legacy contract.
    UPROPERTY()
    ELibraRibbonMaterialContract PrivateRibbonContract = ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1;
};
