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
class ULibraRibbonProjectAuthority;
class UMaterialInterface;
class ULibraGpuRibbonCookedAsset;
namespace liberafx { struct SpawnablePackage; namespace topology { namespace internal { struct CpuRibbonPackageDescriptor; } } }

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

// Experimental LFRD 18: one approved Ribbon material per package entry, in
// the package's entry order. Each entry keeps its own authority snapshot; the
// single-entry PrivateRibbon* fields stay empty for an effect import.
USTRUCT()
struct FLibraPrivateCpuRibbonEffectMaterial
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<ULibraRibbonMaterialAuthority> Authority;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> Material;

    UPROPERTY()
    FGuid ResourceId;

    UPROPERTY()
    FGuid MaterialStateId;

    UPROPERTY()
    FString Binding;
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
    // Returns false on platforms without the plugin's SHA-256 provider.
    static bool TryComputePrivateRibbonSha256(TConstArrayView<uint8> bytes, FString& digest);
    TConstArrayView<uint8> GetPackageBytes() const { return PackageBytes; }
    uint64 GetPrivateSpriteTopologyRevision() const { return PrivateSpriteTopologyRevision; }
    // The existing transient revision also advances on package replacement.
    uint64 GetGpuRibbonPackageRevision() const { return PrivateSpriteTopologyRevision; }
    // Null also means duplicate bindings. No implicit root/template fallback.
    ULibraGpuRibbonCookedAsset* FindGpuRibbonSource(FGuid containerId, FGuid systemId) const;
    // Exact carrier/companion hashes in the package must match this source;
    // its existing cooked owner registration is independently required.
    UPROPERTY(EditAnywhere, Category = "LIBERA FX GPU Ribbon",
        meta = (DisplayName = "GPU Ribbon Prototypes (Experimental World / Cooked Only)",
            ToolTip = "Match the export index's template/system UUIDs. World/identity placement only; no Local or actual-material PIE. Instances share this asset but own independent GPU scopes and retirement."))
    TArray<FLibraSpawnableGpuRibbonSource> GpuRibbonSources;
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
    // Experimental LFRD 18 effect import (several CPU Ribbon systems). The
    // entries and materials are returned in package order; any changed
    // authority, digest or descriptor fails the whole effect.
    bool IsPrivateCpuRibbonEffect() const { return !PrivateRibbonEffectMaterials.IsEmpty(); }
    bool IsPrivateCpuRibbonEditorPreview() const
    {
#if WITH_EDITOR
        return bPrivateRibbonEditorPreview;
#else
        return false;
#endif
    }
    ULibraRibbonMaterialAuthority* GetPrivateRibbonEffectAuthority(int32 index) const
    {
        return PrivateRibbonEffectMaterials.IsValidIndex(index) ? PrivateRibbonEffectMaterials[index].Authority.Get() : nullptr;
    }
    bool LoadPrivateCpuRibbonEffect(liberafx::SpawnablePackage& package,
        std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>& entries,
        TArray<UMaterialInterface*>& materials, FString& error) const;
    bool IsPrivateRibbonEffectAuthorityCurrent(TConstArrayView<UMaterialInterface*> materials, FString& error) const;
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
    // LFRD 18: one CPU direct-material authority per package entry, in entry order.
    bool SetPrivateCpuRibbonEffect(TConstArrayView<uint8> bytes, const FGuid& expectedProject,
        const FString& expectedSha256, TConstArrayView<ULibraRibbonMaterialAuthority*> authorities, FString& error);
    // Transient EditorPreview live-transfer only (LFRD 18); never persisted or used in cooked/PIE.
    ELibraRuntimeResult SetPrivateCpuRibbonEditorPreviewBytes(TConstArrayView<uint8> bytes);
    bool LoadPrivateCpuRibbonEditorPreviewEffect(liberafx::SpawnablePackage& package,
        std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>& entries,
        TArray<UMaterialInterface*>& materials, FString& error) const;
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
    TArray<FLibraPrivateCpuRibbonEffectMaterial> PrivateRibbonEffectMaterials;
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
#if WITH_EDITOR
    bool bPrivateRibbonEditorPreview = false;
#endif
};
