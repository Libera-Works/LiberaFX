#pragma once
#include "CoreMinimal.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include "liberafx/engine/Host/LbStage.h"
class FLiberaStage;
class ULiberaGlobals;
class ULiberaEffectComponent;
class UWorld;

namespace LiberaSharedEffects
{
// The pools belong to the effect's asset (ULiberaSpawnableAsset::HoldPlans), and outlive a world.
// refusal: what the user should read about the memory budget that refused it, once; else nullptr.
liberafx::Result Prepare(UWorld *world, const std::shared_ptr<const liberafx::host::EffectPlan> &plan,
                         const liberafx::SpawnableHostPoolOptions &options, const char *&refusal);
liberafx::Result Acquire(UWorld *world, const std::shared_ptr<const liberafx::host::EffectPlan> &plan,
                         const liberafx::SpawnableHostPoolOptions &options, liberafx::host::PlaybackHost &out);
// #251: where the last shared frame's game-thread time went, in seconds: gathering the queued effects (and scene
// depth), the effect world's advance (its phases in World), and completing each component's frame (render hand-off).
struct FFrameTimings
{
    double Gather = 0, Advance = 0, Complete = 0;
    liberafx::EffectWorldStats World;
    // #256: Complete broken down (LiberaHandoffTimings::EStage order), seconds summed over the frame's components.
    double Stages[9]{};
    // #256 async advance: how long the game thread waited for the advance (it ran on a task while the game went on).
    double Wait = 0;
};
LIBERARUNTIMEFORUNREAL_API bool LastFrameTimings(UWorld *world, FFrameTimings &out);
// #153: the game's prepared pools summed (empty outside a game world).
liberafx::host::PreparedPlaybackStats PreparedStats(UWorld *world);
// #153: frees idle prepared hosts of the game's pools down to `keep` each (0 = each pool's starting capacity).
liberafx::Result TrimPrepared(UWorld *world, std::size_t keep);
// Whether the effects of this world's game are with another thread now; it does not wait.
bool IsAdvancing(UWorld *world);
struct FState;
// #574: the stage of the game that this world belongs to, or of the world itself when no game runs in it. Null: the game is over.
TSharedPtr<FLiberaStage> StageOf(UWorld *world);
// The component's effect advances in the next frame of its world. In a world that is not shared (the editor's own) it advances here
// and now, by itself, and the handlers are called: `alone` is the effect world that this component then keeps.
liberafx::Result Add(ULiberaEffectComponent &component, liberafx::Player &player, const FLiberaStage &stage, double delta, double timeScale,
                     TSharedPtr<FState> &alone);
// The component's picture is made before the frame goes to the renderer (the world's end-of-frame updates), once however many
// calls changed it, and not at all if the effect advances before.
void DrawLater(ULiberaEffectComponent &component);
// #290: every effect of the world reads and sends to this game's globals from the next advance on.
void UseGlobals(UWorld *world, const std::shared_ptr<liberafx::GlobalGameIo> &store);
// #179: lets a world that is not a game world (the editor preview's isolated scene) share one effect world, so the
// preview's instances merge into World Fields as game instances do. Game worlds always share.
LIBERARUNTIMEFORUNREAL_API void EnableSharedWorld(UWorld *world);
// True when the effects of this world advance together, in its shared effect world.
bool IsSharedWorld(UWorld *world);
// #179: one frame of this world now, for the effects that asked for it (the editor preview steps its instances together, several
// times a tick while it catches up). Not inside a handler.
LIBERARUNTIMEFORUNREAL_API void AdvanceNow(UWorld *world);
// #256: waits for the world's advance in flight (libera.Threads.AsyncAdvance), so the game thread may touch effects and
// the world's Fields; free while none is in flight. Every component call and world glue function above calls it.
void JoinAdvance(UWorld *world);
// Of all worlds since the start (tests): advances started on a task, and how often JoinAdvance met one in flight.
struct FAdvanceCounts
{
    uint64 Started = 0, Joined = 0;
};
LIBERARUNTIMEFORUNREAL_API const FAdvanceCounts &AdvanceCounts();
// #179: a world enabled by EnableSharedWorld starts over (the preview restarts its instances): what the last run left
// in it, such as lingering wind, does not reach the replay. Game worlds are never reset.
LIBERARUNTIMEFORUNREAL_API void ResetSharedWorld(UWorld *world);
// World Field glue (world-layers.md §8), game thread, Unreal units and axes.
// W7a: a shape stays registered until removed (Libera Field Source).
// #593: tags, names and attributes are shared names (Components/LiberaSharedNameList.h).
bool SetExternalShape(UWorld *world, uint64 id, liberafx::SharedNames tags, const liberafx::ExternalFieldShape &shape);
void RemoveExternalShape(UWorld *world, uint64 id);
// #201 Shared Point Sets (shared-point-sets.md §8), game thread, Unreal units and axes (the world's basis). The next
// Libera frame hands every effect that reads `name` the points of all its publishers. Points.Num() 0 removes the
// publisher from the name; values: Points.Num() x attribute count x 4 floats.
bool SetSharedPoints(UWorld *world, uint64 publisher, liberafx::NameId name, const TArray<FVector> &points,
                     const TArray<uint64> &ids, liberafx::SharedNames attributes, const TArray<float> &values);
// Removes a publisher from every name (a Libera Point Source that is destroyed).
void RemoveSharedPointPublisher(UWorld *world, uint64 publisher);
bool SharedPointStats(UWorld *world, const FString &name, liberafx::shared_points::NameStats &out);
// #203 stage C: the shared names effects read at the last Libera frame that nothing publishes (dangling reads).
int32 DanglingSharedReads(UWorld *world, TArray<FString> &out);
// W7b: the published Fields of the world's last Libera frame (Libera Field Receiver).
bool QueryFields(UWorld *world, liberafx::SharedNames tags, uint8 mode, uint8 combine, const FVector &location,
                 liberafx::FieldQueryResult &out);
// §8 part 3: pushes the world's rigid bodies with the physics events of a Libera frame.
void ApplyPhysicsEvents(UWorld *world, const liberafx::FieldPhysicsEvent *events, int32 count);
// The physics events of the world's last Libera frame (tests).
LIBERARUNTIMEFORUNREAL_API int32 LastPhysicsEvents(UWorld *world, TArray<liberafx::FieldPhysicsEvent> &out);
} // namespace LiberaSharedEffects
