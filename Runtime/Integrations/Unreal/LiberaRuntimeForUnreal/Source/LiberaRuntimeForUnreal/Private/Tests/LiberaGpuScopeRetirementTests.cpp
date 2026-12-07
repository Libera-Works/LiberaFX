#if WITH_DEV_AUTOMATION_TESTS
#include "Render/LiberaGpuScopeRetirement.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuScopeRetirementTest,
    "Libera.Runtime.Gpu.ScopedHostRetirementPlan",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuScopeRetirementTest::RunTest(const FString&)
{
    using namespace LiberaGpuScopeRetirement;
    const auto parentTemplate = FGuid(1,2,3,4), childTemplate = FGuid(5,6,7,8);
    const auto parent = FScope{parentTemplate,1};
    const auto descendant = FScope{childTemplate,2};
    const auto sibling = FScope{parentTemplate,3};
    const auto unrelated = FScope{childTemplate,4};
    const auto scopes = TArray<FScope>{{},parent,descendant,sibling,unrelated};
    auto generation = uint64{7};
    auto reads = 0;
    auto retired = TArray<FScope>{};
    auto result = ELiberaRuntimeResult::Ok;
    auto error = FString{};
    const auto current = [&]() { return generation; };
    const auto read = [&](const FScope& scope, double& endTime)
    {
        ++reads;
        if (scope == parent || scope == descendant)
        {
            return ELiberaRuntimeResult::InvalidHandle;
        }
        // Even an already elapsed deadline is not proof of scope release:
        // CPU descendants/journals can still be draining.
        endTime = scope == sibling ? -1.0 : std::numeric_limits<double>::infinity();
        return ELiberaRuntimeResult::Ok;
    };
    TestTrue(TEXT("Authoritative Host absence builds a scoped plan"),
        Build(scopes,7,current,read,retired,result,error));
    TestEqual(TEXT("Root is not confused with a child handle"), reads, 4);
    TestTrue(TEXT("Only actual parent and descendant are retired, not template siblings"),
        retired.Num()==2 && retired.Contains(parent) && retired.Contains(descendant) &&
        !retired.Contains(sibling) && !retired.Contains(unrelated));

    reads = 0;
    TestFalse(TEXT("An older Host generation cannot target reused instance IDs"),
        Build(scopes,6,current,read,retired,result,error));
    TestEqual(TEXT("Stale generation never reads replacement Host scopes"), reads, 0);
    TestEqual(TEXT("Stale generation cannot replace the last complete plan"), retired.Num(), 2);

    const auto interrupted = [&](const FScope& scope, double& endTime)
    {
        if (scope == sibling)
        {
            return ELiberaRuntimeResult::Busy;
        }
        return read(scope,endTime);
    };
    TestFalse(TEXT("A later Busy is not absence and cannot partially retire earlier children"),
        Build(scopes,7,current,interrupted,retired,result,error));
    TestTrue(TEXT("The complete prior plan is unchanged on failed collection"),
        retired.Num()==2 && retired[0]==parent && retired[1]==descendant);
    TestTrue(TEXT("Busy is reported instead of pretending a scope was retired"),
        result == ELiberaRuntimeResult::Busy);

    const auto replaced = [&](const FScope& scope, double& endTime)
    {
        const auto status = read(scope,endTime);
        generation = 8;
        return status;
    };
    TestFalse(TEXT("Generation is checked again after all scope reads"),
        Build(scopes,7,current,replaced,retired,result,error));
    TestEqual(TEXT("No new retirement plan escapes a generation change"), retired.Num(), 2);

    generation = 7;
    const auto nanEnd = [](const FScope&, double& endTime)
    {
        endTime = std::numeric_limits<double>::quiet_NaN();
        return ELiberaRuntimeResult::Ok;
    };
    TestFalse(TEXT("Invalid time is not a successful live or retired scope"),
        Build(scopes,7,current,nanEnd,retired,result,error));
    const auto duplicate = TArray<FScope>{parent,parent};
    TestFalse(TEXT("A malformed scope table cannot retire the same instance twice"),
        Build(duplicate,7,current,read,retired,result,error));
    const auto invalid = TArray<FScope>{{{},1}};
    TestFalse(TEXT("A malformed root key is not a child-force request"),
        Build(invalid,7,current,read,retired,result,error));
    TestEqual(TEXT("Rejected scope tables preserve the complete prior plan"), retired.Num(), 2);
    const auto live = [](const FScope&, double& endTime)
    {
        endTime = 0; // Closed births, still a live draining CPU scope.
        return ELiberaRuntimeResult::Ok;
    };
    TestTrue(TEXT("Repeated reconciliation after lifecycle notification is idempotent"),
        Build(scopes,7,current,live,retired,result,error) && retired.IsEmpty());
    // This exercises the production planner with synthetic Host read results,
    // not the Consumer child-force API, RHI fences or observed rendering.
    return !HasAnyErrors();
}
#endif
