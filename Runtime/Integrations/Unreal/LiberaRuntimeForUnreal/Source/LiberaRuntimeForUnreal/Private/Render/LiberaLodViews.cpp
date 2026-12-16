// #146/#185 LOD per view (LiberaLodViews.h).
#include "LiberaLodViews.h"

#include "LiberaDrawPlacement.h"
#include "Engine/World.h"
#include "PrimitiveSceneInfoData.h"
#include "SceneView.h"
#include "Transport/LiberaQualityContext.h"
#include "liberafx/LbHostSignalContext.h"

#include <algorithm>

namespace LiberaLodViews
{
namespace Registry
{
TArray<TWeakPtr<FScope>>& Scopes()
{
    static TArray<TWeakPtr<FScope>> scopes;
    return scopes;
}

liberafx::levels::ViewBandTracker& Tracker()
{
    static liberafx::levels::ViewBandTracker tracker;
    return tracker;
}

uint64& LastFrame()
{
    static uint64 frame = 0;
    return frame;
}

uint64 NextKey()
{
    static uint64 key = 0;
    return ++key;
}

double& PreviewDistance()
{
    static double metres = -1;
    return metres;
}
}

void SetDistanceOverride(double metres)
{
    check(IsInGameThread());
    Registry::PreviewDistance() = FMath::IsFinite(metres) && metres >= 0 ? metres : -1;
}

double DistanceOverride() { return Registry::PreviewDistance(); }

TSharedPtr<FScope> Register(const UObject* owner, double unitsPerMetre, liberafx::levels::DrawLevels levels)
{
    check(IsInGameThread());
    if (!levels.present || levels.entries.empty()) return nullptr;
    auto scope = MakeShared<FScope>();
    scope->Owner = owner;
    scope->UnitsPerMetre = unitsPerMetre > 0 ? unitsPerMetre : 100;
    scope->Key = Registry::NextKey();
    for (auto index = std::size_t{}; index < levels.entries.size(); ++index)
    {
        // A primitive id that no primitive uses: the same counter the engine allocates scene ids from.
        const FPrimitiveSceneInfoData allocation;
        scope->Tokens.Add(allocation.PrimitiveSceneId);
        scope->DrawnFrame.Add(0);
        scope->Off.Add(false);
        scope->Fades.Add(false);
        scope->LodFade.Add(FVector4f(1, 1, 0, 0));
        scope->FadeViews.Add(0);
    }
    scope->Levels = std::make_shared<const liberafx::levels::DrawLevels>(std::move(levels));
    Registry::Scopes().RemoveAll([](const TWeakPtr<FScope>& item) { return !item.IsValid(); });
    Registry::Scopes().Add(scope);
    return scope;
}

FPrimitiveComponentId Token(const TSharedPtr<FScope>& scope, int32 entry)
{
    return scope && scope->Tokens.IsValidIndex(entry) ? scope->Tokens[entry] : FPrimitiveComponentId{};
}

bool DrawnAnywhere(const TSharedPtr<FScope>& scope, int32 entry)
{
    if (!scope || !scope->DrawnFrame.IsValidIndex(entry) || scope->AppliedFrame == 0) return true;
    return GFrameCounter - scope->DrawnFrame[entry] <= 2;
}

bool Builds(const TSharedPtr<FScope>& scope, int32 entry)
{
    if (!scope || !scope->DrawnFrame.IsValidIndex(entry)) return true;
    const auto& levels = *scope->Levels;
    const auto tier = CurrentTier(levels.defaultTier);
    auto build = !liberafx::levels::limited(levels, entry, tier);
    if (!build)
    {
        const auto& membership = levels.entries[static_cast<std::size_t>(entry)].tiers[tier];
        const auto never = !membership.all && membership.bands == 0;
        build = !never && (scope->AppliedFrame == 0 || GFrameCounter - scope->DrawnFrame[entry] <= 2);
    }
    scope->Off[entry] = !build;
    return build;
}

void MarkFades(const TSharedPtr<FScope>& scope, int32 entry)
{
    if (scope && scope->Fades.IsValidIndex(entry)) scope->Fades[entry] = true;
}

void LodFade(const TSharedPtr<FScope>& scope, int32 entry, double out[4])
{
    out[0] = 1, out[1] = 1, out[2] = 0, out[3] = 0;
    if (!scope || !scope->LodFade.IsValidIndex(entry) || scope->FadeViews[entry] == 0) return;
    const auto& fade = scope->LodFade[entry];
    out[0] = fade.X, out[1] = fade.Y, out[2] = fade.Z;
}

uint32 CurrentTier(uint32 projectDefault)
{
    auto snapshot = liberafx::HostQualitySnapshot{};
    if (ReadLiberaQualitySnapshot(GFrameCounter, snapshot) != liberafx::Result::Ok ||
        snapshot.availability != liberafx::HostQualityAvailability::Known)
        return std::min(projectDefault, liberafx::levels::kLbQualityTierCount - 1);
    return std::min(static_cast<uint32>(snapshot.tier), liberafx::levels::kLbQualityTierCount - 1);
}

uint64 ViewKey(const FSceneView& view)
{
    if (const auto key = view.GetViewKey()) return key;
    return (uint64{1} << 40) | (uint64(uint32(view.PlayerIndex) & 0xffff) << 8) | uint64(uint8(view.StereoViewIndex + 1));
}

int32 LastBand(const FScope& scope, uint64 viewKey)
{
    return Registry::Tracker().lastBand(scope.Key, viewKey);
}

void Apply(const UWorld* world, FSceneView& view)
{
    check(IsInGameThread());
    auto& scopes = Registry::Scopes();
    if (scopes.IsEmpty()) return;
    auto& tracker = Registry::Tracker();
    if (Registry::LastFrame() != GFrameCounter)
    {
        Registry::LastFrame() = GFrameCounter;
        tracker.endFrame(GFrameCounter);
        scopes.RemoveAll([](const TWeakPtr<FScope>& item) { return !item.IsValid(); });
    }
    const auto viewKey = ViewKey(view);
    const auto origin = view.ViewMatrices.GetViewOrigin();
    for (const auto& weak : scopes)
    {
        const auto scope = weak.Pin();
        const auto* owner = scope ? scope->Owner.Get() : nullptr;
        if (!owner || owner->GetWorld() != world) continue;
        const auto& levels = *scope->Levels;
        const auto tier = CurrentTier(levels.defaultTier);
        auto anchor = FVector::ZeroVector;
        auto effectToWorld = FMatrix::Identity;
        if (!LiberaDrawPlacement::OwnerFrame(owner, anchor, effectToWorld)) continue;
        const auto distance = Registry::PreviewDistance() >= 0 ? Registry::PreviewDistance()
                                                               : FVector::Distance(origin, anchor) / scope->UnitsPerMetre;
        // #249: the window runs on the world's real time (paused worlds keep fading, as views keep moving).
        tracker.band(scope->Key, viewKey, levels.bands[tier], distance, levels.hysteresis, GFrameCounter,
            world ? world->GetRealTimeSeconds() : 0.0, levels.transition);
        const auto state = tracker.state(scope->Key, viewKey);
        if (scope->AppliedFrame != GFrameCounter)
            for (auto& views : scope->FadeViews) views = 0; // a new frame gathers its views again
        scope->AppliedFrame = GFrameCounter;
        for (auto entry = 0; entry < scope->Tokens.Num(); ++entry)
        {
            // #249: an entry whose draw reads LOD Fade keeps drawing through the window; the others switch at once.
            const auto transition = liberafx::levels::transition(levels, entry, tier, state,
                scope->Fades[entry] ? levels.transition : 0.0);
            const auto drawn = transition.drawn;
            if (drawn)
            {
                const auto fade = FVector4f(transition.fade, transition.progress, transition.direction, 0);
                if (scope->FadeViews[entry]++ == 0 || fade.X > scope->LodFade[entry].X) scope->LodFade[entry] = fade;
            }
            if (drawn) scope->DrawnFrame[entry] = GFrameCounter;
            // #236: an entry not built this frame stays hidden in this frame's views.
            if (!drawn || scope->Off[entry]) view.HiddenPrimitives.Add(scope->Tokens[entry]);
        }
    }
}
}
