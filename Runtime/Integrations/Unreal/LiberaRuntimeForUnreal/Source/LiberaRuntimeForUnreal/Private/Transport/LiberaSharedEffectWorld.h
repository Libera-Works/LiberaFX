#pragma once
#include "CoreMinimal.h"
#include "liberafx/LbEffectWorld.h"
#include "liberafx/host/LbPreparedPlayback.h"
class ULiberaSpawnableComponent;
class UWorld;

namespace LiberaSharedEffects
{
liberafx::Result Prepare(UWorld *world, const uint8 *bytes, std::size_t size,
                         const liberafx::SpawnableHostPoolOptions &options);
liberafx::Result Acquire(UWorld *world, const uint8 *bytes, std::size_t size,
                         const liberafx::SpawnableHostPoolOptions &options, liberafx::host::PlaybackHost &out);
// #153: the world's prepared pools summed (empty outside a game world).
liberafx::host::PreparedPlaybackStats PreparedStats(UWorld *world);
// #153: frees idle prepared hosts of the world's pools down to `keep` each (0 = each pool's starting capacity).
liberafx::Result TrimPrepared(UWorld *world, std::size_t keep);
bool Queue(ULiberaSpawnableComponent &component, liberafx::SpawnableHost &host, uint64 generation, double time,
           double delta);
// World Field glue (world-layers.md §8), game thread, Unreal units and axes.
// W7a: a shape stays registered until removed (Libera Field Source).
bool SetExternalShape(UWorld *world, uint64 id, const TArray<FString> &tags, const liberafx::ExternalFieldShape &shape);
void RemoveExternalShape(UWorld *world, uint64 id);
// W7b: the published Fields of the world's last Libera frame (Libera Field Receiver).
bool QueryFields(UWorld *world, const TArray<FString> &tags, uint8 mode, uint8 combine, const FVector &location,
                 liberafx::FieldQueryResult &out);
// §8 part 3: pushes the world's rigid bodies with the physics events of a Libera frame.
void ApplyPhysicsEvents(UWorld *world, const liberafx::FieldPhysicsEvent *events, int32 count);
// The physics events of the world's last Libera frame (tests).
int32 LastPhysicsEvents(UWorld *world, TArray<liberafx::FieldPhysicsEvent> &out);
} // namespace LiberaSharedEffects
