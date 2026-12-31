#if WITH_DEV_AUTOMATION_TESTS
#include "Render/LiberaGpuFrameBoundary.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFrameBoundaryTest,
    "Libera.Runtime.Gpu.FrameBoundary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFrameBoundaryTest::RunTest(const FString&)
{
    using namespace LiberaGpuFrameBoundary;
    TestTrue(TEXT("A frame may stand still"), CanStage(2, 2));
    TestTrue(TEXT("A frame can advance"), CanStage(2.5, 2));
    TestFalse(TEXT("A frame cannot rewind"), CanStage(1.5, 2));
    TestFalse(TEXT("A non-finite previous time cannot admit a frame"), CanStage(2, std::numeric_limits<double>::quiet_NaN()));
    TestFalse(TEXT("A non-finite current time cannot admit a frame"), CanStage(std::numeric_limits<double>::infinity(), 2));
    TestFalse(TEXT("Elapsed time must fit the float of a step"), CanStage(std::numeric_limits<double>::max(), 0));

    auto plan = FBurstPlan{};
    TestTrue(TEXT("A new counter is read"), BuildBurst(4, 3, 0, plan));
    TestEqual(TEXT("It gives its births"), plan.Burst, uint32{12});
    TestTrue(TEXT("The same counter is read again"), BuildBurst(4, 3, plan.Counter, plan));
    TestEqual(TEXT("It never repeats its births"), plan.Burst, uint32{0});
    TestFalse(TEXT("Invalid burst arithmetic is not published"), BuildBurst(std::numeric_limits<double>::max(), 2, 0, plan));
    TestFalse(TEXT("A non-finite burst source is refused"), BuildBurst(std::numeric_limits<double>::quiet_NaN(), 1, 0, plan));
    TestEqual(TEXT("A failed burst plan preserves the prior result"), plan.Counter, 4.0);
    return !HasAnyErrors();
}
#endif
