#include "LiberaEffectComponent.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableRenderState.h"

void ULiberaSpawnableComponent::ClearPreviewDebugDraw()
{
    check(IsInGameThread());
    bSuppressPreviewDebugDraw = true;
    if (RenderState) RenderState->ClearPreviewDebugDraw();
}

void ULiberaEffectComponent::ClearPreviewDebugDraw()
{
    check(IsInGameThread());
    bSuppressPreviewDebugDraw = true;
    if (PackagePlayback) PackagePlayback->ClearPreviewDebugDraw();
}
