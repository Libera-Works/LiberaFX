#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LiberaRuntimeTypes.h"

#include "LiberaPreparedPoolLibrary.generated.h"

/** #153 the prepared playback pools of a world (docs/site/engine-integration.md#prepared-playback). Pools start
    small and grow while effects play; they do not shrink by themselves unless the platform profile sets
    preparedPoolIdleTrimSeconds. Call TrimPreparedPools at a loading screen or a level change. */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaPreparedPoolLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** Frees idle prepared hosts of the world's pools down to Keep each (0 = each pool's starting capacity, 16 by
        default). Playing effects are never touched and the pools grow again when needed. The memory is returned on
        a background thread. False outside a game world. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Performance", meta = (WorldContext = "WorldContextObject"))
    static bool TrimPreparedPools(const UObject* WorldContextObject, int32 Keep = 0);

    /** The world's prepared pools: hosts, idle hosts, growth, trimmed hosts, peaks and estimated bytes. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Performance", meta = (WorldContext = "WorldContextObject"))
    static bool GetPreparedPoolStatistics(const UObject* WorldContextObject, FLiberaPreparedPoolStatistics& Statistics);
};
