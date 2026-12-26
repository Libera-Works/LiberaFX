#include "Render/LiberaWaterExtent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include <atomic>

namespace LiberaWaterExtent
{
namespace
{
// Render thread.
FTextureRenderTargetResource* GLiberaWaterResource = nullptr;
TRefCountPtr<IPooledRenderTarget> GLiberaWaterTarget;
bool GLiberaWaterWritten = false;
// Texels that the views of the last frames wanted.
std::atomic<int32> GLiberaWaterWidth{1}, GLiberaWaterHeight{1};

FRDGTextureRef Register(FRDGBuilder& graph)
{
    const auto rhi = GLiberaWaterResource ? GLiberaWaterResource->GetRenderTargetTexture() : FTextureRHIRef{};
    if (!rhi) return nullptr;
    if (!GLiberaWaterTarget || GLiberaWaterTarget->GetRHI() != rhi) GLiberaWaterTarget = CreateRenderTarget(rhi, TEXT("LiberaWaterExtent"));
    return graph.RegisterExternalTexture(GLiberaWaterTarget);
}

void Share(UTextureRenderTarget2D* texture)
{
    ENQUEUE_RENDER_COMMAND(LiberaWaterExtentResource)([resource = texture->GameThread_GetRenderTargetResource()](FRHICommandListImmediate&)
    {
        if (GLiberaWaterResource != resource) GLiberaWaterTarget.SafeRelease();
        GLiberaWaterResource = resource;
    });
}
}

UTextureRenderTarget2D* Texture()
{
    // At exit the engine ignores what a static of this kind releases (GExitPurge).
    static TStrongObjectPtr<UTextureRenderTarget2D> shipped;
    if (!shipped.IsValid())
        shipped.Reset(LoadObject<UTextureRenderTarget2D>(nullptr,
            TEXT("/LiberaRuntimeForUnreal/Materials/RT_LiberaWaterExtent.RT_LiberaWaterExtent"), nullptr, LOAD_NoWarn));
    return shipped.Get();
}

void Update()
{
    auto* texture = Texture();
    if (!texture) return;
    const auto width = FMath::Max(texture->SizeX, GLiberaWaterWidth.load(std::memory_order_relaxed));
    const auto height = FMath::Max(texture->SizeY, GLiberaWaterHeight.load(std::memory_order_relaxed));
    if (width != texture->SizeX || height != texture->SizeY) texture->ResizeTarget(width, height);
    Share(texture);
}

void Expect(FIntPoint size)
{
    // Half of the views, whose places the engine rounds up to 8.
    const auto width = FMath::DivideAndRoundUp(size.X, 8) * 4, height = FMath::DivideAndRoundUp(size.Y, 8) * 4;
    auto* texture = Texture();
    if (!texture || (texture->SizeX >= width && texture->SizeY >= height)) return;
    texture->ResizeTarget(FMath::Max(texture->SizeX, width), FMath::Max(texture->SizeY, height));
    Share(texture);
}

void None()
{
    auto* texture = Texture();
    if (!texture) return;
    if (texture->SizeX != 1 || texture->SizeY != 1) texture->ResizeTarget(1, 1);
    // After the views that still had water.
    ENQUEUE_RENDER_COMMAND(LiberaWaterExtentNone)([](FRHICommandListImmediate&)
    {
        GLiberaWaterWidth.store(1, std::memory_order_relaxed);
        GLiberaWaterHeight.store(1, std::memory_order_relaxed);
        GLiberaWaterWritten = false;
    });
    Share(texture);
}

FRDGTextureRef Begin(FRDGBuilder& graph, FIntPoint size)
{
    GLiberaWaterWidth.store(FMath::Max(size.X, GLiberaWaterWidth.load(std::memory_order_relaxed)), std::memory_order_relaxed);
    GLiberaWaterHeight.store(FMath::Max(size.Y, GLiberaWaterHeight.load(std::memory_order_relaxed)), std::memory_order_relaxed);
    auto* texture = Register(graph);
    if (!texture || texture->Desc.Extent.X < size.X || texture->Desc.Extent.Y < size.Y) return nullptr;
    graph.UseInternalAccessMode(texture);
    if (!GLiberaWaterWritten) AddClearRenderTargetPass(graph, texture, FLinearColor(kLbNoWater, kLbNoWater, 0, 0));
    GLiberaWaterWritten = true;
    return texture;
}

void End(FRDGBuilder& graph, FRDGTextureRef texture)
{
    graph.UseExternalAccessMode(texture, ERHIAccess::SRVMask);
}

void Clear(FRDGBuilder& graph)
{
    if (!GLiberaWaterWritten) return;
    GLiberaWaterWritten = false;
    auto* texture = Register(graph);
    if (!texture) return;
    graph.UseInternalAccessMode(texture);
    AddClearRenderTargetPass(graph, texture, FLinearColor(kLbNoWater, kLbNoWater, 0, 0));
    End(graph, texture);
}

void Shutdown()
{
    GLiberaWaterTarget.SafeRelease();
    GLiberaWaterResource = nullptr;
    GLiberaWaterWritten = false;
}
}
