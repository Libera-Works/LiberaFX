#pragma once

#include "CoreMinimal.h"
#include "Gpu/LiberaGpuEffectRuntime.h"

// Logical scheduling key inside ONE effect-owned render state/Host. Saved
// system IDs select programs; they never replace GPU scope/nonce/birth IDs.
// The same system UUID in root or another child instance is a different owner.
struct FLiberaScopedGpuKey
{
    FGuid Container;
    int64 Instance = 0;
    FGuid System;

    bool IsValid() const
    {
        return System.IsValid() && (Container.IsValid() ? Instance > 0 : Instance == 0);
    }
    bool operator==(const FLiberaScopedGpuKey& other) const
    {
        return Container == other.Container && Instance == other.Instance && System == other.System;
    }
    FString Describe() const
    {
        return FString::Printf(TEXT("container=%s instance=%lld system=%s"),
            *Container.ToString(EGuidFormats::DigitsWithHyphensLower),
            static_cast<long long>(Instance), *System.ToString(EGuidFormats::DigitsWithHyphensLower));
    }
    friend uint32 GetTypeHash(const FLiberaScopedGpuKey& key)
    {
        return HashCombine(HashCombine(GetTypeHash(key.Container), GetTypeHash(key.Instance)), GetTypeHash(key.System));
    }
};

struct FLiberaScopedGpuDispatch
{
    FLiberaScopedGpuKey Key;
    float Delta = 0;
    float EmissionDelta = 0;
    uint32 Burst = 0;
    bool bClearBursts = false;
    // #147: a fixed-step effect dispatches once per step of the advance, each with its own step's inputs (Burst and
    // Delta above are then unused). SpawnRate < 0: the program has no dynamic spawn rate. bSteps without a step: nothing runs.
    bool bSteps = false;
    struct FStep
    {
        float Delta = 0;
        float EmissionDelta = 0;
        uint32 Burst = 0;
        double SpawnRate = -1;
        FMatrix44f Emitter = FMatrix44f::Identity;   // the step's Emitter Matrix (identity when unconnected)
        FLiberaGpuEffectValues Effect;               // the step's Owner Discontinuity rows
        TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe> WorldFields; // #562: the World Fields and Point Sets it reads
    };
    TArray<FStep, TInlineAllocator<4>> Steps;
};
