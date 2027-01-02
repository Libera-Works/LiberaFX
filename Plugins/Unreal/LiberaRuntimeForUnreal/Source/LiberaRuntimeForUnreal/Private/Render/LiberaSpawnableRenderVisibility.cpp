// #135 visibility skip (docs/design/sort-order.md §4): the renderer stamps LastRenderTimeOnScreen with the world time
// of the frame that drew a primitive (on screen and not occluded). A renderer card whose primitives were not stamped
// with the last frame that the render thread has finished was not seen; the Core tracker decides whether to build its render data this frame.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaEffectComponent.h"
#include "Render/LiberaPostProcess.h"
#include "Gpu/LiberaGpuFluidPool.h"

void FLiberaSpawnableRenderState::FImpl::BeginVisibilityFrame()
{
    const auto* world = Owner.GetWorld();
    const auto now = world ? world->GetTimeSeconds() : 0.0;
    // Called once per staged frame; a repeated call in the same world time (paused, boundary) keeps the previous time.
    if (now != VisibilityTime)
    {
        VisibilityPreviousTime = VisibilityTime;
        VisibilityTime = now;
    }
    // The renderer stores the time as a float: allow its rounding at large world times.
    const auto tolerance = FMath::Max(1e-3, FMath::Abs(VisibilityPreviousTime) * 1e-6);
    const auto* rendered = world ? world->GetSubsystem<ULiberaPostProcessSubsystem>() : nullptr;
    VisibilitySeenTime = (rendered ? rendered->GetNewestRenderedTime(VisibilityPreviousTime, tolerance) : VisibilityPreviousTime) - tolerance;
    Visibility.beginFrame(GFrameCounter, Owner.Effect().bSkipUnseenDraws);
}

uint64 FLiberaSpawnableRenderState::FImpl::VisibilityKey(const FInstance& instance, const FGuid& renderer, uint32 kind)
{
    auto key = liberafx::visibility::drawKey("");
    const auto mix = [&key](uint64 value)
    {
        for (auto byte = 0; byte < 8; ++byte) key = (key ^ ((value >> (byte * 8)) & 0xff)) * 1099511628211ull;
    };
    mix((uint64(instance.Container.A) << 32) | instance.Container.B);
    mix((uint64(instance.Container.C) << 32) | instance.Container.D);
    mix(uint64(instance.Id));
    mix((uint64(renderer.A) << 32) | renderer.B);
    mix((uint64(renderer.C) << 32) | renderer.D);
    mix(kind);
    return key;
}

bool FLiberaSpawnableRenderState::FImpl::ShouldBuildDraw(const FInstance& instance, const FGuid& renderer, uint32 kind,
    float lastRenderTimeOnScreen, bool alwaysSeen, int32 lodEntry)
{
    // #236 (quality-lod.md §8.1.5): nothing is built while no view draws the card at its quality tier and LOD band;
    // #233: nor while the budget hides the effect (it keeps simulating; it builds again in its first frame back).
    if (BudgetHidden() || !LiberaLodViews::Builds(instance.Lod, lodEntry))
    {
        Visibility.markOff(VisibilityKey(instance, renderer, kind));
        return false;
    }
    const auto seen = alwaysSeen || VisibilitySeenTime < 0 || double(lastRenderTimeOnScreen) >= VisibilitySeenTime;
    return Visibility.update(VisibilityKey(instance, renderer, kind), seen);
}

bool FLiberaSpawnableRenderState::FImpl::BudgetHidden() const
{
    const auto host = Owner.AccessHost();
    return host && host->displayHidden();
}

float FLiberaSpawnableRenderState::FImpl::LastRenderTime(const LiberaCpuParticleRendering::FBatch& batch)
{
    auto last = -1000.0f;
    // The copies for the other views (#249, #285) count too: one view may see the draw while the first does not.
    for (const auto& variant : batch.FadeVariants)
        if (variant) last = FMath::Max(last, LastRenderTime(*variant));
    LiberaCpuParticleRendering::ForEach(batch, [&last](const LiberaCpuParticleRendering::FBatch& part)
    {
        if (part.Primitive) last = FMath::Max(last, part.Primitive->GetLastDrawnTime());
        if (part.GpuSpritePrimitive) last = FMath::Max(last, part.GpuSpritePrimitive->GetLastDrawnTime());
        // #265: a batched draw is seen when its batch was drawn and its own box was in a view.
        if (part.BatchMember && part.BatchMember->DrawnBy && part.BatchMember->bOnScreen) last = FMath::Max(last, part.BatchMember->DrawnBy->GetLastDrawnTime());
        if (part.MetaballPrimitive) last = FMath::Max(last, part.MetaballPrimitive->GetLastDrawnTime());
    });
    return last;
}

void FLiberaSpawnableRenderState::GetDrawVisibility(int64& built, int64& skipped, int32& skippingDraws) const
{
    const auto totals = Impl->Visibility.totals();
    built = int64(totals.built);
    skipped = int64(totals.skipped);
    skippingDraws = int32(Impl->Visibility.skippingDraws());
}

uint64 FLiberaSpawnableRenderState::GpuEventSpawnDrops() const { return Impl->EventSpawnDrops->load(); }

void FLiberaSpawnableRenderState::ReportPlainSlots(liberafx::SpawnableHost& host) const
{
    for (const auto& [mesh, slot] : Impl->PlainSlots) host.modelWithoutMaterial(mesh, slot);
}

void FLiberaSpawnableRenderState::ReportFluids(liberafx::SpawnableHost& host) const
{
    auto fluid = liberafx::gpu::FluidGridKey{};
    for (const auto& instance : Impl->Instances)
        for (const auto& gpu : instance->Gpu)
        {
            if (gpu && gpu->TakeFluidLeftOut(fluid)) host.fluidLeftOut(fluid, LiberaFluidPoolCapacity());
            if (gpu && gpu->TakeFluidHeldBack(fluid)) host.fluidHeldBack(fluid);
        }
}

void FLiberaSpawnableRenderState::GpuCapacity(uint64& capacity, uint64& bytes) const
{
    for (const auto& instance : Impl->Instances)
        for (const auto& gpu : instance->Gpu)
            if (gpu)
            {
                const auto slots = uint64(FMath::Max(gpu->GetParticleCapacity(), 0));
                capacity += slots;
                bytes += slots * gpu->GetParticleBytes();
            }
}

void FLiberaSpawnableRenderState::FImpl::FillVisibility(const FInstance& instance, const FGuid& renderer, uint32 kind,
    FLiberaNativePrimitiveSortInfo& info) const
{
    const auto counters = Visibility.counters(VisibilityKey(instance, renderer, kind));
    info.BuiltFrames = int64(counters.built);
    info.SkippedFrames = int64(counters.skipped);
    info.Visibility = counters.state == liberafx::visibility::DrawState::Off ? TEXT("off (quality/LOD)")
        : counters.state == liberafx::visibility::DrawState::Skipped ? TEXT("skipped (not visible)")
        : counters.state == liberafx::visibility::DrawState::Unseen ? TEXT("unseen") : TEXT("drawn");
}
