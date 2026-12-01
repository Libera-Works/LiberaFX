#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "UObject/SoftObjectPath.h"
#include "LibraRibbonMaterialAuthority.generated.h"

class UMaterialInterface;

// An explicit project-owner declaration, not automatic shader introspection.
UENUM()
enum class ELibraRibbonMaterialContract : uint8
{
    None,
    TranslucentVertexRgbaUv0V1,
    // Independent owner assertion. This does not upgrade the CPU contract.
    GpuUnlitTranslucentVertexRgbaUv0V1,
    // Separate CPU direct-pass owner assertion, never inferred from another
    // contract. The graph must consume linear vertex RGBA/UV0 only; material
    // functions, other UV/custom interpolators, WPO/PDO, scene/world inputs,
    // parameter collections and virtual textures are outside this subset.
    // Validation alone does not prove that assertion or admit a render pass.
    CpuDirectUnlitTranslucentVertexRgbaUv0V1 UMETA(
        DisplayName = "CPU Ribbon direct material (experimental, cooked only)",
        ToolTip = "Explicit owner assertion for the restricted CPU direct material pass. Not a PIE preview or a GPU approval.")
};

// One independently maintained project authorization. The owner asserts that
// the material consumes linear vertex RGBA and UV0 for translucent rendering.
// Changing the material graph or dependencies requires reapproval/reimport.
UCLASS()
class LIBRARUNTIMEFORUNREAL_API ULibraRibbonMaterialAuthority : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    FGuid ProjectId;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    FGuid MaterialResourceId;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    FSoftObjectPath ObjectPath;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    TObjectPtr<UMaterialInterface> Material;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Ribbon Authority")
    ELibraRibbonMaterialContract Contract = ELibraRibbonMaterialContract::None;

    bool Validate(FString& error) const;
#if WITH_EDITOR
    virtual void PreEditChange(FProperty* propertyAboutToChange) override;
    virtual void PreEditUndo() override;
#endif
};
