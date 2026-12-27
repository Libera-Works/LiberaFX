#include "LiberaTaskScheduler.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"

FLiberaTaskScheduler::~FLiberaTaskScheduler() { Wait(); }

auto FLiberaTaskScheduler::GetScheduler() -> liberafx::JobScheduler
{
    return {&Enqueue, this};
}

bool FLiberaTaskScheduler::IsCompleted() const
{
    return !task.IsValid() || task.IsCompleted();
}

void FLiberaTaskScheduler::Wait()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_TaskWait);
    if (task.IsValid()) task.Wait();
    task = {};
}

auto FLiberaTaskScheduler::Enqueue(void* context, liberafx::Job job, void* data) noexcept -> bool
{
    if (context == nullptr || job == nullptr) return false;
    auto scheduler = static_cast<FLiberaTaskScheduler*>(context);
    if (!scheduler->IsCompleted()) return false;
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_TaskLaunch);
    scheduler->task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [job, data]
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_WorkerTask);
        job(data);
    });
    return true;
}

static TAutoConsoleVariable<int32> CVarLiberaThreadLanes(TEXT("libera.Threads.Lanes"), 0,
    TEXT("Threads LIBERA FX may use for effects and large particle systems, the calling thread included. ")
    TEXT("0 = automatic (task graph workers + 1, at most 16), 1 = one thread."),
    ECVF_Default);

auto FLiberaTaskScheduler::GetGameThreads() -> liberafx::Threads
{
    auto lanes = CVarLiberaThreadLanes.GetValueOnAnyThread();
    if (lanes <= 0) lanes = FTaskGraphInterface::Get().GetNumWorkerThreads() + 1;
    lanes = FMath::Clamp(lanes, 1, static_cast<int32>(liberafx::kLbMaxThreadLanes));
    if (lanes <= 1 || !FApp::ShouldUseThreadingForPerformance()) return {};
    return {static_cast<uint32_t>(lanes), &RunParallelFor, nullptr, &RunInBackground, nullptr};
}

auto FLiberaTaskScheduler::RunInBackground(void*, liberafx::ParallelTask task, void* context) noexcept -> bool
{
    // #259: work that must not hold up a frame (the prepared-host pools' growth and freeing), as a background task.
    UE::Tasks::Launch(UE_SOURCE_LOCATION, [task, context]
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_BackgroundJob);
        task(context, 0);
    }, LowLevelTasks::ETaskPriority::BackgroundNormal);
    return true;
}

void FLiberaTaskScheduler::RunParallelFor(void*, uint32 count, liberafx::ParallelTask task, void* context) noexcept
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_ParallelFor);
    // #394: with fewer than two indices for each worker, each index is a task of its own. Else a worker that asks for one lane more
    // than there are workers gets two lanes in each task, and half of the workers stay idle. More indices are jobs, not lanes:
    // the engine puts those together itself, which costs less on many cores.
    const auto lanes = static_cast<int32>(count) < 2 * FTaskGraphInterface::Get().GetNumWorkerThreads();
    ParallelFor(TEXT("LiberaFX"), static_cast<int32>(count), 1, [task, context](int32 index)
    {
        task(context, static_cast<uint32_t>(index));
    }, lanes ? EParallelForFlags::Unbalanced : EParallelForFlags::None);
}
