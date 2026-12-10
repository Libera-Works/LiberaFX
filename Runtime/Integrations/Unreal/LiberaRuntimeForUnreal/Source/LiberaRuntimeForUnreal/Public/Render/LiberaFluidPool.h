#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "LiberaFluidPool.generated.h"

class ULiberaSpawnableAsset;

/** The fluid grid pool's counters (#123, docs/design/fluid-prealloc.md). Bytes are the nominal 144 bytes per cell. */
USTRUCT(BlueprintType)
struct LIBERARUNTIMEFORUNREAL_API FLiberaFluidPoolStatistics
{
    GENERATED_BODY()

    /** Grid sets created (by a play or by PrewarmFluids). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 Allocations = 0;
    /** Plays served from an idle set (no allocation). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 Reuses = 0;
    /** Plays refused by the fluid memory cap (fluidMemoryMiB): those fluids do not run. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 Drops = 0;
    /** Idle sets freed for room, the idle limit or TrimFluidPool. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 Evictions = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int32 Live = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int32 Idle = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 LiveBytes = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 IdleBytes = 0;
};

/** Fluid grid preallocation: call PrewarmFluids at load time so the first play of a fluid does not allocate. */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaFluidPoolLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** Allocates (on the render thread) Copies idle grid sets for every Fluid 2D and Fluid 3D of the package
        (root and templates) and creates the fluid compute pipelines. Returns the number of grid sets
        requested (0 for a package without fluids; -1 when the package cannot be read). The profile's
        fluidMemoryMiB caps the pool: prewarm stops at it. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Fluid")
    static int32 PrewarmFluids(ULiberaSpawnableAsset* Package, int32 Copies = 1);

    /** Frees every idle grid set (for example at level unload). Running fluids keep theirs. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Fluid")
    static void TrimFluidPool();

    /** The pool counters. Pending render commands are not flushed. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Fluid")
    static FLiberaFluidPoolStatistics GetFluidPoolStatistics();
};

/** Applies the runtime profile's fluidMemoryMiB (current tier) as the pool capacity. Without the key the capacity
    is left unchanged (unlimited unless the game called LiberaSetFluidPoolCapacity). */
LIBERARUNTIMEFORUNREAL_API void ApplyLiberaFluidPoolProfile();
