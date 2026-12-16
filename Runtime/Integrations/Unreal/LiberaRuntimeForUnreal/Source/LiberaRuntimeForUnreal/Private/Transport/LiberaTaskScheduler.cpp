#include "LiberaTaskScheduler.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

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

auto FLiberaTaskScheduler::GetLaneScheduler() -> liberafx::JobScheduler
{
    return {&EnqueueLane, nullptr};
}

auto FLiberaTaskScheduler::EnqueueLane(void*, liberafx::Job job, void* data) noexcept -> bool
{
    if (job == nullptr) return false;
    UE::Tasks::Launch(UE_SOURCE_LOCATION, [job, data]
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuParticleLane);
        job(data);
    });
    return true;
}
