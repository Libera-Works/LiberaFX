#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "LibraRuntimeTypes.h"
#include "Templates/Function.h"

namespace LibraGpuScopeRetirement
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
    TFunctionRef<ELibraRuntimeResult(const FScope&, double&)> readEmissionEnd,
    TArray<FScope>& retired, ELibraRuntimeResult& result, FString& error)
{
    result = ELibraRuntimeResult::InvalidArgument;
    if (!expectedGeneration || generation() != expectedGeneration)
    {
        result = expectedGeneration ? ELibraRuntimeResult::NotReady : ELibraRuntimeResult::InvalidArgument;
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
        if (status == ELibraRuntimeResult::InvalidHandle)
        {
            plan.Add(scope);
        }
        else if (status != ELibraRuntimeResult::Ok || FMath::IsNaN(endTime))
        {
            result = status == ELibraRuntimeResult::Ok ? ELibraRuntimeResult::InvalidArgument : status;
            error = TEXT("GPU retirement could not read an authoritative child scope boundary.");
            return false;
        }
    }
    if (generation() != expectedGeneration)
    {
        result = ELibraRuntimeResult::NotReady;
        error = TEXT("Host generation changed while collecting GPU retirements.");
        return false;
    }
    retired = MoveTemp(plan);
    result = ELibraRuntimeResult::Ok;
    error.Reset();
    return true;
}
}
