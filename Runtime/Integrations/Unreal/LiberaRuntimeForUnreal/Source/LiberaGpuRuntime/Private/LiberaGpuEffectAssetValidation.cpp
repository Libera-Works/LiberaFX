// ULiberaGpuEffectAsset::ValidateProgram: a saved or imported program re-checked before it runs. Packets, the hash
// and the sprite timeline go through Core's rules (liberafx/gpu/LbGpuPayload.h); the rest is the asset's own shape.
#include "LiberaGpuEffectAsset.h"
#include "liberafx/LbParticleSprite.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"
#include "Misc/DataValidation.h"

using liberafx::gpu::kLbGpuParticleStrideBytes;

namespace
{
uint32 PacketWord(const TArray<uint8>& bytes, int32 offset)
{
    return uint32(bytes[offset]) | uint32(bytes[offset + 1]) << 8 | uint32(bytes[offset + 2]) << 16 | uint32(bytes[offset + 3]) << 24;
}
}

uint32 ULiberaGpuEffectAsset::GetCustomFloatStride() const
{
    return Kernels.IsEmpty() || Kernels[0].Bytes.Num() < 64 ? 0u : PacketWord(Kernels[0].Bytes, 52);
}

bool ULiberaGpuEffectAsset::ValidateProgram(FString& error) const
{
    namespace lbgpu = liberafx::gpu_payload;
    if (Capacity <= 0 || uint64(Capacity) * kLbGpuParticleStrideBytes > MaximumGpuBytes || Kernels.Num() != 2 || Kernels[0].bUpdate ||
        !Kernels[1].bUpdate || Flow.Num() > 130 || Textures.Num() > int32(lbgpu::kLbMaxResources))
    {
        error = TEXT("Invalid GPU program limits: one Spawn and one Update kernel.");
        return false;
    }
    {
        const auto canonical = FTCHARToUTF8(*CanonicalJson, CanonicalJson.Len());
        const auto hash = lbgpu::sha256Hex(reinterpret_cast<const std::uint8_t*>(canonical.Get()), static_cast<std::size_t>(canonical.Length()));
        if (ContentHash != FString(UTF8_TO_TCHAR(hash.c_str())))
        {
            error = TEXT("GPU program IR hash mismatch.");
            return false;
        }
    }
    FString volumeProducer;
    for (const auto& texture : Textures)
    {
        FGuid producer;
        const auto output = texture.GetGeneratedOutput();
        const auto generatedOutputValid = texture.bField
            ? (texture.bFieldVolume ? output == lbgpu::GeneratedOutput::Volume && !texture.bGeneratedPlaneCoordinates
                : output == lbgpu::GeneratedOutput::Field && texture.bGeneratedPlaneCoordinates)
            : !texture.bFlowMap && (output == lbgpu::GeneratedOutput::Dye || output == lbgpu::GeneratedOutput::Color ||
                output == lbgpu::GeneratedOutput::Field);
        if ((texture.IsGenerated() && (texture.bBuiltinWhite || texture.Texture ||
                !FGuid::Parse(texture.GeneratedProducerNodeId, producer) || !producer.IsValid() || !generatedOutputValid)) ||
            (texture.bSceneDepth && (texture.IsGenerated() || texture.bBuiltinWhite || texture.Texture || texture.bField || texture.bFlowMap)) ||
            (!texture.IsGenerated() && !texture.bSceneDepth &&
                (texture.bField || (texture.bBuiltinWhite && texture.Texture) || (!texture.bBuiltinWhite && !texture.Texture))))
        {
            error = TEXT("Missing GPU texture dependency.");
            return false;
        }
        // The interpreter binds one Fluid 3D Published buffer per program.
        if (texture.bFieldVolume)
        {
            if (!volumeProducer.IsEmpty() && volumeProducer != texture.GeneratedProducerNodeId)
            {
                error = TEXT("A GPU particle program can read the fields of one Fluid 3D only.");
                return false;
            }
            volumeProducer = texture.GeneratedProducerNodeId;
        }
    }
    const auto customStride = GetCustomFloatStride();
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
        // The slots a packet samples must be of the kind it samples.
        for (auto slot = 0; slot < int32(lbgpu::kLbMaxResources); ++slot)
        {
            if (!use.flowMap[slot] && !use.field[slot] && !use.sceneDepth[slot]) continue;
            if (!Textures.IsValidIndex(slot) || use.flowMap[slot] != Textures[slot].bFlowMap ||
                use.field[slot] != Textures[slot].bField || use.sceneDepth[slot] != Textures[slot].bSceneDepth)
            {
                error = TEXT("A GPU kernel samples a resource slot of another kind.");
                return false;
            }
        }
        registers = FMath::Max(registers, PacketWord(kernel.Bytes, 16));
        programBytes += uint64(kernel.Bytes.Num());
    }
    if (liberafx::gpu::gpuParticleStorageBytes(Capacity, customStride) + uint64(Capacity) * registers * 4 + programBytes > MaximumGpuBytes)
    {
        error = TEXT("Combined GPU particle, register, and instruction buffer budget exceeded.");
        return false;
    }
    if (Flow.Num() < 2 || Flow[0].Kind != TEXT("Spawn") || Flow[0].Index != 0 || Flow[1].Kind != TEXT("Update") || Flow[1].Index != 1)
    {
        error = TEXT("Invalid GPU dispatch flow.");
        return false;
    }
    for (auto index = 2; index < Flow.Num(); ++index)
    {
        const auto& step = Flow[index];
        // A render step has no texture: its textures come only through its materials.
        if (step.Kind != TEXT("RenderSprite") || step.Index != INDEX_NONE ||
            (step.BillboardBlend != ELiberaGpuBillboardBlend::Alpha && step.BillboardBlend != ELiberaGpuBillboardBlend::Additive) ||
            !FMath::IsFinite(step.SizeScale) || step.SizeScale <= 0 || step.SizeScale > 10000)
        {
            error = TEXT("Invalid GPU render step texture, blend mode, or sizeScale.");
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
