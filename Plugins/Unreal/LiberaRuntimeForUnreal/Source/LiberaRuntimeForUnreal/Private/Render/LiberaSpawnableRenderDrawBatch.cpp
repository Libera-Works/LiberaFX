// #265 (docs/design/draw-batching.md): in the shared effect world's completion the CPU sprites and models of many effects join their
// world's draw batches: one primitive and one run of the GPU chain per batch key. Each keeps its bounds, anchor and visibility as
// member data.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpawnableComponent.h"
#include "Render/LiberaCpuSpriteBatches.h"
#include "Render/LiberaDrawViews.h"
#include "Render/LiberaInstanceParameters.h"

bool FLiberaSpawnableRenderState::FImpl::JoinsDrawBatch(const FInstance& instance, const FCpuParticleDraw& system,
    const FLiberaDrawPlacement& placement) const
{
    // A draw that views hide per effect (a LOD / LOD Fade token) or a render target slot stays on its own primitive.
    if (!LiberaCpuSpriteBatches::Collecting() || placement.LodToken.IsValid() || placement.FadeToken.IsValid() ||
        !placement.Slot.IsNone() || !system.TargetSlot.IsNone()) return false;
    if (LiberaLodViews::CurrentVariant() != 0 && !LiberaDrawViews::Filter().IsSplit()) return false;
    // A card in a draw stack (#130: other cards of the scope in its Sort Group) stays on its own primitive too: a batch
    // per card would interleave the stacks of overlapping effects (one effect's second card over another's first).
    if (!system.Placement.bSorted) return true;
    if (system.Placement.Order != 0 || !instance.Definition->Ribbons.IsEmpty() || !instance.Definition->Gpu.IsEmpty()) return false;
    for (const auto& other : instance.Definition->CpuParticles)
        if (&other != &system && other.Placement.bSorted && other.Placement.Group == system.Placement.Group) return false;
    return true;
}

void FLiberaSpawnableRenderState::FImpl::SubmitToDrawBatch(const FCpuParticleDraw& system,
    const TSharedRef<FLiberaCpuSpriteBatchMember>& shared, const TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>& frame,
    const FLiberaDrawPlacement& placement, bool visible, double reachEstimate) const
{
    auto& member = *shared;
    member.Owner = &Owner;
    member.Sprites = system.GpuSprites;
    member.bVertexOffset = LiberaInstanceParameters::MovesVertices(system.Parameters);
    member.Placement = placement;
    member.bVisible = visible;
    auto margin = 0.0;
    member.Box = FBox(ForceInit);
    member.Measured = FBox(ForceInit);
    if (frame->Positions.valid && system.GpuSprites->ReachMargin(reachEstimate, margin))
    {
        const auto low = FVector(frame->Positions.min[0], frame->Positions.min[1], frame->Positions.min[2]) - FVector(margin);
        const auto high = FVector(frame->Positions.max[0], frame->Positions.max[1], frame->Positions.max[2]) + FVector(margin);
        member.Measured = FBox(low, high).ShiftBy(frame->HostOrigin);
        member.Box = placement.TrueBox(&Owner, member.Measured);
    }
    else if (placement.BoundsMode == ELiberaBoundsMode::Fixed)
    {
        member.Box = placement.TrueBox(&Owner, FBox(ForceInit));
    }
    // #262: the instance's anchor (effect-to-world x its instance translation), the sort point a separate
    // primitive would use; the segment origin stays the effect origin the particles are relative to (HostOrigin).
    auto effectToWorld = FMatrix::Identity;
    if (!LiberaDrawPlacement::AnchorFrame(&Owner, placement.Anchor.Get(), member.Anchor, effectToWorld)) member.Anchor = frame->HostOrigin;
    member.Frame = frame;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_BatchKey);
        member.Key = LiberaCpuSpriteBatches::Key(member);
    }
    LiberaCpuSpriteBatches::Submit(shared);
}
