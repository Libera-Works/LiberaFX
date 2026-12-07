#pragma once
#include "CoreMinimal.h"
#include "liberafx/host/LbPreparedPlayback.h"
class ULiberaSpawnableComponent;
class UWorld;

namespace LiberaSharedEffects
{
liberafx::Result Prepare(UWorld *world, const uint8 *bytes, std::size_t size,
                         const liberafx::SpawnableHostPoolOptions &options);
liberafx::Result Acquire(UWorld *world, const uint8 *bytes, std::size_t size,
                         const liberafx::SpawnableHostPoolOptions &options, liberafx::host::PlaybackHost &out);
bool Queue(ULiberaSpawnableComponent &component, liberafx::SpawnableHost &host, uint64 generation, double time,
           double delta);
} // namespace LiberaSharedEffects
