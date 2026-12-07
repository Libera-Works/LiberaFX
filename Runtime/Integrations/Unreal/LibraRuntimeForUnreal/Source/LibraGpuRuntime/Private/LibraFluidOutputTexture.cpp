#include "LibraFluidOutputTexture.h"
#include "LibraGpuState.h"

class FLibraFluidOutputResource final : public FTextureResource
{
public:
    FLibraFluidOutputResource(const TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe>& state,
        int32 output, FRHITextureReference* reference)
        : Source(state), Output(output)
    {
        SetTextureReference(reference);
    }
    virtual uint32 GetSizeX() const override { return Source->FluidSettings.width; }
    virtual uint32 GetSizeY() const override { return Source->FluidSettings.height; }
    virtual void InitRHI(FRHICommandListBase& commands) override
    {
        const auto& target = Output == 1 ? Source->FluidFieldOutput
            : Output == 2 ? Source->FluidColorOutput : Source->FluidOutput;
        if (target)
        {
            TextureRHI = target->GetRHI();
            SamplerStateRHI = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            commands.UpdateTextureReference(GetTextureReference(), TextureRHI);
        }
    }
    virtual void ReleaseRHI() override
    {
        RHIClearTextureReference(GetTextureReference());
        FTexture::ReleaseRHI();
    }
private:
    TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe> Source;
    int32 Output;
};

void ULibraFluidOutputTexture::Initialize(
    const TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe>& state, int32 output)
{
    Source = state;
    Output = output;
    NeverStream = true;
    SRGB = false;
    Width = state->FluidSettings.width;
    Height = state->FluidSettings.height;
    UTexture::UpdateResource();
}

FTextureResource* ULibraFluidOutputTexture::CreateResource()
{
    return Source ? new FLibraFluidOutputResource(Source, Output, TextureReference.TextureReferenceRHI) : nullptr;
}

void ULibraFluidOutputTexture::Invalidate()
{
    ReleaseResource();
    Source.Reset();
}
