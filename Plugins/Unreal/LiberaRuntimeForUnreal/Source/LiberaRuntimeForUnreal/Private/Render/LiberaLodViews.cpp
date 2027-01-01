// #146/#185 LOD per view (LiberaLodViews.h).
#include "LiberaLodViews.h"
#include "LiberaDrawViews.h"

#include "LiberaDrawPlacement.h"
#include "LiberaEffectComponent.h"
#include "Engine/World.h"
#include "PrimitiveSceneInfoData.h"
#include "SceneView.h"
#include "Transport/LiberaQualityContext.h"
#include "liberafx/engine/Host/LbHostSignalContext.h"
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

// What every view saw (Core); here is what only Unreal knows: the views, the owners' places and the tokens.
liberafx::levels::LodViews& Views()
{
    static liberafx::levels::LodViews views;
    return views;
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

liberafx::levels::LodDraw Draw(const FScope& scope, int32 entry)
{
    return {scope.Key, scope.Levels.get(), entry, CurrentTier(scope.Owner.Get(), scope.Levels->defaultTier), liberafx::levels::kLbNoFeatureLevel, scope.Fades[entry]};
}
}

void SetDistanceOverride(double metres)
{
    check(IsInGameThread());
    Registry::Views().setPreviewDistance(metres);
}

double DistanceOverride() { return Registry::Views().previewDistance(); }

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
        scope->Off.Add(false);
        scope->Fades.Add(false);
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
    return !scope || !scope->Tokens.IsValidIndex(entry) || Registry::Views().seen(Registry::Draw(*scope, entry), GFrameCounter);
}

bool Builds(const TSharedPtr<FScope>& scope, int32 entry)
{
    if (!scope || !scope->Tokens.IsValidIndex(entry)) return true;
    const auto build = DrawnAnywhere(scope, entry);
    scope->Off[entry] = !build;
    return build;
}

bool DrawnIn(const TSharedPtr<FScope>& scope, int32 entry, uint64 viewKey)
{
    return !scope || !scope->Tokens.IsValidIndex(entry) || Registry::Views().sees(Registry::Draw(*scope, entry), viewKey).drawn;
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
        scope.Built[entry] = Views().groups(Draw(scope, entry), 0);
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
        const auto seen = Registry::Views().sees(Registry::Draw(*scope, entry), view->LodKey);
        if (seen.drawn) out[0] = seen.fade, out[1] = seen.progress, out[2] = seen.direction;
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

uint32 CurrentTier(const UObject* owner, uint32 projectDefault)
{
    const auto* effect = Cast<ULiberaEffectComponent>(owner);
    auto snapshot = liberafx::HostQualitySnapshot{};
    if (ReadLiberaQualitySnapshot(GFrameCounter, snapshot, effect ? effect->PreviewQualityTier : -1) != liberafx::Result::Ok ||
        snapshot.availability != liberafx::HostQualityAvailability::Known)
        return std::min(projectDefault, liberafx::levels::kLbQualityTierCount - 1);
    return std::min(static_cast<uint32>(snapshot.tier), liberafx::levels::kLbQualityTierCount - 1);
}

uint64 ViewKey(const FSceneView& view) { return LiberaGpuLodViewKey(view); }

void Apply(const UWorld* world, FSceneView& view)
{
    check(IsInGameThread());
    auto& scopes = Registry::Scopes();
    if (scopes.IsEmpty()) return;
    auto& views = Registry::Views();
    views.endFrame(GFrameCounter);
    scopes.RemoveAll([](const TWeakPtr<FScope>& item) { return !item.IsValid(); });
    const auto viewKey = ViewKey(view);
    const auto origin = view.ViewMatrices.GetViewOrigin();
    for (const auto& weak : scopes)
    {
        const auto scope = weak.Pin();
        const auto* owner = scope ? scope->Owner.Get() : nullptr;
        if (!owner || owner->GetWorld() != world) continue;
        const auto& levels = *scope->Levels;
        const auto tier = CurrentTier(owner, levels.defaultTier);
        auto anchor = FVector::ZeroVector;
        auto effectToWorld = FMatrix::Identity;
        if (!LiberaDrawPlacement::AnchorFrame(owner, scope->Anchor.Get(), anchor, effectToWorld)) continue;
        // #249: the window runs on the world's real time (paused worlds keep fading, as views keep moving).
        views.look(scope->Key, levels, tier, viewKey, {FVector::Distance(origin, anchor), scope->UnitsPerMetre, GFrameCounter,
            world ? world->GetRealTimeSeconds() : 0.0});
        auto draw = liberafx::levels::LodDraw{scope->Key, &levels, 0, tier};
        for (auto entry = 0; entry < scope->Tokens.Num(); ++entry)
        {
            draw.entry = entry;
            draw.fades = scope->Fades[entry];
            const auto drawn = views.sees(draw, viewKey).drawn;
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
