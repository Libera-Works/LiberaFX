#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaTaskScheduler.h"
#include "Misc/AutomationTest.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"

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
#endif
