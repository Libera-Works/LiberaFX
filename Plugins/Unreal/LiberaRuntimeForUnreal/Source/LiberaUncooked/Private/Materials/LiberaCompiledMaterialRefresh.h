// #308: a static mesh primitive drawn while its material still compiles is drawn with the engine's default material, and the
// renderer keeps the draw commands it made for that. When the compile ends, the engine renews the primitives of components;
// LIBERA FX's primitives belong to none, so they ask for it themselves. (Dynamic meshes, and translucent ones, get their
// draw commands every frame and need nothing.) Only an editor compiles materials: elsewhere this is empty.
#pragma once

#include "CoreMinimal.h"

class FPrimitiveSceneProxy;
struct FPrimitiveSceneProxyDesc;

class FLiberaCompiledMaterialRefresh final
{
public:
    FLiberaCompiledMaterialRefresh() = default;
    FLiberaCompiledMaterialRefresh(const FLiberaCompiledMaterialRefresh&) = delete;
    FLiberaCompiledMaterialRefresh& operator=(const FLiberaCompiledMaterialRefresh&) = delete;
#if WITH_EDITOR
    ~FLiberaCompiledMaterialRefresh() { Stop(); }
    /** Game thread, once the primitive is added: renews its draw commands when a material it uses, or the parent of one, is compiled. */
    void Start(FPrimitiveSceneProxy& Proxy, const FPrimitiveSceneProxyDesc& Desc);
    /** Game thread, before the primitive is removed from the scene (which deletes the proxy). */
    void Stop();

private:
    FDelegateHandle Handle;
#else
    void Start(FPrimitiveSceneProxy&, const FPrimitiveSceneProxyDesc&) {}
    void Stop() {}
#endif
};
