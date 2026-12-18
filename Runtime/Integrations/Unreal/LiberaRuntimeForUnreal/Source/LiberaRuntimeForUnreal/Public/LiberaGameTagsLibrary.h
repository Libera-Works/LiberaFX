#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "LiberaGameTagsLibrary.generated.h"

class ULiberaSpawnableComponent;

/** What a game-tag Stop did. */
USTRUCT(BlueprintType)
struct LIBERARUNTIMEFORUNREAL_API FLiberaGameTagStopResult
{
    GENERATED_BODY()
    /** Effects the query matched. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Game Tags")
    int32 Matched = 0;
    /** Effects stopped at once (their resources released). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Game Tags")
    int32 Killed = 0;
    /** Effects sent the Signal (they end themselves). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Game Tags")
    int32 Signalled = 0;
};

/** #289 game tags (docs/design/instance-tags-and-time.md). Game tags are the team's game rules, never the effect tags
    of World Fields: plain strings; a query tag "Battle" matches "Battle" and "Battle.Enemy". An effect's tags are its
    asset's Game Tags plus its component's Game Tags. Each function acts on the effects of the world that match,
    playing or paused: any of Tags (or all, with bMatchAll; no tags = every effect), none of Exclude. LIBERA FX makes no game
    judgment: the game picks the operation per tag. Game thread. */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaGameTagsLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** Hides the matching effects (they build and draw nothing); their simulation goes on. Returns how many. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game Tags", meta = (WorldContext = "WorldContextObject", AutoCreateRefTerm = "Exclude"))
    static int32 HideEffectsByGameTags(const UObject* WorldContextObject, const TArray<FString>& Tags, bool bMatchAll,
        const TArray<FString>& Exclude);

    /** Hides the matching effects and stands their effect time still. Returns how many. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game Tags", meta = (WorldContext = "WorldContextObject", AutoCreateRefTerm = "Exclude"))
    static int32 HideAndFreezeEffectsByGameTags(const UObject* WorldContextObject, const TArray<FString>& Tags,
        bool bMatchAll, const TArray<FString>& Exclude);

    /** Shows the matching effects and lets their time run again. Returns how many. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game Tags", meta = (WorldContext = "WorldContextObject", AutoCreateRefTerm = "Exclude"))
    static int32 ShowEffectsByGameTags(const UObject* WorldContextObject, const TArray<FString>& Tags, bool bMatchAll,
        const TArray<FString>& Exclude);

    /** Stops the matching effects. An empty SignalName stops them at once. Otherwise an effect with an input Signal
        of that name gets it once and ends itself (a repeated Stop is harmless); any other is stopped at once. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game Tags", meta = (WorldContext = "WorldContextObject", AutoCreateRefTerm = "Exclude"))
    static FLiberaGameTagStopResult StopEffectsByGameTags(const UObject* WorldContextObject, const TArray<FString>& Tags,
        const FString& SignalName, bool bMatchAll, const TArray<FString>& Exclude);

    /** The playing effects that match. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game Tags", meta = (WorldContext = "WorldContextObject", AutoCreateRefTerm = "Exclude"))
    static TArray<ULiberaSpawnableComponent*> FindEffectsByGameTags(const UObject* WorldContextObject,
        const TArray<FString>& Tags, bool bMatchAll, const TArray<FString>& Exclude);

private:
    static int32 Apply(const UObject* WorldContextObject, const TArray<FString>& Tags, bool bMatchAll,
        const TArray<FString>& Exclude, uint8 Operation);
};
