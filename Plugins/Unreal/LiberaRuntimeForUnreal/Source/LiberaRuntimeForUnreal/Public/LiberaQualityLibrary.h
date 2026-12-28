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

    /** #150 the size of the picture in which each view adds up the fake lights: 0 automatic (about 540 lines), else 1, 0.5, 0.33 or
        0.25 of the view's width and height. A negative value or one that is not finite changes nothing. The console command is
        libera.FakeLightResolution. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Quality")
    static void SetFakeLightResolution(double Resolution);

    /** The value the game set (0 = automatic). */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Quality")
    static double GetFakeLightResolution();

    /** What the view of a local player uses now; 0 while it sees no fake light. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Quality", meta = (WorldContext = "WorldContextObject"))
    static double GetUsedFakeLightResolution(const UObject* WorldContextObject, int32 PlayerIndex = 0);
};
