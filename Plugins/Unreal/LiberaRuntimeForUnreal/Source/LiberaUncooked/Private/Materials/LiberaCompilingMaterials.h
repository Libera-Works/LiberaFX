#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"

#include <atomic>

class FMaterialRenderProxy;
class UMaterial;
class UMaterialInterface;

// #493: while the editor compiles a material's shaders, nothing is drawn with it (or the engine's default material is), which
// looks like a broken effect. LIBERA FX says so, once a material in the Output Log and in the effect statistics. It never
// waits. Game thread. A cooked game has its shaders: there nothing is ever compiling.
namespace LiberaCompilingMaterials
{
#if WITH_EDITOR
// #505: asks for the shaders of a LIBERA master the editor has loaded. All of them at once for every master made the first
// start of an editor very long, for materials most projects never draw. An alpha or additive surface now gets each shader
// when something is first drawn with it: until then it is not seen. An opaque or masked one would be seen in the engine's grey,
// so it still asks for all of its own here, as early as it can, and FLiberaMaterialWait keeps it out of the picture until they
// are there; a decal does the same, and FLiberaDecalPool waits with IsHeldBack. So does every master where nobody looks at
// the screen: an unattended run, and a commandlet, the cook among them. Libera.Materials.OnDemand decides otherwise.
LIBERARUNTIMEFORUNREAL_API void PrepareMaster(UMaterial& material);

// #518, game thread: what FLiberaMaterialWait asks on the render thread, for a decal. The engine asks nobody whether to draw one, so it is
// hidden and shown from the game thread.
bool IsHeldBack(const UMaterialInterface* material, ERHIFeatureLevel::Type level);

// #518, game thread: whether a view can get this material of the post process. Unreal puts its own default one on the whole screen as long as
// a shader is missing. The first call asks for all shaders of the material, whoever made it: LIBERA gives it to the view. True as well when it
// does not compile, so that its author sees that.
bool IsScreenReady(UMaterialInterface& material, ERHIFeatureLevel::Type level);
#endif

// #518: a primitive that draws with one of LIBERA's opaque or masked masters is not drawn while the editor compiles its shaders.
// They were asked for when the master was loaded, so nothing waits for the first picture. An author's own material is asked for
// only when it is drawn, so it cannot be held back.
class FLiberaMaterialWait final
{
public:
#if WITH_EDITOR
    /** Game thread, before the proxy is added to the scene. The proxy's owner keeps the materials. */
    void Start(TConstArrayView<UMaterialInterface*> materials);
    /** Render thread and its tasks. */
    bool IsOver(ERHIFeatureLevel::Type level) const;

private:
    TArray<const FMaterialRenderProxy*, TInlineAllocator<1>> Waiting;
    mutable std::atomic<bool> bOver = true;
#else
    void Start(TConstArrayView<UMaterialInterface*>) {}
    constexpr bool IsOver(ERHIFeatureLevel::Type) const { return true; }
#endif
};

// Its shaders, or its parent's, are being compiled.
bool IsCompiling(const UMaterialInterface* material);

// Logs each of materials that is not known yet, with the effect that wants it.
void Report(const TArray<UMaterialInterface*>& materials, const UObject& effect);

// Logs those that are ready now, and gives the number of the others.
int32 Update();
}
