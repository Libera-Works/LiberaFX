#include "LiberaSharedEffectWorld.h"
#include "Transport/LiberaTaskScheduler.h"
#include "Transport/LiberaQualityContext.h"
#include "liberafx/LbRuntimeProfile.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "LiberaSpawnableComponent.h"
#include "Tasks/Task.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "CollisionQueryParams.h"
#include "WorldCollision.h"
#include "liberafx/LbEffectWorld.h"
#include "Transport/LiberaSceneDepthForCpu.h"
#include "Transport/LiberaHandoffTimings.h"
#include "HAL/IConsoleManager.h"
#include <array>

namespace LiberaSharedEffects
{
// #256: off reads and packs every component's render data on the game thread while it completes the component (the
// reference the thread provider test compares the prepared render data against).
static TAutoConsoleVariable<int32> CVarLiberaPrepareRender(TEXT("libera.Threads.PrepareRender"), 1,
    TEXT("#256: 1 (default) reads and packs the render data of every effect of a shared frame on the game's threads before ")
    TEXT("the game thread completes them; 0 does it on the game thread, one effect after another."));
struct FPending
{
    TWeakObjectPtr<ULiberaSpawnableComponent> Component;
    liberafx::SpawnableHost *Host = nullptr;
    uint64 Generation = 0;
    double Time = 0, Delta = 0;
};
struct FState
{
    liberafx::host::PreparedPlaybackCache Prepared;
    std::unique_ptr<liberafx::EffectWorld> Executor;
    TArray<FPending> Pending, Ready;
    // #256: the components whose render data the game's threads prepare after the advance (resolved on the game thread).
    struct FPrepare
    {
        ULiberaSpawnableComponent* Component;
        liberafx::SpawnableHost* Host;
        uint64 Generation;
    };
    TArray<FPrepare> Prepares;
    std::array<liberafx::EffectFrame, 1024> Frames{};
    std::array<std::size_t, 1024> Indices{};
    // World Field glue: the effects' host coordinates (taken from the hosts that advance).
    liberafx::CoordinateBasis Basis = liberafx::CoordinateBasis::unreal();
    bool bMixedBasisWarned = false; // #162: one world = one basis
    TArray<liberafx::FieldPhysicsEvent> LastPhysics;
    bool bEnabledOutsideGame = false; // #179 EnableSharedWorld
    // #175: the scene depth Collide Scene Depth reads, read back from the world's views while an effect needs it.
    TUniquePtr<FLiberaSceneDepthReadback> SceneDepth;
    FLiberaSceneDepthImage SceneDepthImage;
    bool bSceneDepthSet = false;
    bool bSceneDepthReading = false;
    bool bSceneDepthTestImage = false; // SetImageForTest: SceneDepthImage is the tests' and stays
    // #203 stage C: shared names effects read with nothing publishing them, by the advance they were first seen.
    int64 Advances = 0;
    uint64 BudgetSerial = MAX_uint64; // #233: the profile serial the budget was last read at
    LiberaSharedEffects::FFrameTimings Timings; // #251
    TMap<FString, int64> DanglingSince;
    TSet<FString> DanglingWarned;
    FState()
    {
        Pending.Reserve(1024);
        Ready.Reserve(1024);
        Prepares.Reserve(1024);
        auto options = liberafx::EffectWorldOptions{};
        options.maximumEffects = static_cast<std::size_t>(LiberaRuntimeProfileLimit(
            static_cast<int32>(liberafx::profile::Limit::MaxEffects), options.maximumEffects)); // #109
        options.threads = FLiberaTaskScheduler::GetGameThreads(); // #251
        if (liberafx::EffectWorld::create(options, Executor) == liberafx::Result::Ok) ApplyLiberaRuntimeProfileBudget(*Executor); // #233
    }
};
void UpdateSceneDepth(UWorld *world, FState &state, std::size_t count);
void PrepareRender(FState &state, std::size_t count);
// #233 (quality-lod.md §8.3): the players' camera locations (host coordinates) the budget measures distances from.
static void SetBudgetViews(UWorld *world, liberafx::EffectWorld &executor)
{
    double positions[liberafx::kLbMaxBudgetViews * 3];
    auto count = std::size_t{};
    if (world)
        for (auto it = world->GetPlayerControllerIterator(); it && count < liberafx::kLbMaxBudgetViews; ++it)
            if (const auto *controller = it->Get(); controller && controller->PlayerCameraManager)
            {
                const auto location = controller->PlayerCameraManager->GetCameraLocation();
                positions[count * 3] = location.X;
                positions[count * 3 + 1] = location.Y;
                positions[count * 3 + 2] = location.Z;
                ++count;
            }
    (void)executor.setViews(positions, count);
}
void ReportDanglingReads(UWorld *world, FState &state);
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
        const auto gatherStart = FPlatformTime::Seconds();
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
        UpdateSceneDepth(world, *state, count);
        // #233: the profile's budget (again when the game sets another profile) and the players' cameras.
        if (const auto serial = LiberaRuntimeProfileSerial(); serial != state->BudgetSerial)
        {
            ApplyLiberaRuntimeProfileBudget(*state->Executor);
            state->BudgetSerial = serial;
        }
        SetBudgetViews(world, *state->Executor);
        const auto advanceStart = FPlatformTime::Seconds();
        const auto status = state->Executor->advance(state->Frames.data(), count);
        const auto completeStart = FPlatformTime::Seconds();
        LiberaHandoffTimings::Reset();
        state->LastPhysics.Reset();
        if (status == liberafx::Result::Ok)
        {
            ReportDanglingReads(world, *state);
            // Published Fields with "Also push engine physics" (world-layers.md §8 part 3).
            const auto events = state->Executor->physicsEvents(nullptr, 0, state->Basis);
            if (events != 0)
            {
                state->LastPhysics.SetNum(static_cast<int32>(FMath::Min<std::size_t>(events, 256)));
                state->Executor->physicsEvents(state->LastPhysics.GetData(), state->LastPhysics.Num(), state->Basis);
                ApplyPhysicsEvents(world, state->LastPhysics.GetData(), state->LastPhysics.Num());
            }
            PrepareRender(*state, count);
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
        const auto end = FPlatformTime::Seconds();
        state->Timings = {advanceStart - gatherStart, completeStart - advanceStart, end - completeStart,
                          state->Executor->stats()};
        for (auto stage = 0; stage < static_cast<int32>(LiberaHandoffTimings::EStage::Count); ++stage)
            state->Timings.Stages[stage] = LiberaHandoffTimings::Seconds(static_cast<LiberaHandoffTimings::EStage>(stage));
    }
};
// #256: every advanced component's render data that needs no engine object (its CPU sprites' particles, read and
// packed), on the game's threads (#251) at once; then the game thread completes the components one by one.
void PrepareRender(FState& state, std::size_t count)
{
    const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Prepare);
    state.Prepares.Reset();
    if (CVarLiberaPrepareRender.GetValueOnGameThread() == 0) return;
    for (auto i = 0; i < state.Ready.Num(); ++i)
    {
        const auto& next = state.Ready[i];
        auto* component = next.Component.Get();
        if (state.Indices[i] < count && component && component->SharedFrameIsCurrent(next.Host, next.Generation))
            state.Prepares.Add({component, next.Host, next.Generation});
    }
    liberafx::parallelFor(FLiberaTaskScheduler::GetGameThreads(), static_cast<uint32>(state.Prepares.Num()),
        [](void* context, uint32 index) noexcept
        {
            const auto& item = static_cast<FState*>(context)->Prepares[static_cast<int32>(index)];
            item.Component->PrepareSharedRender(item.Host, item.Generation);
        }, &state);
    state.Prepares.Reset();
}
// #203 stage C (dependency-graph.md §6): a shared Point Set name an effect reads that nothing has published for a
// second is a dangling read: warned once (again after it was published and dangles anew). Checked twice a second.
void ReportDanglingReads(UWorld *world, FState &state)
{
    constexpr int64 Patience = 60, Every = 30;
    if (++state.Advances % Every != 0) return;
    auto count = std::size_t{};
    if (state.Executor->danglingSharedReads(count) != liberafx::Result::Ok) return;
    TSet<FString> now;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        char text[516]{};
        auto length = std::size_t{};
        if (state.Executor->danglingSharedRead(index, text, sizeof(text), length) != liberafx::Result::Ok) continue;
        const auto name = FString(UTF8_TO_TCHAR(text));
        now.Add(name);
        const auto since = state.DanglingSince.FindOrAdd(name, state.Advances);
        if (state.Advances - since >= Patience && !state.DanglingWarned.Contains(name))
        {
            state.DanglingWarned.Add(name);
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: effects in %s read the shared Point Set name '%s', but nothing publishes it. "
                "Put a Libera Point Source with that Shared Name on the actor that owns the points."),
                world ? *world->GetName() : TEXT("a world"), *name);
        }
    }
    for (auto item = state.DanglingSince.CreateIterator(); item; ++item)
        if (!now.Contains(item.Key()))
        {
            state.DanglingWarned.Remove(item.Key());
            item.RemoveCurrent();
        }
}
// #175: hands the newest scene depth to the effect world while one of this frame's effects collides with it.
void UpdateSceneDepth(UWorld *world, FState &state, std::size_t count)
{
    auto uses = false;
    for (auto i = std::size_t{}; i < count && !uses; ++i)
        uses = static_cast<const liberafx::SpawnableHost *>(state.Frames[i].host)->usesSceneDepth();
    if (uses && !state.SceneDepth && world && world->Scene) state.SceneDepth = MakeUnique<FLiberaSceneDepthReadback>(world->Scene);
    if (state.SceneDepth) state.SceneDepth->SetEnabled(uses && !state.bSceneDepthTestImage);
    state.bSceneDepthReading = uses && state.SceneDepth && !state.bSceneDepthTestImage;
    if (!uses)
    {
        if (state.bSceneDepthSet) (void)state.Executor->setSceneDepth({}, state.Basis);
        state.bSceneDepthSet = false;
        return;
    }
    auto &image = state.SceneDepthImage;
    if (!state.bSceneDepthTestImage && (!state.SceneDepth || !state.SceneDepth->Consume(image))) return;
    auto native = liberafx::SceneDepthImage{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) native.cameraTransform[row * 4 + column] = image.CameraToWorld.M[row][column];
    native.p00 = image.P00;
    native.p11 = image.P11;
    native.width = static_cast<std::uint32_t>(image.Width);
    native.height = static_cast<std::uint32_t>(image.Height);
    native.depth = image.Depth.GetData();
    state.bSceneDepthSet = state.Executor->setSceneDepth(native, state.Basis) == liberafx::Result::Ok;
}
static FWorlds &Worlds()
{
    static FWorlds value;
    return value;
}
} // namespace LiberaSharedEffects

