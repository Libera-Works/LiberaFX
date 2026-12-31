#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "LiberaPostProcessController.generated.h"

class UMaterialInterface;

/** One change of the screen that effects can ask for, and one material of the engine's post process (the numbers of
    Core/Shared/PostProcess/Modules.json). */
UENUM(BlueprintType)
enum class ELiberaPostProcessModule : uint8
{
    None = 0 UMETA(Hidden),
    Distortion = 1,
    RadialBlur = 2,
    ChromaticAberration = 3,
    Negative = 4,
    Vignette = 5,
    Flash = 6
};

/** #526 (docs/design/post-process.md §4): place one in the level, and what the playing effects ask for on the screen reaches the
    post process materials. Without one, no effect changes the screen. The game weakens or turns off everything or one module here;
    the place and the order of a module are the Blendable Location and Blendable Priority of its material instance. */
UCLASS(meta = (DisplayName = "LIBERA Post Process Controller"))
class LIBERARUNTIMEFORUNREAL_API ALiberaPostProcessController final : public AActor
{
    GENERATED_BODY()

public:
    ALiberaPostProcessController();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "LIBERA FX")
    bool bPostProcessEnabled = true;

    /** Weakens everything that effects ask for on the screen. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "LIBERA FX", meta = (ClampMin = 0, ClampMax = 1))
    float Weight = 1;

    /** Given to each camera while an effect asks for their module. One that stands in a Post Process Volume is not added again. Use an
        instance of your own to change the place or the order. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LIBERA FX")
    TArray<TObjectPtr<UMaterialInterface>> Materials;

    /** How often Radial Blur reads the picture for each pixel. More is smoother and costs more. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LIBERA FX", meta = (ClampMin = 8, ClampMax = 48))
    int32 RadialBlurTaps = 24;

    /** 0 turns the module off, 1 leaves it as the effects ask for. */
    UFUNCTION(BlueprintCallable, Category = "LIBERA FX")
    void SetModuleWeight(ELiberaPostProcessModule Module, float InWeight);

    UFUNCTION(BlueprintPure, Category = "LIBERA FX")
    float GetModuleWeight(ELiberaPostProcessModule Module) const;

    /** What the view of a player got in its last frame, with the weights, in the order of the documentation (a place is 0 to 1 over the
        view, V down). Distortion: its strength. False when the module changed nothing. */
    UFUNCTION(BlueprintCallable, Category = "LIBERA FX")
    bool GetModuleValues(ELiberaPostProcessModule Module, TArray<float>& Values, int32 PlayerIndex = 0) const;

    virtual void PostActorCreated() override;
    virtual void PostRegisterAllComponents() override;
    virtual void PostUnregisterAllComponents() override;

private:
    float* Find(ELiberaPostProcessModule Module);

    UPROPERTY(EditAnywhere, Category = "LIBERA FX|Modules", meta = (ClampMin = 0, ClampMax = 1))
    float DistortionWeight = 1;
    UPROPERTY(EditAnywhere, Category = "LIBERA FX|Modules", meta = (ClampMin = 0, ClampMax = 1))
    float RadialBlurWeight = 1;
    UPROPERTY(EditAnywhere, Category = "LIBERA FX|Modules", meta = (ClampMin = 0, ClampMax = 1))
    float ChromaticAberrationWeight = 1;
    UPROPERTY(EditAnywhere, Category = "LIBERA FX|Modules", meta = (ClampMin = 0, ClampMax = 1))
    float NegativeWeight = 1;
    UPROPERTY(EditAnywhere, Category = "LIBERA FX|Modules", meta = (ClampMin = 0, ClampMax = 1))
    float VignetteWeight = 1;
    UPROPERTY(EditAnywhere, Category = "LIBERA FX|Modules", meta = (ClampMin = 0, ClampMax = 1))
    float FlashWeight = 1;
};
