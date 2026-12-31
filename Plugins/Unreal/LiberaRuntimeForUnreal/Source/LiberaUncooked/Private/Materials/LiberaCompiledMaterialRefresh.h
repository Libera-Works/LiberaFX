// #308: a static mesh primitive drawn while its material still compiles is drawn with the engine's default material, and the
// renderer keeps the draw commands it made for that. When the compile ends, the engine renews the primitives of components;
// LIBERA FX's primitives belong to none, so they ask for it themselves. (Dynamic meshes, and translucent ones, get their
// draw commands every frame and need nothing.)
#pragma once

#include "LiberaEditorServices.h"

class FLiberaCompiledMaterialRefresh final : public ILiberaMaterialRefresh
{
public:
    // Renews the primitive's draw commands when a material it uses, or the parent of one, is compiled.
    FLiberaCompiledMaterialRefresh(FPrimitiveSceneProxy& Proxy, const FPrimitiveSceneProxyDesc& Desc);
    // Before the primitive is removed from the scene, which deletes the proxy.
    virtual ~FLiberaCompiledMaterialRefresh() override;

private:
    FDelegateHandle Handle;
};
