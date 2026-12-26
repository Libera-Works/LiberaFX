// Where the water of the Fluid 3Ds begins and ends on the ray of each pixel (#470, docs/design/fluid-3d.md): the shipped render target
// RT_LiberaWaterExtent, which every translucent LIBERA material reads (LiberaWaterFade.ush). It lies over the scene textures at half their scale, as far as views are drawn.
// Water fills the part of its view before the translucent things; after them it is cleared, so a view without water finds none.
#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"

class UTextureRenderTarget2D;

namespace LiberaWaterExtent
{
inline constexpr float kLbNoWater = 65504.0f;

/** Game thread: the shipped asset, or null when it was not cooked. The generator of the materials makes it when it is missing. */
LIBERAGPURUNTIME_API UTextureRenderTarget2D* Texture();
/** Game thread, each time a water is placed: makes the picture as large as the views of the last frame need it. */
void Update();
/** Game thread, before a family of views with water is drawn into a target of `size` pixels: makes the picture large enough for it. Only
    views drawn larger than their target (screen percentage above 100) wait for Update. */
void Expect(FIntPoint size);
/** Game thread: no effect has water any more. The picture is one texel again, and materials read nothing. */
LIBERAGPURUNTIME_API void None();
/** Render thread: the picture to draw into, or null while it is too small for `size` texels. Begin() ends its use by materials. */
FRDGTextureRef Begin(FRDGBuilder& graph, FIntPoint size);
/** Render thread: the materials read it from now on. */
void End(FRDGBuilder& graph, FRDGTextureRef texture);
/** Render thread, after the translucent things: no water any more. */
void Clear(FRDGBuilder& graph);
/** Render thread, when the module shuts down: lets go of the GPU texture while there is still a device. */
void Shutdown();
}
