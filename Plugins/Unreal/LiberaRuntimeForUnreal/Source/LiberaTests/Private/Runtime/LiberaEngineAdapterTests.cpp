#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaTaskScheduler.h"
#include "LiberaCpuProfiler.h"
#include "Misc/AutomationTest.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include <array>
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEngineTaskTest, "Libera.Runtime.Adapters.EngineTasks",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEngineTaskTest::RunTest(const FString&)
{
    struct FJobState { FEvent* gate; int32 result = 0; };
    auto state = FJobState{FPlatformProcess::GetSynchEventFromPool(true)};
    auto scheduler = FLiberaTaskScheduler{};
    auto adapter = scheduler.GetScheduler();
    auto job = +[](void* raw) noexcept
    {
        auto& jobState = *static_cast<FJobState*>(raw);
        jobState.gate->Wait();
        jobState.result = 7;
    };
    TestTrue(TEXT("UE accepts a native Core job"), adapter.enqueue(adapter.context, job, &state));
    TestFalse(TEXT("Running task object cannot be overwritten"), adapter.enqueue(adapter.context, job, &state));
    state.gate->Trigger();
    scheduler.Wait();
    TestEqual(TEXT("UE worker completed the native job"), state.result, 7);
    TestTrue(TEXT("Engine completion is visible"), scheduler.IsCompleted());
    FPlatformProcess::ReturnSynchEventToPool(state.gate);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaIndependentProfilerTest, "Libera.Runtime.Profiling.IndependentRecording",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaIndependentProfilerTest::RunTest(const FString&)
{
    auto profiler = FLiberaCpuProfiler{};
    auto bytes = std::array<uint8, 12>{};
    bytes[4] = 1;
    profiler.Initialize(TConstArrayView<uint8>(bytes.data(), bytes.size()), 0, false, true);
    {
        auto scope = liberafx::ProfileScope(profiler.GetHooks(), liberafx::ProfileEvent::Evaluate);
    }
    auto values = TArray<FLiberaProfileMeasurement>{};
    auto dropped = uint64{0};
    TestTrue(TEXT("Native measurements do not require Insights"), profiler.Snapshot(values, dropped));
    TestEqual(TEXT("One completed scope is recorded"), values.Num(), 1);
    TestEqual(TEXT("Exact call count"), values[0].Calls, uint64{1});
    TestTrue(TEXT("Exclusive time is bounded by inclusive time"), values[0].ExclusiveNs <= values[0].InclusiveNs);
    return true;
}
#endif
