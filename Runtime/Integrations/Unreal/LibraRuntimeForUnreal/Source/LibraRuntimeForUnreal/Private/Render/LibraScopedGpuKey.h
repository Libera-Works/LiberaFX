#pragma once

#include "CoreMinimal.h"

// Logical scheduling key inside ONE effect-owned render state/Host. Saved
// system IDs select programs; they never replace GPU scope/nonce/birth IDs.
// The same system UUID in root or another child instance is a different owner.
struct FLibraScopedGpuKey
{
    FGuid Container;
    int64 Instance = 0;
    FGuid System;

    bool IsValid() const
    {
        return System.IsValid() && (Container.IsValid() ? Instance > 0 : Instance == 0);
    }
    bool operator==(const FLibraScopedGpuKey& other) const
    {
        return Container == other.Container && Instance == other.Instance && System == other.System;
    }
    FString Describe() const
    {
        return FString::Printf(TEXT("container=%s instance=%lld system=%s"),
            *Container.ToString(EGuidFormats::DigitsWithHyphensLower),
            static_cast<long long>(Instance), *System.ToString(EGuidFormats::DigitsWithHyphensLower));
    }
    friend uint32 GetTypeHash(const FLibraScopedGpuKey& key)
    {
        return HashCombine(HashCombine(GetTypeHash(key.Container), GetTypeHash(key.Instance)), GetTypeHash(key.System));
    }
};

struct FLibraScopedGpuDispatch
{
    FLibraScopedGpuKey Key;
    float Delta = 0;
    float EmissionDelta = 0;
    uint32 Burst = 0;
    bool bClearBursts = false;
    bool bPrivateRibbon = false;
};
