#include "LiberaCompiledMaterialRefresh.h"

#if WITH_EDITOR
#include "EngineModule.h"
#include "Materials/Material.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "RendererInterface.h"
#include "RenderingThread.h"

void FLiberaCompiledMaterialRefresh::Start(FPrimitiveSceneProxy& Proxy, const FPrimitiveSceneProxyDesc& Desc)
{
    check(IsInGameThread());
    Stop();
    auto used = TArray<UMaterialInterface*>{};
    Desc.GetUsedMaterials(used);
    auto materials = TArray<TWeakObjectPtr<UMaterialInterface>, TInlineAllocator<2>>{};
    for (auto* material : used) materials.AddUnique(material);
    Handle = UMaterial::OnMaterialCompilationFinished().AddLambda([proxy = &Proxy, materials](UMaterialInterface* compiled)
    {
        if (!materials.ContainsByPredicate([compiled](const TWeakObjectPtr<UMaterialInterface>& material)
                { return material.IsValid() && (material == compiled || material->IsDependent(compiled)); })) return;
        // The compiled shaders reach the render thread before this command, and the primitive's removal comes after it.
        ENQUEUE_RENDER_COMMAND(LiberaMaterialCompiled)([proxy](FRHICommandListImmediate&)
        {
            GetRendererModule().RequestStaticMeshUpdate(proxy->GetPrimitiveSceneInfo());
        });
    });
}

void FLiberaCompiledMaterialRefresh::Stop()
{
    if (!Handle.IsValid()) return;
    UMaterial::OnMaterialCompilationFinished().Remove(Handle);
    Handle.Reset();
}
#endif
