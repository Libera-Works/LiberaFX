#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaSpawnableRenderState.h"

bool ULiberaSpawnableComponent::IsPreviewDebugDrawSuppressed() const { return Effect().bSuppressPreviewDebugDraw; }

void ULiberaSpawnableComponent::ClearPreviewDebugDraw()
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
