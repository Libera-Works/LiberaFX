#pragma once
#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"
#include <atomic>

// #256: where the shared frame's completion (the hand-off to rendering) spends its time, summed over every component
// of the frame. Reset by the shared effect world before it completes the components; read into FFrameTimings.
namespace LiberaHandoffTimings
{
enum class EStage : uint8
{
    Events,       // the instances that began and ended, to what draws them
    Statistics,   // ReportStatistics (#128)
    Stage,        // StageUpdate: every renderer's render data (includes the sprite stages below)
    SpriteRead,   // CPU sprites: reading the live particles from the host
    SpritePack,   // CPU sprites: packing them for the GPU sprite chain, bounds
    SpriteSubmit, // CPU sprites: the primitive (create, bounds, visibility) and the render-thread write
    Issue,        // IssueGpuFrame
    Broadcast,    // Follow: the properties that mirror the play
    Prepare,      // #256: the parallel phase before the components complete
    Count
};
// One of each in the whole process, also for the test module: an inline variable is another one in every DLL.
extern LIBERARUNTIMEFORUNREAL_API std::atomic<uint64> GCycles[static_cast<int32>(EStage::Count)];
inline void Reset()
{
    for (auto& cycles : GCycles) cycles.store(0, std::memory_order_relaxed);
}
inline double Seconds(EStage stage)
{
    return FPlatformTime::ToSeconds64(GCycles[static_cast<int32>(stage)].load(std::memory_order_relaxed));
}
// Tests: a digest of the render data the game thread hands on (MixDigest, only while GDigestEnabled) and how many CPU
// sprite draws took prepared data.
extern LIBERARUNTIMEFORUNREAL_API std::atomic<bool> GDigestEnabled;
extern LIBERARUNTIMEFORUNREAL_API std::atomic<uint64> GDigest;
extern LIBERARUNTIMEFORUNREAL_API std::atomic<uint64> GPreparedTaken;
// Tests, #394: how often a Procedural Material was written into the material of a draw, and how many CPU sprite particles
// were prepared with the values that a material reads from the CPU.
extern LIBERARUNTIMEFORUNREAL_API std::atomic<uint64> GMaterialWrites;
extern LIBERARUNTIMEFORUNREAL_API std::atomic<uint64> GValueParticles;
inline void MixDigest(const void* data, SIZE_T size)
{
    if (!GDigestEnabled.load(std::memory_order_relaxed)) return;
    auto hash = GDigest.load(std::memory_order_relaxed);
    const auto* bytes = static_cast<const uint8*>(data);
    for (SIZE_T index = 0; index < size; ++index) hash = (hash ^ bytes[index]) * 1099511628211ull;
    GDigest.store(hash, std::memory_order_relaxed);
}
struct FScope
{
    EStage Stage;
    uint64 Start;
    explicit FScope(EStage stage) : Stage(stage), Start(FPlatformTime::Cycles64()) {}
    ~FScope()
    {
        GCycles[static_cast<int32>(Stage)].fetch_add(FPlatformTime::Cycles64() - Start, std::memory_order_relaxed);
    }
};
} // namespace LiberaHandoffTimings
