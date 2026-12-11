#include "LiberaGpuDeferredRetirement.h"
#include "RenderingThread.h"
#include <array>
#include <mutex>
#include <optional>

namespace LiberaGpuPrivate {
struct FRetirement final
{
    // Declared first, destroyed LAST, after buffers/Host/fences.
    std::shared_ptr<void> physicalBudget;
    std::shared_ptr<void> materialLifetime;
    TArray<TRefCountPtr<FRDGPooledBuffer>> buffers;
    TArray<FGPUFenceRHIRef> consumers;
    liberafx::gpu::VerificationHostFrame::Frame host;
};

struct FRetirements final
{
    std::mutex mutex;
    std::array<std::optional<FRetirement>,kLbRetirementCapacity> slots;
    TArray<FRetirement> quarantine;
    bool closing = false;
};

static auto state() -> FRetirements&
{
    // Unknown completion survives shutdown. No destructor/callback into an
    // expired module, no falsely returned physical-capacity reservation.
    static auto* value = new FRetirements();
    return *value;
}

void enqueueRetirement(TArray<TRefCountPtr<FRDGPooledBuffer>> buffers,
    TArray<FGPUFenceRHIRef> consumers, liberafx::gpu::VerificationHostFrame::Frame host,
    std::shared_ptr<void> physicalBudget, std::shared_ptr<void> materialLifetime)
{
    auto pending = FRetirement{std::move(physicalBudget),std::move(materialLifetime),MoveTemp(buffers),MoveTemp(consumers),
        std::move(host)};
    auto& storage = state();
    const auto lock = std::lock_guard<std::mutex>(storage.mutex);
    if (!storage.closing)
    {
        for (auto& slot : storage.slots)
        {
            if (!slot)
            {
                slot.emplace(std::move(pending));
                return;
            }
        }
    }
    // Defensive path: admission reserves the SAME eight whole physical
    // owners before allocation, so a full queue cannot ordinarily overflow.
    // Never discard buffers even if that invariant or shutdown ordering fails.
    storage.quarantine.Add(MoveTemp(pending));
    UE_LOG(LogTemp,Error,TEXT("Private GPU Ribbon retirement unavailable; whole cohort quarantined."));
}

void pollRetirements()
{
    check(IsInRenderingThread());
    auto& storage = state();
    auto completed = std::array<std::optional<FRetirement>,kLbRetirementCapacity>{};
    {
        const auto lock = std::lock_guard<std::mutex>(storage.mutex);
        for (auto index = std::size_t{};index < storage.slots.size();++index)
        {
            auto& slot = storage.slots[index];
            if (!slot)
            {
                continue;
            }
            auto& pending = *slot;
            // EndFrameRT is ONLY a polling cadence, not consumer completion.
            // Last owner death closes CPU admission. Every producer/source
            // read and actually executed raster/copy consumer supplied its OWN
            // fence; all must pass. No extra per-retirement fence/flush/wait.
            auto ready = !pending.consumers.IsEmpty();
            for (const auto& consumer : pending.consumers)
            {
                if (!consumer || !consumer->Poll())
                {
                    ready = false;
                    break;
                }
            }
            if (ready)
            {
                completed[index].emplace(std::move(pending));
                slot.reset();
            }
        }
    }
    // Destruction OUTSIDE the lock. Budget is still held by completed until
    // the whole buffers/Host/fences record is retired at this function's end.
    // Polling fence metadata is not particle/status readback or semantic ACK.
}

void shutdownRetirements()
{
    check(IsInRenderingThread());
    pollRetirements(); // One nonblocking check, NEVER a GPU drain/wait.
    auto& storage = state();
    const auto lock = std::lock_guard<std::mutex>(storage.mutex);
    storage.closing = true;
    for (auto& slot : storage.slots)
    {
        if (slot)
        {
            storage.quarantine.Add(MoveTemp(*slot));
            slot.reset();
        }
    }
}
}
