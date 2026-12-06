#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LibraRibbonProjectAuthority.generated.h"

class ULibraRibbonMaterialAuthority;
class ULibraSpawnableAsset;
enum class ELibraRibbonMaterialContract : uint8;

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