bool LiberaSceneDepthForCpu::IsReading(UWorld *world)
{
    const auto *state = world ? LiberaSharedEffects::Worlds().Find(world) : nullptr;
    return state && state->bSceneDepthReading;
}

void LiberaSceneDepthForCpu::SetImageForTest(UWorld *world, const FLiberaSceneDepthImage &image)
{
    if (!world) return;
    auto &state = LiberaSharedEffects::Worlds().Get(world);
    state.SceneDepthImage = image;
    state.bSceneDepthTestImage = image.Width > 0 && image.Height > 0;
}

namespace LiberaSharedEffects
{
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
    options.threads = FLiberaTaskScheduler::GetGameThreads(); // #251
    auto fresh = std::unique_ptr<liberafx::EffectWorld>{};
    if (liberafx::EffectWorld::create(options, fresh) == liberafx::Result::Ok)
    {
        ApplyLiberaRuntimeProfileBudget(*fresh); // #233
        state->Executor = MoveTemp(fresh);
    }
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
bool LastFrameTimings(UWorld *world, FFrameTimings &out)
{
    auto *state = IsInGameThread() ? Worlds().Find(world) : nullptr;
    if (!state) return false;
    out = state->Timings;
    return true;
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
bool SetSharedPoints(UWorld *world, uint64 publisher, const FString &name, const TArray<FVector> &points,
                     const TArray<uint64> &ids, const TArray<FString> &attributes, const TArray<float> &values)
{
    if (!IsInGameThread() || !IsSharedWorld(world) || ids.Num() != points.Num() ||
        values.Num() != points.Num() * attributes.Num() * 4)
        return false;
    auto &state = Worlds().Get(world);
    if (!state.Executor) return false;
    TArray<double> positions;
    positions.SetNumUninitialized(points.Num() * 3);
    for (auto index = 0; index < points.Num(); ++index)
        for (auto k = 0; k < 3; ++k) positions[index * 3 + k] = points[index][k];
    const auto list = FTagList(attributes);
    const auto utf8 = FTCHARToUTF8(*name);
    return state.Executor->setSharedPoints(publisher, utf8.Get(), positions.GetData(), ids.GetData(),
                                           static_cast<std::size_t>(points.Num()), list.Pointers.GetData(),
                                           static_cast<std::size_t>(list.Pointers.Num()), values.GetData(),
                                           state.Basis) == liberafx::Result::Ok;
}
void RemoveSharedPointPublisher(UWorld *world, uint64 publisher)
{
    if (!IsInGameThread() || !world) return;
    if (auto *state = Worlds().Find(world); state && state->Executor) state->Executor->removeSharedPointPublisher(publisher);
}
bool SharedPointStats(UWorld *world, const FString &name, liberafx::shared_points::NameStats &out)
{
    out = {};
    if (!IsInGameThread() || !world) return false;
    auto *state = Worlds().Find(world);
    if (!state || !state->Executor) return false;
    const auto utf8 = FTCHARToUTF8(*name);
    return state->Executor->sharedPointStats(utf8.Get(), out) == liberafx::Result::Ok;
}
int32 DanglingSharedReads(UWorld *world, TArray<FString> &out)
{
    out.Reset();
    if (!IsInGameThread() || !world) return 0;
    auto *state = Worlds().Find(world);
    auto count = std::size_t{};
    if (!state || !state->Executor || state->Executor->danglingSharedReads(count) != liberafx::Result::Ok) return 0;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        char text[516]{};
        auto length = std::size_t{};
        if (state->Executor->danglingSharedRead(index, text, sizeof(text), length) == liberafx::Result::Ok)
            out.Add(FString(UTF8_TO_TCHAR(text)));
    }
    return out.Num();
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
        options.threads = FLiberaTaskScheduler::GetGameThreads(); // #251
        if (liberafx::EffectWorld::create(options, state.Executor) != liberafx::Result::Ok)
        {
            return false;
        }
        ApplyLiberaRuntimeProfileBudget(*state.Executor); // #233
    }
    state.Pending.Add({&component, &host, generation, time, delta});
    return true;
}
} // namespace LiberaSharedEffects
