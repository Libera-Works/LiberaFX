#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "LiberaRuntimeTypes.h"
#include "Templates/Function.h"

namespace LiberaGpuScopeRetirement
{
struct FScope
{
    FGuid Container;
    int64 Instance = 0;
    bool IsValid() const
    {
        return Container.IsValid() ? Instance > 0 : Instance == 0;
    }
    bool operator==(const FScope& other) const
    {
        return Container == other.Container && Instance == other.Instance;
    }
    friend uint32 GetTypeHash(const FScope& scope)
    {
        return HashCombine(GetTypeHash(scope.Container), GetTypeHash(scope.Instance));
    }
};

// No lifecycle events, ancestry inference, Host mutation or GPU work here.
// Only InvalidHandle from this exact Host generation proves a child absent.
// A finite emission end closes births, NOT history/renderer admission.
// The complete plan is replaced only after every read and generation check
// succeeds, so a failed later read cannot partially retire earlier children.
inline bool Build(TConstArrayView<FScope> scopes, uint64 expectedGeneration,
    TFunctionRef<uint64()> generation,
    TFunctionRef<ELiberaRuntimeResult(const FScope&, double&)> readEmissionEnd,
    TArray<FScope>& retired, ELiberaRuntimeResult& result, FString& error)
{
    result = ELiberaRuntimeResult::InvalidArgument;
    if (!expectedGeneration || generation() != expectedGeneration)
    {
        result = expectedGeneration ? ELiberaRuntimeResult::NotReady : ELiberaRuntimeResult::InvalidArgument;
        error = TEXT("GPU retirement refused a stale Host generation.");
        return false;
    }
    auto plan = TArray<FScope>{};
    auto seen = TSet<FScope>{};
    for (const auto& scope : scopes)
    {
        if (!scope.IsValid() || seen.Contains(scope))
        {
            error = TEXT("GPU retirement scope table is invalid or duplicated.");
            return false;
        }
        seen.Add(scope);
        if (!scope.Container.IsValid())
        {
            continue; // Root end/whole Force has its existing explicit path.
        }
        auto endTime = double{};
        const auto status = readEmissionEnd(scope, endTime);
        if (status == ELiberaRuntimeResult::InvalidHandle)
        {
            plan.Add(scope);
        }
        else if (status != ELiberaRuntimeResult::Ok || FMath::IsNaN(endTime))
        {
            result = status == ELiberaRuntimeResult::Ok ? ELiberaRuntimeResult::InvalidArgument : status;
            error = TEXT("GPU retirement could not read an authoritative child scope boundary.");
            return false;
        }
    }
    if (generation() != expectedGeneration)
    {
        result = ELiberaRuntimeResult::NotReady;
        error = TEXT("Host generation changed while collecting GPU retirements.");
        return false;
    }
    retired = MoveTemp(plan);
    result = ELiberaRuntimeResult::Ok;
    error.Reset();
    return true;
}
}
