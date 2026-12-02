#if WITH_DEV_AUTOMATION_TESTS
#include "Render/LibraGpuFrameBoundary.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuFrameBoundaryTest,
    "Libra.Runtime.Gpu.NonadvancingBoundary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuFrameBoundaryTest::RunTest(const FString&)
{
    TestTrue(TEXT("Force can re-present the exact previous time"),
        LibraGpuFrameBoundary::CanStage(2, 2, true));
    TestFalse(TEXT("Force never catches up a surviving GPU scope"),
        LibraGpuFrameBoundary::CanStage(2.5, 2, true));
    TestFalse(TEXT("Force never rewinds a surviving GPU scope"),
        LibraGpuFrameBoundary::CanStage(1.5, 2, true));
    TestTrue(TEXT("A normal frame can advance"),
        LibraGpuFrameBoundary::CanStage(2.5, 2, false));
    TestFalse(TEXT("A normal frame still cannot rewind"),
        LibraGpuFrameBoundary::CanStage(1.5, 2, false));
    TestFalse(TEXT("A non-finite previous time cannot admit a frame"),
        LibraGpuFrameBoundary::CanStage(2, std::numeric_limits<double>::quiet_NaN(), true));
    TestFalse(TEXT("A non-finite current time cannot admit a frame"),
        LibraGpuFrameBoundary::CanStage(std::numeric_limits<double>::infinity(), 2, true));
    TestFalse(TEXT("Normal elapsed time must fit the existing float scheduling range"),
        LibraGpuFrameBoundary::CanStage(std::numeric_limits<double>::max(), 0, false));

    auto dispatch = FLibraScopedGpuDispatch{};
    for (const auto privateRibbon : {false, true})
    {
        dispatch = FLibraScopedGpuDispatch{};
        dispatch.bPrivateRibbon = privateRibbon;
        TestTrue(TEXT("Both producer kinds admit a pure presentation boundary"),
            LibraGpuFrameBoundary::CanIssue(dispatch, true));
        TestFalse(TEXT("A pure boundary never needs simulation"),
            LibraGpuFrameBoundary::NeedsSimulation(dispatch));
        dispatch.Delta = 0.1f;
        TestFalse(TEXT("A boundary rejects elapsed simulation"),
            LibraGpuFrameBoundary::CanIssue(dispatch, true));
        TestTrue(TEXT("Normal elapsed simulation remains enabled"),
            LibraGpuFrameBoundary::NeedsSimulation(dispatch));
        dispatch.Delta = 0;
        dispatch.EmissionDelta = 0.1f;
        TestFalse(TEXT("A boundary rejects elapsed emission"),
            LibraGpuFrameBoundary::CanIssue(dispatch, true));
        dispatch.EmissionDelta = 0;
        dispatch.Burst = 1;
        TestFalse(TEXT("A boundary rejects zero-time burst simulation"),
            LibraGpuFrameBoundary::CanIssue(dispatch, true));
        TestTrue(TEXT("A normal zero-time burst still needs simulation"),
            LibraGpuFrameBoundary::NeedsSimulation(dispatch));
        TestTrue(TEXT("The normal issue path retains zero-time bursts"),
            LibraGpuFrameBoundary::CanIssue(dispatch, false));
        dispatch.Burst = 0;
        dispatch.bClearBursts = true;
        TestFalse(TEXT("A boundary cannot erase queued births"),
            LibraGpuFrameBoundary::CanIssue(dispatch, true));
    }

    auto plan = LibraGpuFrameBoundary::FBurstPlan{};
    TestTrue(TEXT("An unseen counter can be validated at a Force boundary"),
        LibraGpuFrameBoundary::BuildBurst(4, 3, 0, true, plan));
    TestFalse(TEXT("Force does not consume an unseen counter"), plan.bConsumeCounter);
    TestEqual(TEXT("Force preserves the old counter"), plan.Counter, 0.0);
    TestEqual(TEXT("Force emits no zero-time burst"), plan.Burst, uint32{0});
    TestTrue(TEXT("The next normal frame can still consume that counter"),
        LibraGpuFrameBoundary::BuildBurst(4, 3, plan.Counter, false, plan));
    TestTrue(TEXT("Normal sampling consumes the counter"), plan.bConsumeCounter);
    TestEqual(TEXT("The deferred births are not lost"), plan.Burst, uint32{12});
    TestTrue(TEXT("Repeating a normal sample is valid"),
        LibraGpuFrameBoundary::BuildBurst(4, 3, plan.Counter, false, plan));
    TestEqual(TEXT("An already consumed counter never repeats its births"), plan.Burst, uint32{0});
    TestFalse(TEXT("Invalid burst arithmetic is not published"),
        LibraGpuFrameBoundary::BuildBurst(std::numeric_limits<double>::max(), 2, 0, false, plan));
    TestEqual(TEXT("A failed burst plan preserves the prior result"), plan.Counter, 4.0);
    TestFalse(TEXT("Force still rejects non-finite burst sources"),
        LibraGpuFrameBoundary::BuildBurst(std::numeric_limits<double>::quiet_NaN(), 1, 0, true, plan));
    return !HasAnyErrors();
}
#endif
