#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "liberafx/engine/Host/LbJobScheduler.h"
#include "liberafx/engine/Host/LbThreads.h"

// One owner thread submits/waits; task bodies run on UE workers.
class LIBERARUNTIMEFORUNREAL_API FLiberaTaskScheduler final
{
public:
    ~FLiberaTaskScheduler();
    FLiberaTaskScheduler() = default;
    FLiberaTaskScheduler(const FLiberaTaskScheduler&) = delete;
    FLiberaTaskScheduler& operator=(const FLiberaTaskScheduler&) = delete;
    auto GetScheduler() -> liberafx::JobScheduler;
    // #251 (docs/design/thread-provider.md): the threads LIBERA FX may use, as ParallelFor on the task graph (the
    // calling thread helps). Lanes: the console variable libera.Threads.Lanes (0 automatic = task graph workers + 1,
    // at most 16; 1 = one thread). Used by the shared effect world and by components advancing on their own.
    // #259: background = a UE background task (the prepared-host pools grow and free hosts there).
    static auto GetGameThreads() -> liberafx::Threads;
    bool IsCompleted() const;
    void Wait();

private:
    static auto Enqueue(void* context, liberafx::Job job, void* data) noexcept -> bool;
    static void RunParallelFor(void* user, uint32 count, liberafx::ParallelTask task, void* context) noexcept;
    static auto RunInBackground(void* user, liberafx::ParallelTask task, void* context) noexcept -> bool;
    UE::Tasks::FTask task;
};
