// #289 (docs/design/instance-tags-and-time.md): the component's creation game tags and time source, and
// ULiberaGameTagsLibrary. The library finds the playing components of the world whose instance matches a query and
// applies one operation to each (SpawnableHost::applyGameTagOperation); a Stop that killed an instance releases the
// component's host, render data and GPU buffers at once.
#include "Components/LiberaEffectComponent.h"
#include "Components/LiberaSpawnableComponent.h"
#include "LiberaGameTagsLibrary.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectIterator.h"

#include "liberafx/engine/Host/LbPlayer.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <string>
#include <vector>

namespace LiberaGameTagsDetail
{
struct FUtf8Strings
{
    std::vector<std::string> Text;
    std::vector<const char*> Pointers;
    explicit FUtf8Strings(const TArray<FString>& values)
    {
        Text.reserve(values.Num());
        for (const auto& value : values) Text.emplace_back(TCHAR_TO_UTF8(*value));
        for (const auto& value : Text) Pointers.push_back(value.c_str());
    }
};
struct FQuery
{
    FUtf8Strings Include, Exclude;
    liberafx::GameTagQuery Native;
    FQuery(const TArray<FString>& tags, bool matchAll, const TArray<FString>& exclude) : Include(tags), Exclude(exclude)
    {
        Native.tags = Include.Pointers.data();
        Native.tagCount = Include.Pointers.size();
        Native.matchAll = matchAll;
        Native.exclude = Exclude.Pointers.data();
        Native.excludeCount = Exclude.Pointers.size();
    }
};
TArray<ULiberaSpawnableComponent*> Matching(UWorld* world, const liberafx::GameTagQuery& query)
{
    auto found = TArray<ULiberaSpawnableComponent*>{};
    if (!world) return found;
    LiberaSharedEffects::JoinAdvance(world); // no advance in flight: the instances are between advances
    for (TObjectIterator<ULiberaSpawnableComponent> it; it; ++it)
    {
        auto* component = *it;
        if (!IsValid(component) || component->GetWorld() != world) continue;
        auto* host = component->GetGameTagHost();
        if (host && host->matchesGameTags(query)) found.Add(component);
    }
    return found;
}
} // namespace LiberaGameTagsDetail

liberafx::SpawnableHost* ULiberaSpawnableComponent::GetGameTagHost() const
{
    // #290: a paused effect (Pause: an instance that neither ends nor plays) is a match like any other.
    return Player && Player->host() && !Player->host()->rootFinished() ? Player->host() : nullptr;
}

liberafx::Result ULiberaSpawnableComponent::ApplyInstanceOptions(liberafx::SpawnableHost& host)
{
    if (bUseRealTime) SetTickableWhenPaused(true); // a real-time effect runs through the game's pause
    // #424. A value for a property that this package does not have, or has with another type, waits for a package that does.
    for (const auto& item : InitialProperties)
        static_cast<void>(host.setStartGameProperty(FTCHARToUTF8(*item.Name).Get(), item.Values.GetData(), static_cast<std::size_t>(item.Values.Num())));
    ApplyGameValues(host);
    const auto tags = LiberaGameTagsDetail::FUtf8Strings(GameTags);
    return host.setGameTags(tags.Pointers.data(), tags.Pointers.size());
}

void ULiberaSpawnableComponent::SetInitialProperties(const TArray<FLiberaInitialProperty>& Values)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    const auto previous = MoveTemp(InitialProperties);
    InitialProperties = Values;
    if (!NativeHost()) return;
    for (const auto& item : previous)
        static_cast<void>(NativeHost()->setStartGameProperty(FTCHARToUTF8(*item.Name).Get(), nullptr, 0));
    for (const auto& item : InitialProperties)
        static_cast<void>(NativeHost()->setStartGameProperty(FTCHARToUTF8(*item.Name).Get(), item.Values.GetData(), static_cast<std::size_t>(item.Values.Num())));
}

float ULiberaSpawnableComponent::TimeSourceDelta(float deltaTime) const
{
    // Off: the tick's delta (Global Time Dilation x the owner's Custom Time Dilation; the component ticks while paused
    // only with Tick Even When Paused). On: the world's real delta. A world that is no game has no other time than the one it
    // is stepped with: the preview of a sequence shows the time it stands at.
    const auto* world = GetWorld();
    return bUseRealTime && world && world->IsGameWorld() ? static_cast<float>(world->DeltaRealTimeSeconds) : deltaTime;
}

