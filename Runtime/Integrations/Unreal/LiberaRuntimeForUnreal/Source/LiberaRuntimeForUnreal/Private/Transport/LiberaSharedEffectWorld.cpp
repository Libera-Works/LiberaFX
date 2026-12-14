#include "LiberaSharedEffectWorld.h"
#include "Transport/LiberaQualityContext.h"
#include "liberafx/LbRuntimeProfile.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableComponent.h"
#include "Tasks/Task.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "CollisionQueryParams.h"
#include "WorldCollision.h"
#include "liberafx/LbEffectWorld.h"
#include <array>

namespace LiberaSharedEffects
{
struct FPending
{
    TWeakObjectPtr<ULiberaSpawnableComponent> Component;
    liberafx::SpawnableHost *Host = nullptr;
    uint64 Generation = 0;
    double Time = 0, Delta = 0;
};
static bool Enqueue(void *, liberafx::Job job, void *data) noexcept;
struct FState
{
    liberafx::host::PreparedPlaybackCache Prepared;
    std::unique_ptr<liberafx::EffectWorld> Executor;
    TArray<FPending> Pending, Ready;
    std::array<liberafx::EffectFrame, 1024> Frames{};
    std::array<std::size_t, 1024> Indices{};
    // World Field glue: the effects' host coordinates (taken from the hosts that advance).
    liberafx::CoordinateBasis Basis = liberafx::CoordinateBasis::unreal();
    bool bMixedBasisWarned = false; // #162: one world = one basis
    TArray<liberafx::FieldPhysicsEvent> LastPhysics;
    bool bEnabledOutsideGame = false; // #179 EnableSharedWorld
    FState()
    {
        Pending.Reserve(1024);
        Ready.Reserve(1024);
        auto options = liberafx::EffectWorldOptions{};
        options.maximumEffects = static_cast<std::size_t>(LiberaRuntimeProfileLimit(
            static_cast<int32>(liberafx::profile::Limit::MaxEffects), options.maximumEffects)); // #109
        options.scheduler = {Enqueue, nullptr};
        liberafx::EffectWorld::create(options, Executor);
    }
};
// The engine owns the workers. Core bounds submitted consumer tasks for the
// complete world and joins them before any UObject/render/event operation.
static bool Enqueue(void *, liberafx::Job job, void *data) noexcept
{
    UE::Tasks::Launch(UE_SOURCE_LOCATION, [job, data] { job(data); });
    return true;
}
class FWorlds
{
    TMap<TWeakObjectPtr<UWorld>, TSharedPtr<FState>> States;
    FDelegateHandle TickHandle, CleanupHandle;

