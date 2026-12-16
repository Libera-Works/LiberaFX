#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "liberafx/platform/LbJobScheduler.h"

// One owner thread submits/waits; task bodies run on UE workers.
class LIBERARUNTIMEFORUNREAL_API FLiberaTaskScheduler final
{
public:
    ~FLiberaTaskScheduler();
    FLiberaTaskScheduler() = default;
    FLiberaTaskScheduler(const FLiberaTaskScheduler&) = delete;
    FLiberaTaskScheduler& operator=(const FLiberaTaskScheduler&) = delete;
    auto GetScheduler() -> liberafx::JobScheduler;
    // #151 part 3: lanes of one CPU Particle system's Update as UE tasks, any number at once. The runtime joins every
    // accepted job before the host's advance returns, so the tasks need no owner.
    static auto GetLaneScheduler() -> liberafx::JobScheduler;
    bool IsCompleted() const;
    void Wait();

private:
    static auto Enqueue(void* context, liberafx::Job job, void* data) noexcept -> bool;
    static auto EnqueueLane(void* context, liberafx::Job job, void* data) noexcept -> bool;
    UE::Tasks::FTask task;
};