int32 ULiberaGameTagsLibrary::Apply(const UObject* WorldContextObject, const TArray<FString>& Tags, bool bMatchAll,
    const TArray<FString>& Exclude, uint8 Operation)
{
    auto* world = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
    const auto query = LiberaGameTagsDetail::FQuery(Tags, bMatchAll, Exclude);
    auto count = 0;
    for (auto* component : LiberaGameTagsDetail::Matching(world, query.Native))
    {
        auto outcome = liberafx::StopOutcome::AlreadySignalled;
        if (component->GetGameTagHost()->applyGameTagOperation(static_cast<liberafx::GameTagOperation>(Operation),
                nullptr, outcome) != liberafx::Result::Ok)
            continue;
        ++count;
        // #290: an effect that does not tick now (its own Pause, or the game's) shows the change at once.
        if (!component->bIsPlaying || world->IsPaused()) component->RefreshRendering();
    }
    return count;
}

int32 ULiberaGameTagsLibrary::HideEffectsByGameTags(const UObject* WorldContextObject, const TArray<FString>& Tags,
    bool bMatchAll, const TArray<FString>& Exclude)
{
    return Apply(WorldContextObject, Tags, bMatchAll, Exclude, static_cast<uint8>(liberafx::GameTagOperation::Hide));
}

int32 ULiberaGameTagsLibrary::HideAndFreezeEffectsByGameTags(const UObject* WorldContextObject,
    const TArray<FString>& Tags, bool bMatchAll, const TArray<FString>& Exclude)
{
    return Apply(WorldContextObject, Tags, bMatchAll, Exclude,
        static_cast<uint8>(liberafx::GameTagOperation::HideAndFreeze));
}

int32 ULiberaGameTagsLibrary::ShowEffectsByGameTags(const UObject* WorldContextObject, const TArray<FString>& Tags,
    bool bMatchAll, const TArray<FString>& Exclude)
{
    return Apply(WorldContextObject, Tags, bMatchAll, Exclude, static_cast<uint8>(liberafx::GameTagOperation::Show));
}

FLiberaGameTagStopResult ULiberaGameTagsLibrary::StopEffectsByGameTags(const UObject* WorldContextObject,
    const TArray<FString>& Tags, const FString& SignalName, bool bMatchAll, const TArray<FString>& Exclude)
{
    auto result = FLiberaGameTagStopResult{};
    auto* world = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
    const auto query = LiberaGameTagsDetail::FQuery(Tags, bMatchAll, Exclude);
    const auto signal = std::string(TCHAR_TO_UTF8(*SignalName));
    for (auto* component : LiberaGameTagsDetail::Matching(world, query.Native))
    {
        ++result.Matched;
        auto outcome = liberafx::StopOutcome::AlreadySignalled;
        const auto status = component->GetGameTagHost()->applyGameTagOperation(liberafx::GameTagOperation::Stop,
            signal.c_str(), outcome);
        if (status != liberafx::Result::Ok) continue;
        if (outcome == liberafx::StopOutcome::Signalled)
        {
            ++result.Signalled;
            component->Follow(); // the Signal may have ended a paused one, which then ticks once more
        }
        if (outcome == liberafx::StopOutcome::Killed)
        {
            ++result.Killed;
            component->Stop(); // its render data and GPU buffers too, now
        }
    }
    return result;
}

TArray<ULiberaEffectComponent*> ULiberaGameTagsLibrary::FindEffectsByGameTags(const UObject* WorldContextObject,
    const TArray<FString>& Tags, bool bMatchAll, const TArray<FString>& Exclude)
{
    auto* world = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
    const auto query = LiberaGameTagsDetail::FQuery(Tags, bMatchAll, Exclude);
    auto effects = TArray<ULiberaEffectComponent*>{};
    for (auto* component : LiberaGameTagsDetail::Matching(world, query.Native))
    {
        // #290: the game gets the component it placed, never the package playback inside.
        auto* placed = const_cast<USceneComponent*>(component->PlacementSource.Get());
        if (auto* effect = Cast<ULiberaEffectComponent>(placed)) effects.Add(effect);
    }
    return effects;
}
