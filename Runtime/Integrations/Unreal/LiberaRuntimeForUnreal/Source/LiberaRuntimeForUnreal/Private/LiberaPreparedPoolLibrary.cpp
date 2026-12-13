#include "LiberaPreparedPoolLibrary.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "LiberaSharedEffectWorld.h"

namespace
{
UWorld* GameWorld(const UObject* context)
{
    auto* world = GEngine ? GEngine->GetWorldFromContextObject(context, EGetWorldErrorMode::ReturnNull) : nullptr;
    return world && world->IsGameWorld() ? world : nullptr;
}
}

bool ULiberaPreparedPoolLibrary::TrimPreparedPools(const UObject* WorldContextObject, int32 Keep)
{
    auto* world = GameWorld(WorldContextObject);
    if (!world) return false;
    return LiberaSharedEffects::TrimPrepared(world, static_cast<std::size_t>(FMath::Max(0, Keep))) ==
           liberafx::Result::Ok;
}

bool ULiberaPreparedPoolLibrary::GetPreparedPoolStatistics(const UObject* WorldContextObject,
    FLiberaPreparedPoolStatistics& Out)
{
    Out = FLiberaPreparedPoolStatistics{};
    auto* world = GameWorld(WorldContextObject);
    if (!world) return false;
    const auto prepared = LiberaSharedEffects::PreparedStats(world);
    Out.Pools = int32(prepared.pools);
    Out.Hosts = int64(prepared.hosts);
    Out.Active = int64(prepared.active);
    Out.Idle = int64(prepared.available);
    Out.Growths = int64(prepared.growths);
    Out.Exhausted = int64(prepared.exhausted);
    Out.ReservedBytes = int64(prepared.reservedBytes);
    Out.MemoryBudgetBytes = int64(FMath::Min<uint64>(prepared.memoryBudgetBytes, uint64(MAX_int64)));
    Out.Trimmed = int64(prepared.trimmed);
    Out.PeakHosts = int64(prepared.peakHosts);
    Out.PeakActive = int64(prepared.peakActive);
    return true;
}
