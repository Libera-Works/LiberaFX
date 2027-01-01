// #265 (docs/design/draw-batching.md): in the shared effect world's completion the CPU sprites and models of many effects join their
// world's draw batches: one primitive and one run of the GPU chain per batch key. Each keeps its bounds, anchor and visibility as
// member data.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaEffectPlay.h"
#include "Render/LiberaCpuSpriteBatches.h"
#include "Render/LiberaDrawViews.h"
#include "Render/LiberaInstanceParameters.h"

bool FLiberaSpawnableRenderState::FImpl::JoinsDrawBatch(const FCpuParticleDraw& system) const
{
    // On top of Core's answer: the copy of a LOD Fade value that several views share is on its own primitive.
    return system.bMayShareBatch && LiberaCpuSpriteBatches::Collecting() &&
        (LiberaLodViews::CurrentVariant() == 0 || LiberaDrawViews::Filter().IsSplit());
}

void FLiberaSpawnableRenderState::FImpl::SubmitToDrawBatch(const FCpuParticleDraw& system,
    const TSharedRef<FLiberaCpuSpriteBatchMember>& shared, const TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>& frame,
    const FLiberaDrawPlacement& placement, bool visible, double reachEstimate) const
{
    auto& member = *shared;
    member.Owner = &Owner.Effect();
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
        member.Box = placement.TrueBox(&Owner.Effect(), member.Measured);
    }
    else if (placement.BoundsMode == ELiberaBoundsMode::Fixed)
    {
        member.Box = placement.TrueBox(&Owner.Effect(), FBox(ForceInit));
    }
    // #262: the instance's anchor (effect-to-world x its instance translation), the sort point a separate
    // primitive would use; the segment origin stays the effect origin the particles are relative to (HostOrigin).
    auto effectToWorld = FMatrix::Identity;
    if (!LiberaDrawPlacement::AnchorFrame(&Owner.Effect(), placement.Anchor.Get(), member.Anchor, effectToWorld)) member.Anchor = frame->HostOrigin;
    member.Frame = frame;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_BatchKey);
        LiberaCpuSpriteBatches::MakeKeys(member);
    }
    LiberaCpuSpriteBatches::Submit(shared);
}
