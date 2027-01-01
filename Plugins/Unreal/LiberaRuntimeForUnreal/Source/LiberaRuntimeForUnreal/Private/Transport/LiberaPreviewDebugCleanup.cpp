#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaSpawnableRenderState.h"

bool FLiberaEffectPlay::IsPreviewDebugDrawSuppressed() const { return Effect().bSuppressPreviewDebugDraw; }

void FLiberaEffectPlay::ClearPreviewDebugDraw()
{
    check(IsInGameThread());
    if (RenderState) RenderState->ClearPreviewDebugDraw();
}

void ULiberaEffectComponent::ClearPreviewDebugDraw()
{
    check(IsInGameThread());
    bSuppressPreviewDebugDraw = true;
    if (PackagePlayback) PackagePlayback->ClearPreviewDebugDraw();
}
