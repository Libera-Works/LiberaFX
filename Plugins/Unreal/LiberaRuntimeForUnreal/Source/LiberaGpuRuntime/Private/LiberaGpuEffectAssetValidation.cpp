// ULiberaGpuEffectAsset::ValidateProgram: a saved or imported program re-checked before it runs. Packets
// and the sprite timeline go through Core's rules (liberafx/engine/Gpu/LbGpuPayload.h); the rest is the asset's own shape.
#include "LiberaGpuEffectAsset.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "Misc/DataValidation.h"

namespace
{
uint32 PacketWord(const TArray<uint8>& bytes, int32 offset)
{
    return uint32(bytes[offset]) | uint32(bytes[offset + 1]) << 8 | uint32(bytes[offset + 2]) << 16 | uint32(bytes[offset + 3]) << 24;
}
}

uint32 ULiberaGpuEffectAsset::GetCustomFloatStride() const
{
    return Kernels.IsEmpty() || Kernels[0].Bytes.Num() < 64 ? 0u : PacketWord(Kernels[0].Bytes, 52) >> 16;
}

uint32 ULiberaGpuEffectAsset::GetParticleLayout() const
{
    return Kernels.IsEmpty() || Kernels[0].Bytes.Num() < 64 ? 0u : PacketWord(Kernels[0].Bytes, 52) & 0xffffu;
}

bool ULiberaGpuEffectAsset::ValidateProgram(FString& error) const
{
    namespace lbgpu = liberafx::gpu_payload;
    if (Capacity <= 0 || uint64(Capacity) * liberafx::gpu::kLbGpuFullParticleBytes > MaximumGpuBytes || Kernels.Num() != 2 || Kernels[0].bUpdate ||
        !Kernels[1].bUpdate || Flow.Num() > 130 || Textures.Num() > int32(lbgpu::kLbMaxResources))
    {
        error = TEXT("Invalid GPU program limits: one Spawn and one Update kernel.");
        return false;
    }
    if (ContentHash.Len() != 64)
    {
        error = TEXT("The GPU program has no hash.");
        return false;
    }
    for (const auto& texture : Textures)
    {
        FGuid producer;
        const auto output = texture.GetGeneratedOutput();
        const auto generatedOutputValid = output == lbgpu::GeneratedOutput::Dye || output == lbgpu::GeneratedOutput::Color ||
            output == lbgpu::GeneratedOutput::Field;
        if ((texture.IsGenerated() && (texture.bBuiltinWhite || texture.Texture ||
                !FGuid::Parse(texture.GeneratedProducerNodeId, producer) || !producer.IsValid() || !generatedOutputValid)) ||
            (texture.bSceneDepth && (texture.IsGenerated() || texture.bBuiltinWhite || texture.Texture)) ||
            (!texture.IsGenerated() && !texture.bSceneDepth &&
                ((texture.bBuiltinWhite && texture.Texture) || (!texture.bBuiltinWhite && !texture.Texture))))
        {
            error = TEXT("Missing GPU texture dependency.");
            return false;
        }
    }
    const auto customStride = GetCustomFloatStride();
    const auto particleLayout = GetParticleLayout();
    auto programBytes = uint64{};
    auto registers = uint32{};
    for (auto stage = 0; stage < 2; ++stage)
    {
        const auto& kernel = Kernels[stage];
        const auto id = FTCHARToUTF8(*kernel.Id, kernel.Id.Len());
        auto use = lbgpu::PacketUse{};
        auto message = std::string{};
        if (lbgpu::validateKernelPacket(kernel.Bytes.GetData(), static_cast<std::size_t>(kernel.Bytes.Num()),
                std::string(id.Get(), static_cast<std::size_t>(id.Length())), static_cast<std::uint32_t>(stage), customStride, use,
                &message) != liberafx::Result::Ok)
        {
            error = TEXT("Invalid GPU kernel packet: ") + FString(UTF8_TO_TCHAR(message.c_str()));
            return false;
        }
        if (use.particleLayout != particleLayout)
        {
            error = TEXT("The two kernels of a GPU program do not have the same particle layout; export the effect again.");
            return false;
        }
        // A slot whose depth a packet reads must be a Scene Depth slot.
        for (auto slot = 0; slot < int32(lbgpu::kLbMaxResources); ++slot)
            if (use.sceneDepth[slot] && (!Textures.IsValidIndex(slot) || !Textures[slot].bSceneDepth))
            {
                error = TEXT("A GPU kernel samples a resource slot of another kind.");
                return false;
            }
        registers = FMath::Max(registers, PacketWord(kernel.Bytes, 16));
        programBytes += uint64(kernel.Bytes.Num());
    }
    if (liberafx::gpu::gpuParticleStorageBytes(Capacity, particleLayout, customStride) + uint64(Capacity) * registers * 4 + programBytes > MaximumGpuBytes)
    {
        error = TEXT("Combined GPU particle, register, and instruction buffer budget exceeded.");
        return false;
    }
    if (Flow.Num() < 2 || Flow[0].Kind != TEXT("Spawn") || Flow[0].Index != 0 || Flow[1].Kind != TEXT("Update") || Flow[1].Index != 1)
    {
        error = TEXT("Invalid GPU dispatch flow.");
        return false;
    }
    // Constraints was one struct before #469. An asset saved then loads with its link topologies and no Constraints.
    for (const auto& draw : TopologyDraws)
        if (draw.Links != 0 && !Constraints.IsValidIndex(int32(draw.Constraint)))
        {
            error = TEXT("This GPU effect has links without their Constraint: it was saved by an older version. Import its .lfxgpu file again.");
            return false;
        }
    for (auto index = 2; index < Flow.Num(); ++index)
    {
        const auto& step = Flow[index];
        // A render step has no texture: its textures come only through its materials.
        if (step.Kind != TEXT("RenderSprite") || step.Index != INDEX_NONE ||
            !FMath::IsFinite(step.SizeScale) || step.SizeScale <= 0 || step.SizeScale > 10000)
        {
            error = TEXT("Invalid GPU render step texture or sizeScale.");
            return false;
        }
        if (step.bSpriteAnimation)
        {
            auto values = TArray<double>{};
            values.Reserve(step.SpriteValues.Num());
            for (const auto value : step.SpriteValues) values.Add(value);
            auto sprite = liberafx::ParticleSpriteAnimation{};
            if (step.SpritePartCount < 0 || step.SpritePartCount > 32 || step.SpriteValues.Num() > 1'200'000 ||
                sprite.configure(values.GetData(), values.Num(), step.SpritePartCount) != liberafx::Result::Ok || !sprite.gpuCompatible())
            {
                error = TEXT("Invalid saved particle sprite timeline.");
                return false;
            }
        }
    }
    return true;
}

#if WITH_EDITOR
EDataValidationResult ULiberaGpuEffectAsset::IsDataValid(FDataValidationContext& context) const
{
    FString error;
    if (!ValidateProgram(error))
    {
        context.AddError(FText::FromString(error));
        return EDataValidationResult::Invalid;
    }
    return EDataValidationResult::Valid;
}
#endif
