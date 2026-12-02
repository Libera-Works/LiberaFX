#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LibraRibbonProjectAuthority.generated.h"

class ULibraRibbonMaterialAuthority;
class ULibraSpawnableAsset;
enum class ELibraRibbonMaterialContract : uint8;

// Registered independently by the project owner. The companion digest is
// never copied here automatically to authorize an imported artifact.
USTRUCT()
struct FLibraCpuRibbonArtifactApproval
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    TObjectPtr<ULibraSpawnableAsset> Source;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    FGuid SystemId;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    FGuid RendererId;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    FGuid MaterialResourceId;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority",
        meta = (ToolTip = "Project-owner verified lowercase SHA-256 for the exact artifact. A companion manifest alone is not independent approval."))
    FString ApprovedSha256;
};

// One LFRD 18 effect entry identity (experimental multi-system CPU Ribbon).
struct FLibraCpuRibbonEffectArtifactKey
{
    FGuid SystemId;
    FGuid RendererId;
    FGuid MaterialResourceId;
};

// Project-owner supplied trust anchor, separate from the imported delivery.
// The component must explicitly reference this asset; it is never discovered
// from an LFXP package or its companion manifest.
UCLASS()
class LIBRARUNTIMEFORUNREAL_API ULibraRibbonProjectAuthority : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    FGuid ProjectId;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    TArray<TObjectPtr<ULibraRibbonMaterialAuthority>> Materials;

    // Explicit project-owner promise for the private CPU direct pass:
    // cooked authority, source, material and dependent textures will not be
    // mutated at runtime, including native or Blueprint code. Cooked package
    // flags alone do not establish this promise. The project owner also
    // guarantees that the source/authority native classes and their modules
    // remain loaded until all submitted render resources have retired.
    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority",
        meta = (ToolTip = "Owner assertion: cooked source, authorities, material and textures stay immutable and their native modules stay loaded until every submitted CPU Ribbon draw retires."))
    bool bCpuDirectImmutableCookedHostApproved = false;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority",
        meta = (ToolTip = "Independent per-source owner approvals. Reapprove after the artifact digest or identities change; import does not populate this list."))
    TArray<FLibraCpuRibbonArtifactApproval> CpuDirectArtifacts;

    bool AuthorizesCpu(const FGuid& projectId, const FGuid& resourceId,
        const ULibraRibbonMaterialAuthority* approval, FString& error) const;
    // Explicit direct-pass material mapping only. No shader, immutable host,
    // resource-lifetime or source-delivery approval is implied.
    bool AuthorizesCpuDirectMaterial(const FGuid& projectId, const FGuid& resourceId,
        const ULibraRibbonMaterialAuthority* approval, FString& error) const;
    bool AuthorizesCpuDirectArtifact(const FGuid& projectId, const FGuid& systemId,
        const FGuid& rendererId, const FGuid& resourceId, const ULibraSpawnableAsset* source,
        const FString& digest, FString& approvedDigest, FString& error) const;
    // LFRD 18 effect: the source must have exactly one owner approval per
    // entry (same digest) and no other approval; a partial or extra list fails.
    bool AuthorizesCpuDirectEffectArtifact(const FGuid& projectId, const ULibraSpawnableAsset* source,
        TConstArrayView<FLibraCpuRibbonEffectArtifactKey> entries, const FString& digest,
        FString& approvedDigest, FString& error) const;
    // A material mapping check only; it does not create an epoch or an
    // FLibraGpuRibbonMaterialApproval and must not start GPU playback.
    bool AuthorizesGpuMaterial(const FGuid& projectId, const FGuid& resourceId,
        const ULibraRibbonMaterialAuthority* approval, FString& error) const;
#if WITH_EDITOR
    virtual void PreEditChange(FProperty* propertyAboutToChange) override;
    virtual void PreEditUndo() override;
#endif

private:
    bool AuthorizesMaterial(const FGuid& projectId, const FGuid& resourceId,
        const ULibraRibbonMaterialAuthority* approval, ELibraRibbonMaterialContract contract, FString& error) const;
};
