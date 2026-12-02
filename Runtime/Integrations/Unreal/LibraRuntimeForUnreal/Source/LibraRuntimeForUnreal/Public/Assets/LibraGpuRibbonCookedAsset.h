#pragma once

#include "CoreMinimal.h"
#include "Gpu/LibraGpuEffectAsset.h"
#include "LibraGpuRibbonCookedAsset.generated.h"

class ULibraGpuRibbonAuthority;

// Fits the existing Libra Effect.GpuEffect slot. No extra particle component.
UCLASS(NotBlueprintable)
class LIBRARUNTIMEFORUNREAL_API ULibraGpuRibbonCookedAsset : public ULibraGpuEffectAsset
{
    GENERATED_BODY()
public:
    ULibraGpuRibbonCookedAsset();
    // Current implementation warning, not author data. Older saved assets must
    // not restore the withdrawn translation/precision claim over this default.
    UPROPERTY(VisibleAnywhere, Transient, Category = "Experimental cooked GPU Ribbon")
    FText Limitations;
    UPROPERTY(VisibleAnywhere, Transient, Category = "Experimental cooked GPU Ribbon")
    FString LastRegistrationError;
    ULibraGpuRibbonAuthority* GetAuthority() const { return Authority; }
    // Structural/raw-byte validation only; NEVER material/cooked admission.
    bool ValidateCookedSource(FString& error) const;
#if WITH_EDITOR
    bool SetCookedAuthority(ULibraGpuRibbonAuthority* authority, FString& error);
    void WithdrawCookedAuthority();
#endif
private:
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Experimental cooked GPU Ribbon")
    TObjectPtr<ULibraGpuRibbonAuthority> Authority;
};
