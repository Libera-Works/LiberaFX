// #112 render targets (docs/design/post-process.md §1.2–§1.4, §2.1): renderers under a Render Texture target never
// draw into the scene colour. CPU, Direct Draw and GPU sprites submit their quads to the world's render target
// registry, which draws them into the slot's per-view texture after translucency (LiberaRenderTargetRegistry.h);
// a material of the post process can then read it. Models, ribbons, metaballs and Engine Material sprites are primitives that only the
// slot's mesh pass draws (FLiberaDrawPlacement::Slot).
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "LiberaProceduralGpu.h"
#include "LiberaProceduralScope.h"
#include "Render/LiberaRenderTargets.h"
#include "liberafx/engine/Gpu/LbInstanceLayout.generated.h"

namespace
{
constexpr int32 SpriteChannelStride = LiberaSpriteMaterials::kLbSystemChannels + 1;

FTextureReferenceRHIRef Reference(UTexture* texture)
{
    return texture ? texture->TextureReference.TextureReferenceRHI : FTextureReferenceRHIRef{};
}

void BindMaterial(const FLiberaProceduralMaterialBinding& binding, FLiberaRenderTargetMaterial& material)
{
    material.Program = Reference(binding.Program);
    for (auto index = 0; index < LIBERA_PIXEL_MAX_TEXTURES; ++index) material.Textures[index] = Reference(binding.Textures[index]);
    material.Count = binding.Program ? binding.Count : 0;
    material.Result = binding.Result;
    material.Time = binding.Time;
    material.Emission = binding.Emission;
    material.Surface = binding.Surface;
}
}

bool FLiberaSpawnableRenderState::FImpl::ReadRenderTarget(const liberafx::draw::Target& target, FName& slot, int8* blend)
{
    slot = NAME_None;
    if (blend) *blend = -1;
    if (target.kind != liberafx::draw::TargetKind::RenderTexture) return true;
    const auto name = Text(target.slot);
    slot = FName(*name);
    if (blend) *blend = LiberaDrawPlacement::SlotBlendIndex(target.blend);
    if (!GetLiberaRenderTargetSlots().ContainsByPredicate([&](const auto& item) { return item.Name == slot; }))
        return Fail(FString::Printf(TEXT("This project has no render target slot '%s' (Project "
            "Settings > Libera Render Targets): define it as in the editor's project settings."), *name));
    return true;
}

TUniquePtr<FLiberaRenderTargetHandle> FLiberaSpawnableRenderState::FImpl::MakeRenderTargetHandle(FName slot, int8 blend,
    const FLiberaDrawPlacement& placement) const
{
    const auto* subsystem = ULiberaRenderTargetSubsystem::Find(Owner.GetWorld());
    const auto registry = subsystem ? subsystem->GetRegistry() : nullptr;
    return registry ? MakeUnique<FLiberaRenderTargetHandle>(registry.ToSharedRef(), slot, blend, placement.Order, placement.ViewToken) : nullptr;
}

