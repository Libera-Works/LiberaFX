#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "LiberaQualityLibrary.generated.h"

/** #146 the LIBERA FX quality tier (docs/design/quality-lod.md §4.3). The game decides the tier and passes it here:
    0 Low, 1 Medium, 2 High, 3 Ultra, 4 Cinematic (the project may show other names for the five slots); -1 = not
    provided, which uses the platform profile's defaultTier, else High. LIBERA FX never reads the engine's own quality
    settings (sg.EffectsQuality); a game that wants to follow them maps them here. Same as the console variable
    libera.QualityTier. Game thread only. */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaQualityLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** Sets the tier for every LIBERA FX effect from the next step. Values outside -1..4 are treated as -1. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Quality")
    static void SetLiberaQualityTier(int32 Tier);

    /** The tier the game set (-1 = not provided). */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Quality")
    static int32 GetLiberaQualityTier();
};
