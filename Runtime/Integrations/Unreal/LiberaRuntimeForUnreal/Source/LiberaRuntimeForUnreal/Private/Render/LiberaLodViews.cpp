// #146/#185 LOD per view (LiberaLodViews.h).
#include "LiberaLodViews.h"
#include "LiberaDrawViews.h"

#include "LiberaDrawPlacement.h"
#include "Engine/World.h"
#include "PrimitiveSceneInfoData.h"
#include "SceneView.h"
#include "Transport/LiberaQualityContext.h"
#include "liberafx/LbHostSignalContext.h"
#include "Gpu/LiberaGpuEffectRuntime.h"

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

uint64& BuildSerial()
{
    static uint64 serial = 1;
    return serial;
}

int32& CurrentVariant()
{
    static int32 variant = 0;
    return variant;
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
        scope->ViewFades.AddDefaulted();
        scope->Built.AddDefaulted();
        scope->BuiltSerial.Add(0);
        for (auto variant = std::size_t{}; variant < liberafx::levels::kLbMaxLodFadeVariants; ++variant)
        {
            const FPrimitiveSceneInfoData variantAllocation;
            scope->VariantTokens.Add(variantAllocation.PrimitiveSceneId);
        }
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

bool DrawnIn(const TSharedPtr<FScope>& scope, int32 entry, uint64 viewKey)
{
    if (!scope || !scope->Tokens.IsValidIndex(entry)) return true;
    const auto state = Registry::Tracker().state(scope->Key, viewKey);
    if (state.band == liberafx::levels::kLbNoPreviousBand) return true;
    const auto& levels = *scope->Levels;
    return liberafx::levels::transition(levels, entry, CurrentTier(levels.defaultTier), state,
        scope->Fades[entry] ? levels.transition : 0.0).drawn;
}

void MarkFades(const TSharedPtr<FScope>& scope, int32 entry)
{
    if (scope && scope->Fades.IsValidIndex(entry)) scope->Fades[entry] = true;
}

namespace Registry
{
// The groups the entry's render data is built for in this update: each view's last LOD Fade (taken once per update,
// BeginBuild), so the views drawn next map to the groups the data was built for. Not per engine frame: an automation
// test runs many updates inside one frame.
const liberafx::levels::LodFadeVariants& Snapshot(FScope& scope, int32 entry)
{
    if (scope.BuiltSerial[entry] != BuildSerial())
    {
        scope.BuiltSerial[entry] = BuildSerial();
        auto& views = scope.ViewFades[entry];
        views.RemoveAll([](const FScope::FViewFade& view)
        {
            return LiberaDrawViews::Round() - view.Serial > liberafx::levels::kLbForgetViewFrames;
        });
        auto& built = scope.Built[entry];
        built.clear();
        for (const auto& view : views) built.add(view.View, view.Fade);
    }
    return scope.Built[entry];
}
}

void LodFade(const TSharedPtr<FScope>& scope, int32 entry, double out[4])
{
    out[0] = 1, out[1] = 1, out[2] = 0, out[3] = 0;
    if (!scope || !scope->Built.IsValidIndex(entry)) return;
    const auto& groups = Registry::Snapshot(*scope, entry);
    if (const auto* view = LiberaDrawViews::Current()) // #285: one set of render data per view: that view's own value
    {
        if (const auto* known = scope->ViewFades[entry].FindByPredicate(
                [view](const FScope::FViewFade& item) { return item.View == view->LodKey; }))
            for (auto lane = 0; lane < 3; ++lane) out[lane] = known->Fade[lane];
        return;
    }
    groups.value(static_cast<uint32>(FMath::Max(0, Registry::CurrentVariant())), out);
}

int32 FadeVariants(const TSharedPtr<FScope>& scope, int32 entry)
{
    if (!scope || !scope->Built.IsValidIndex(entry) || !scope->Fades[entry]) return 1;
    return FMath::Max(1, static_cast<int32>(Registry::Snapshot(*scope, entry).count()));
}

FPrimitiveComponentId FadeToken(const TSharedPtr<FScope>& scope, int32 entry, int32 variant)
{
    const auto index = entry * static_cast<int32>(liberafx::levels::kLbMaxLodFadeVariants) + variant;
    return scope && scope->Tokens.IsValidIndex(entry) && variant >= 0 &&
            variant < static_cast<int32>(liberafx::levels::kLbMaxLodFadeVariants)
        ? scope->VariantTokens[index] : FPrimitiveComponentId{};
}

void BeginBuild()
{
    check(IsInGameThread());
    ++Registry::BuildSerial();
    LiberaDrawViews::BeginBuild();
}

FScopedVariant::FScopedVariant(int32 variant) : Previous(Registry::CurrentVariant()) { Registry::CurrentVariant() = variant; }
FScopedVariant::~FScopedVariant() { Registry::CurrentVariant() = Previous; }
int32 CurrentVariant() { return Registry::CurrentVariant(); }

uint32 CurrentTier(uint32 projectDefault)
{
    auto snapshot = liberafx::HostQualitySnapshot{};
    if (ReadLiberaQualitySnapshot(GFrameCounter, snapshot) != liberafx::Result::Ok ||
        snapshot.availability != liberafx::HostQualityAvailability::Known)
        return std::min(projectDefault, liberafx::levels::kLbQualityTierCount - 1);
    return std::min(static_cast<uint32>(snapshot.tier), liberafx::levels::kLbQualityTierCount - 1);
}

uint64 ViewKey(const FSceneView& view) { return LiberaGpuLodViewKey(view); }

void GpuFades(const TSharedPtr<FScope>& scope, int32 entry, FLiberaGpuLodFades& out)
{
    out.Values.Reset();
    out.Views.Reset();
    if (!scope || !scope->Built.IsValidIndex(entry)) return;
    const auto& variants = Registry::Snapshot(*scope, entry);
    for (auto variant = 0u; variant < variants.count(); ++variant)
    {
        double value[4];
        variants.value(variant, value);
        out.Values.Add(FVector4f(value[0], value[1], value[2], 0));
    }
    for (const auto& view : variants.views()) out.Views.Emplace(view.first, static_cast<int32>(view.second));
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
        if (!LiberaDrawPlacement::AnchorFrame(owner, scope->Anchor.Get(), anchor, effectToWorld)) continue;
        const auto distance = Registry::PreviewDistance() >= 0 ? Registry::PreviewDistance()
                                                               : FVector::Distance(origin, anchor) / scope->UnitsPerMetre;
        // #249: the window runs on the world's real time (paused worlds keep fading, as views keep moving).
        tracker.band(scope->Key, viewKey, levels.bands[tier], distance, levels.hysteresis, GFrameCounter,
            world ? world->GetRealTimeSeconds() : 0.0, levels.transition);
        const auto state = tracker.state(scope->Key, viewKey);
        scope->AppliedFrame = GFrameCounter;
        for (auto entry = 0; entry < scope->Tokens.Num(); ++entry)
        {
            // #249: an entry whose draw reads LOD Fade keeps drawing through the window; the others switch at once.
            const auto transition = liberafx::levels::transition(levels, entry, tier, state,
                scope->Fades[entry] ? levels.transition : 0.0);
            const auto drawn = transition.drawn;
            if (drawn && scope->Fades[entry])
            {
                auto& views = scope->ViewFades[entry];
                auto* known = views.FindByPredicate([&](const FScope::FViewFade& item) { return item.View == viewKey; });
                if (!known) known = &views.AddDefaulted_GetRef();
                *known = FScope::FViewFade{viewKey, {transition.fade, transition.progress, transition.direction},
                    LiberaDrawViews::Round()};
            }
            else if (scope->Fades[entry]) // a view that no longer draws the entry needs no render data of its own
                scope->ViewFades[entry].RemoveAll([&](const FScope::FViewFade& item) { return item.View == viewKey; });
            if (drawn) scope->DrawnFrame[entry] = GFrameCounter;
            // #236: an entry not built this frame stays hidden in this frame's views.
            if (!drawn || scope->Off[entry]) view.HiddenPrimitives.Add(scope->Tokens[entry]);
            // #249 (§8.2.8): this view draws the render data built with its own LOD Fade (variant 0 when the frame's
            // data was built before the view was known).
            const auto own = scope->Fades[entry] ? static_cast<int32>(scope->Built[entry].variantOf(viewKey)) : 0;
            for (auto variant = 0; variant < static_cast<int32>(liberafx::levels::kLbMaxLodFadeVariants); ++variant)
                if (variant != own) view.HiddenPrimitives.Add(FadeToken(scope, entry, variant));
        }
    }
}
}
