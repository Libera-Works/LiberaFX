// #112 render targets (docs/design/post-process.md §1.2–§1.4, §2.1): renderers under a Render Texture target never
// draw into the scene colour. CPU, Direct Draw and GPU sprites submit their quads to the world's render target
// registry, which draws them into the slot's per-view texture after translucency (LiberaRenderTargetRegistry.h);
// the slot's consumer then reads it. Models, ribbons, metaballs and Engine Material sprites under a Render Texture
// target are skipped for now (R4), with one log line per renderer kind and slot.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "LiberaProceduralGpu.h"
#include "LiberaProceduralScope.h"
#include "Render/LiberaRenderTargets.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaSpawnableRenderTargets, Log, All);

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
    for (auto index = 0; index < 4; ++index) material.Textures[index] = Reference(binding.Textures[index]);
    material.Count = binding.Program ? binding.Count : 0;
    material.OutputRegister = binding.OutputRegister;
    material.Time = binding.Time;
    material.Emission = binding.Emission;
}
}

bool FLiberaSpawnableRenderState::FImpl::ReadRenderTarget(const TSharedPtr<FJsonObject>& object, FName& slot, int8* blend)
{
    slot = NAME_None;
    if (blend) *blend = -1;
    const TSharedPtr<FJsonObject>* target = nullptr;
    if (!object || !object->HasField(TEXT("target"))) return true;
    auto kind = FString{}, name = FString{};
    if (!object->TryGetObjectField(TEXT("target"), target) || !(*target)->TryGetStringField(TEXT("kind"), kind) ||
        (kind != TEXT("framebuffer") && kind != TEXT("renderTexture")))
        return Fail(TEXT("A renderer's target is framebuffer or renderTexture."));
    if (kind == TEXT("framebuffer")) return true;
    if (!(*target)->TryGetStringField(TEXT("slot"), name) || name.IsEmpty())
        return Fail(TEXT("A renderTexture target needs its slot name."));
    slot = FName(*name);
    auto blendName = FString{};
    if ((*target)->TryGetStringField(TEXT("blend"), blendName))
    {
        const auto index = LiberaRenderTargetBlendIndex(blendName);
        if (index < 0) return Fail(TEXT("A renderer's target blend is Add, Max, Alpha or Multiply."));
        if (blend) *blend = index;
    }
    if (!GetLiberaRenderTargetSlots().ContainsByPredicate([&](const auto& item) { return item.Name == slot; }))
        return Fail(FString::Printf(TEXT("This project has no render target slot '%s' (Resources/RenderTargets.json or Project "
            "Settings > Libera Render Targets): define it as in the editor's project settings."), *name));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::SkipRenderTarget(FName slot, const TCHAR* renderer)
{
    if (slot.IsNone()) return false;
    static TSet<FString> logged;
    const auto key = FString::Printf(TEXT("%s|%s"), renderer, *slot.ToString());
    if (!logged.Contains(key))
    {
        logged.Add(key);
        UE_LOG(LogLiberaSpawnableRenderTargets, Log,
            TEXT("%s under the render target slot '%s' is not drawn yet (GPU Ribbon Draws have no render target path); "
                 "it is skipped and never drawn into the scene."), renderer, *slot.ToString());
    }
    return true;
}

TUniquePtr<FLiberaRenderTargetHandle> FLiberaSpawnableRenderState::FImpl::MakeRenderTargetHandle(FName slot, int8 blend,
    int32 order) const
{
    const auto* subsystem = ULiberaRenderTargetSubsystem::Find(Owner.GetWorld());
    const auto registry = subsystem ? subsystem->GetRegistry() : nullptr;
    return registry ? MakeUnique<FLiberaRenderTargetHandle>(registry.ToSharedRef(), slot, blend, order) : nullptr;
}

void FLiberaSpawnableRenderState::FImpl::SubmitCpuSpriteTarget(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, const FVector& origin, bool visible)
{
    if (!batch.RenderTarget) batch.RenderTarget = MakeRenderTargetHandle(system.TargetSlot, system.TargetBlend, system.Placement.Order);
    if (!batch.RenderTarget) return;
    const auto count = batch.Matrices.Num();
    if (!visible || count == 0 || batch.Colors.Num() != count || batch.SpriteChannels.Num() != count * SpriteChannelStride)
    {
        batch.RenderTarget->Clear();
        return;
    }
    auto sprites = FLiberaRenderTargetSprites{};
    sprites.Origin = origin;
    sprites.CustomStride = 5;
    sprites.Instances.Reserve(count * 4);
    sprites.Custom.Reserve(count * 5);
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
        for (auto texel = 0; texel < 4; ++texel)
            sprites.Custom.Emplace(channels[texel * 4], channels[texel * 4 + 1], channels[texel * 4 + 2], channels[texel * 4 + 3]);
        sprites.Custom.Emplace(channels[16], 0.0f, 0.0f, 0.0f);
    }
    auto binding = FLiberaProceduralMaterialBinding{};
    if (!system.ProceduralMaterial.IsEmpty() && instance.Procedural &&
        instance.Procedural->GetMaterialBinding(system.ProceduralMaterial, binding))
    {
        BindMaterial(binding, sprites.Material);
        if (!batch.ParticleValues.IsEmpty() && batch.ParticleValuesTexture.IsValid())
            sprites.Material.Values = Reference(batch.ParticleValuesTexture.Get());
        if (batch.ExtraCount && batch.ExtraTexture.IsValid())
        {
            sprites.Material.Extra = Reference(batch.ExtraTexture.Get());
            sprites.Material.ExtraCount = batch.ExtraCount;
            sprites.Material.ExtraWidth = uint32(batch.ExtraTexture->GetSizeX());
        }
    }
    batch.RenderTarget->Submit(MoveTemp(sprites));
}

void FLiberaSpawnableRenderState::FImpl::SubmitGpuSpriteTarget(FInstance& instance, int32 index, bool visible)
{
    if (!instance.GpuRenderTargets.IsValidIndex(index) || !instance.GpuRenderTargets[index]) return;
    auto& handle = *instance.GpuRenderTargets[index];
    const auto& model = instance.Definition->GpuModels[index];
    ULiberaGpuEffectRuntime* runtime = nullptr;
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