void FLiberaSpawnableRenderState::FImpl::SubmitCpuSpriteTarget(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, const FVector& origin, bool visible)
{
    if (!batch.RenderTarget) batch.RenderTarget = MakeRenderTargetHandle(system.TargetSlot, system.TargetBlend, system.Placement);
    if (!batch.RenderTarget) return;
    const auto count = batch.Matrices.Num();
    if (!visible || count == 0 || batch.Colors.Num() != count || batch.SpriteChannels.Num() != count * SpriteChannelStride)
    {
        batch.RenderTarget->Clear();
        return;
    }
    auto sprites = FLiberaRenderTargetSprites{};
    sprites.Origin = origin;
    sprites.CustomStride = liberafx::gpu::kLbSpriteChannelsRowCount + 1; // and the index of the material
    sprites.Instances.Reserve(count * liberafx::gpu::kLbInstanceRowCount);
    sprites.Custom.Reserve(count * sprites.CustomStride);
    for (auto index = 0; index < count; ++index)
    {
        // Host affine rows of the unit quad (row-vector FMatrix: rows are the axes, the fourth the centre).
        const auto& matrix = batch.Matrices[index];
        for (auto row = 0; row < 3; ++row)
            sprites.Instances.Emplace(float(matrix.M[0][row]), float(matrix.M[1][row]), float(matrix.M[2][row]),
                float(matrix.M[3][row] - origin[row]));
        const auto& color = batch.Colors[index];
        sprites.Instances.Emplace(color.R, color.G, color.B, color.A);
        const auto* channels = batch.SpriteChannels.GetData() + index * SpriteChannelStride;
        for (auto texel = 0; texel < int32(liberafx::gpu::kLbSpriteChannelsRowCount); ++texel)
            sprites.Custom.Emplace(channels[texel * 4], channels[texel * 4 + 1], channels[texel * 4 + 2], channels[texel * 4 + 3]);
        sprites.Custom.Emplace(channels[16], 0.0f, 0.0f, 0.0f);
    }
    SubmitCpuSpriteTargetMaterial(instance, system, batch, sprites.Material);
    batch.RenderTarget->Submit(MoveTemp(sprites));
}

void FLiberaSpawnableRenderState::FImpl::SubmitCpuSpriteTargetMaterial(FInstance& instance, const FCpuParticleDraw& system,
    const LiberaCpuParticleRendering::FBatch& batch, FLiberaRenderTargetMaterial& material)
{
    auto binding = FLiberaProceduralMaterialBinding{};
    if (system.ProceduralMaterial.IsEmpty() || !instance.Procedural ||
        !instance.Procedural->GetMaterialBinding(system.ProceduralMaterial, binding))
        return;
    BindMaterial(binding, material);
    if (batch.ParticleValuesTexture.IsValid()) material.Values = Reference(batch.ParticleValuesTexture.Get());
    if (batch.ExtraCount && batch.ExtraTexture.IsValid())
    {
        material.Extra = Reference(batch.ExtraTexture.Get());
        material.ExtraCount = batch.ExtraCount;
        material.ExtraWidth = uint32(batch.ExtraTexture->GetSizeX());
    }
}

void FLiberaSpawnableRenderState::FImpl::SubmitGpuSpriteTarget(FInstance& instance, int32 index, bool visible)
{
    if (!instance.GpuRenderTargets.IsValidIndex(index) || !instance.GpuRenderTargets[index]) return;
    auto& handle = *instance.GpuRenderTargets[index];
    const auto& model = instance.Definition->GpuModels[index];
    FLiberaGpuEffectRuntime* runtime = nullptr;
    const auto& id = instance.Definition->GpuNodeIds.IsValidIndex(model.GpuIndex) ? instance.Definition->GpuNodeIds[model.GpuIndex] : FGuid{};
    for (auto gpu = 0; gpu < instance.Gpu.Num(); ++gpu)
        if (instance.GpuRuntimeNodeIds.IsValidIndex(gpu) && instance.GpuRuntimeNodeIds[gpu] == id && !instance.GpuRuntimeIsFluid[gpu])
            runtime = instance.Gpu[gpu].Get();
    auto source = visible && runtime ? runtime->GetRenderTargetSpriteSource(model.FlowId) : FLiberaRenderTargetGpuSource{};
    if (!source)
    {
        handle.Clear();
        return;
    }
    auto sprites = FLiberaRenderTargetSprites{};
    sprites.Gpu = MoveTemp(source);
    auto binding = FLiberaProceduralMaterialBinding{};
    if (!model.Sprite.ProceduralMaterial.IsEmpty() && instance.Procedural &&
        instance.Procedural->GetMaterialBinding(model.Sprite.ProceduralMaterial, binding))
        BindMaterial(binding, sprites.Material);
    handle.Submit(MoveTemp(sprites));
}