  public:
    FWorlds()
    {
        TickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWorlds::Tick);
        CleanupHandle = FWorldDelegates::OnWorldCleanup.AddRaw(this, &FWorlds::Cleanup);
    }
    ~FWorlds()
    {
        FWorldDelegates::OnWorldPostActorTick.Remove(TickHandle);
        FWorldDelegates::OnWorldCleanup.Remove(CleanupHandle);
    }
    TSharedPtr<FState> Share(UWorld *world)
    {
        return States.FindRef(world);
    }
    FState *Find(UWorld *world)
    {
        auto *found = States.Find(world);
        return found ? found->Get() : nullptr;
    }
    FState &Get(UWorld *world)
    {
        auto &value = States.FindOrAdd(world);
        if (!value)
        {
            value = MakeShared<FState>();
        }
        return *value;
    }
    void Cleanup(UWorld *world, bool, bool)
    {
        States.Remove(world);
    }
    void Tick(UWorld *world, ELevelTick, float)
    {
        auto lifetime = States.FindRef(world);
        auto *state = lifetime.Get();
        if (!state)
        {
            return;
        }
        // #153: automatic shrinking of grown pools (off unless the profile sets preparedPoolIdleTrimSeconds).
        (void)state->Prepared.update();
        Advance(world, *state);
    }
    void Advance(UWorld *world, FState &stateRef)
    {
        auto *state = &stateRef;
        if (state->Pending.IsEmpty() || !state->Executor)
        {
            return;
        }
        Swap(state->Pending, state->Ready);
        auto count = std::size_t{};
        for (auto i = 0; i < state->Ready.Num(); ++i)
        {
            const auto &next = state->Ready[i];
            state->Indices[i] = SIZE_MAX;
            auto *component = next.Component.Get();
            if (component && component->SharedFrameIsCurrent(next.Host, next.Generation))
            {
                // World Field (#92): effect world is host world under the basis; each system is placed by
                // its Draw Matrix (an effect that follows its actor wires Owner Matrix into it).
                if (count == 0) state->Basis = next.Host->coordinateBasis();
                else if (!state->bMixedBasisWarned &&
                    !liberafx::sameCoordinateBasis(state->Basis, next.Host->coordinateBasis()))
                {
                    // #162: Fields, queries and physics events of the world use the first host's basis.
                    state->bMixedBasisWarned = true;
                    UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: effects with different Effect Axes or Host Units Per Metre "
                        "share one world; its Fields and physics use the first effect's. Give them the same basis."));
                }
                state->Indices[i] = count;
                state->Frames[count++] = {next.Host, next.Time, next.Delta};
            }
        }
        const auto status = state->Executor->advance(state->Frames.data(), count);
        state->LastPhysics.Reset();
        if (status == liberafx::Result::Ok)
        {
            // Published Fields with "Also push engine physics" (world-layers.md §8 part 3).
            const auto events = state->Executor->physicsEvents(nullptr, 0, state->Basis);
            if (events != 0)
            {
                state->LastPhysics.SetNum(static_cast<int32>(FMath::Min<std::size_t>(events, 256)));
                state->Executor->physicsEvents(state->LastPhysics.GetData(), state->LastPhysics.Num(), state->Basis);
                ApplyPhysicsEvents(world, state->LastPhysics.GetData(), state->LastPhysics.Num());
            }
        }
        for (auto i = 0; i < state->Ready.Num(); ++i)
        {
            const auto next = state->Ready[i];
            const auto index = state->Indices[i];
            auto *component = next.Component.Get();
            if (index < count && component && component->SharedFrameIsCurrent(next.Host, next.Generation))
            {
                const auto result = status == liberafx::Result::Ok ? state->Frames[index].result
                                                                   : next.Host->advance(next.Time, next.Delta);
                component->CompleteSharedFrame(next.Host, next.Generation, next.Delta, static_cast<uint8>(result),
                                               static_cast<int32>(count));
            }
        }
        state->Ready.Reset();
    }
};
static FWorlds &Worlds()
{
    static FWorlds value;
    return value;
}
void EnableSharedWorld(UWorld *world)
{
    if (IsInGameThread() && world) Worlds().Get(world).bEnabledOutsideGame = true;
}
bool IsSharedWorld(UWorld *world)
{
    if (!world) return false;
    if (world->IsGameWorld()) return true;
    auto *state = Worlds().Find(world);
    return state && state->bEnabledOutsideGame;
}
void ResetSharedWorld(UWorld *world)
{
    if (!IsInGameThread() || !world || world->IsGameWorld()) return;
    auto *state = Worlds().Find(world);
    if (!state || !state->bEnabledOutsideGame) return;
    AdvanceNow(world);
    auto options = liberafx::EffectWorldOptions{};
    options.maximumEffects = static_cast<std::size_t>(LiberaRuntimeProfileLimit(
        static_cast<int32>(liberafx::profile::Limit::MaxEffects), options.maximumEffects)); // #109
    options.scheduler = {Enqueue, nullptr};
    auto fresh = std::unique_ptr<liberafx::EffectWorld>{};
    if (liberafx::EffectWorld::create(options, fresh) == liberafx::Result::Ok) state->Executor = MoveTemp(fresh);
}
void AdvanceNow(UWorld *world)
{
    if (!IsInGameThread() || !world) return;
    // The state stays alive through the advance even if an event handler tears the world's state down.
    auto &worlds = Worlds();
    auto lifetime = worlds.Share(world);
    if (lifetime) worlds.Advance(world, *lifetime);
}
liberafx::Result Prepare(UWorld *world, const uint8 *bytes, std::size_t size,
                         const liberafx::SpawnableHostPoolOptions &options)
{
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    auto &prepared = Worlds().Get(world).Prepared;
    // #153: the platform profile caps how far pools grow (preparedHostPool) and what they hold (preparedPoolMemoryMiB).
    const auto maximum = LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedHostPool), 0);
    const auto mebibytes =
        LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedPoolMemoryMiB), 0);
    prepared.setLimits(static_cast<std::size_t>(FMath::Min<uint64>(maximum, liberafx::kLbMaxPreparedHosts)), 0,
                       mebibytes > MAX_uint64 / (1024 * 1024) ? MAX_uint64 : mebibytes * 1024 * 1024);
    prepared.setIdleTrimSeconds(static_cast<double>(
        LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedPoolIdleTrimSeconds), 0)));
    return prepared.prepare(bytes, size, options);
}
liberafx::Result TrimPrepared(UWorld *world, std::size_t keep)
{
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    auto *state = Worlds().Find(world);
    return state ? state->Prepared.trim(keep) : liberafx::Result::Ok;
}
liberafx::Result Acquire(UWorld *world, const uint8 *bytes, std::size_t size,
                         const liberafx::SpawnableHostPoolOptions &options, liberafx::host::PlaybackHost &out)
{
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    auto *state = Worlds().Find(world);
    return state ? state->Prepared.acquire(bytes, size, options, out) : liberafx::Result::NotReady;
}
liberafx::host::PreparedPlaybackStats PreparedStats(UWorld *world)
{
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return {};
    }
    auto *state = Worlds().Find(world);
    return state ? state->Prepared.stats() : liberafx::host::PreparedPlaybackStats{};
}
namespace
{
// Tags as UTF-8 C strings for the core (at most 64).
struct FTagList
{
    TArray<FTCHARToUTF8> Storage;
    TArray<const char *> Pointers;
    explicit FTagList(const TArray<FString> &tags)
    {
        for (const auto &tag : tags)
            if (!tag.IsEmpty() && Pointers.Num() < 64) Storage.Emplace(*tag);
        for (const auto &item : Storage) Pointers.Add(item.Get());
    }
};
} // namespace
bool SetExternalShape(UWorld *world, uint64 id, const TArray<FString> &tags, const liberafx::ExternalFieldShape &shape)
{
    if (!IsInGameThread() || !world || !world->IsGameWorld()) return false;
    auto &state = Worlds().Get(world);
    if (!state.Executor) return false;
    const auto list = FTagList(tags);
    return state.Executor->setExternalShape(id, list.Pointers.GetData(), list.Pointers.Num(), shape, state.Basis) ==
           liberafx::Result::Ok;
}
void RemoveExternalShape(UWorld *world, uint64 id)
{
    if (!IsInGameThread() || !world) return;
    if (auto *state = Worlds().Find(world); state && state->Executor) state->Executor->removeExternalShape(id);
}
bool QueryFields(UWorld *world, const TArray<FString> &tags, uint8 mode, uint8 combine, const FVector &location,
                 liberafx::FieldQueryResult &out)
{
    out = {};
    if (!IsInGameThread() || !world) return false;
    auto *state = Worlds().Find(world);
    if (!state || !state->Executor) return false;
    const auto list = FTagList(tags);
    const double position[3] = {location.X, location.Y, location.Z};
    return state->Executor->queryFields(list.Pointers.GetData(), list.Pointers.Num(), mode, combine, position, state->Basis,
                                        out) == liberafx::Result::Ok;
}
int32 LastPhysicsEvents(UWorld *world, TArray<liberafx::FieldPhysicsEvent> &out)
{
    out.Reset();
    if (auto *state = world ? Worlds().Find(world) : nullptr) out = state->LastPhysics;
    return out.Num();
}
void ApplyPhysicsEvents(UWorld *world, const liberafx::FieldPhysicsEvent *events, int32 count)
{
    if (!world || !events) return;
    for (auto index = 0; index < count; ++index)
    {
        const auto &event = events[index];
        const auto center = FVector(event.position[0], event.position[1], event.position[2]);
        const auto axis = FVector(event.direction[0], event.direction[1], event.direction[2]);
        if (!(event.radius > 0) || event.strength == 0) continue;
        TArray<FOverlapResult> overlaps;
        world->OverlapMultiByObjectType(overlaps, center, FQuat::Identity, FCollisionObjectQueryParams::AllDynamicObjects,
                                        FCollisionShape::MakeSphere(static_cast<float>(event.radius)));
        TSet<UPrimitiveComponent *> pushed;
        for (const auto &overlap : overlaps)
        {
            auto *body = overlap.GetComponent();
            if (!body || !body->IsSimulatingPhysics() || pushed.Contains(body)) continue;
            pushed.Add(body);
            const auto offset = body->GetComponentLocation() - center;
            const auto distance = offset.Size();
            const auto weight = FMath::Clamp(1.0 - distance / event.radius, 0.0, 1.0);
            // Libera's push: 0 toward the center (Strength > 0 pulls), 1 along the direction, 2 around it.
            auto direction = FVector::ZeroVector;
            if (event.forceMode == 1) direction = axis;
            else if (event.forceMode == 2) direction = FVector::CrossProduct(axis, offset).GetSafeNormal();
            else direction = -offset.GetSafeNormal();
            const auto push = direction * event.strength * weight;
            if (event.impulse) body->AddImpulse(push, NAME_None, true);
            else body->AddForce(push, NAME_None, true);
        }
    }
}
bool Queue(ULiberaSpawnableComponent &component, liberafx::SpawnableHost &host, uint64 generation, double time,
           double delta)
{
    auto *world = component.GetWorld();
    if (!IsSharedWorld(world) || !host.supportsSharedExecution())
    {
        return false;
    }
    auto &state = Worlds().Get(world);
    if (state.Pending.Num() == 1024)
    {
        return false;
    }
    for (const auto &entry : state.Pending)
    {
        if (entry.Host == &host)
        {
            return false;
        }
    }
    if (!state.Executor)
    {
        auto options = liberafx::EffectWorldOptions{};
        options.maximumEffects = static_cast<std::size_t>(LiberaRuntimeProfileLimit(
            static_cast<int32>(liberafx::profile::Limit::MaxEffects), options.maximumEffects)); // #109
        options.scheduler = {Enqueue, nullptr};
        if (liberafx::EffectWorld::create(options, state.Executor) != liberafx::Result::Ok)
        {
            return false;
        }
    }
    state.Pending.Add({&component, &host, generation, time, delta});
    return true;
}
} // namespace LiberaSharedEffects
