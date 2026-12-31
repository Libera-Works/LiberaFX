// The step debugger: Core's pipe to the editor and the worker that runs the effect meanwhile.
#include "LiberaStepDebugger.h"

#if PLATFORM_WINDOWS
#include "LiberaTaskScheduler.h"
#include "Windows/WindowsHWrapper.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Live/LbWindowsExecutionDebugClient.h"

namespace {

class FLiberaStepDebugger final : public ILiberaStepDebugger
{
public:
    FLiberaStepDebugger(liberafx::SpawnableHost& host, const liberafx::SpawnableDebugTarget& target, uint64 identity)
        : Host(host), Target(target), Job(host),
          Client(identity, target.hostGeneration, target.scope.containerId, target.scope.instanceId) {}
    ~FLiberaStepDebugger() override
    {
        Client.stop();
        Scheduler.Wait();
        if (bHooked) Host.setDebugHooks(Target, {});
    }
    liberafx::Result Start(const FString& invitation)
    {
        const auto result = Host.setDebugHooks(Target, Client.hooks());
        if (result != liberafx::Result::Ok) return result;
        bHooked = true;
        return Client.start(TCHAR_TO_UTF8(*invitation)) ? liberafx::Result::Ok : liberafx::Result::InvalidArgument;
    }
    liberafx::Result Submit(const FRequest& request) override
    {
        const auto result = Job.submit(request, Scheduler.GetScheduler());
        if (result == liberafx::Result::Ok) Last = request;
        return result;
    }
    bool IsPending() const override { return Job.pending(); }
    bool Poll(liberafx::Result& result) override
    {
        if (!Scheduler.IsCompleted() || Job.poll(result) != liberafx::Result::Ok) return false;
        Scheduler.Wait();
        return true;
    }

private:
    liberafx::SpawnableHost& Host;
    liberafx::SpawnableDebugTarget Target;
    liberafx::host::SpawnableDebugJob Job;
    liberafx::host::WindowsExecutionDebugClient Client;
    FLiberaTaskScheduler Scheduler;
    bool bHooked = false;
};

} // namespace

TSharedPtr<ILiberaStepDebugger, ESPMode::NotThreadSafe> MakeLiberaStepDebugger(liberafx::SpawnableHost& host,
    const liberafx::SpawnableDebugTarget& target, uint64 identity, const FString& invitation, liberafx::Result& result)
{
    auto debugger = MakeShared<FLiberaStepDebugger, ESPMode::NotThreadSafe>(host, target, identity);
    result = debugger->Start(invitation);
    if (result != liberafx::Result::Ok) return nullptr;
    return debugger;
}
#endif
