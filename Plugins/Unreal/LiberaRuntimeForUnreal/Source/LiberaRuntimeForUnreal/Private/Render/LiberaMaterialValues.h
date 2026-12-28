// The particle values a procedural master reads (its ParticleValues and ParticleExtraValues textures), of CPU sprites and of
// CPU ribbons (#341).
#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"

namespace LiberaCpuParticleRendering
{
// Uploads batch.ParticleValues and batch.ExtraValues (ExtraCount floats a row) into its textures and sets them on
// batch.Material. Game thread.
template<class Batch> bool UploadMaterialValues(Batch& batch)
{
    using namespace liberafx::procedural;
    const auto rows = static_cast<int32>(particleMaterialRows(batch.ParticleValues.Num()));
    if (rows == 0)
    {
        return true;
    }
    const auto byteCount = kLbParticleMaterialWidth * rows * 16;
    if (!batch.ParticleValuesTexture.IsValid() || batch.ParticleValuesTexture->GetSizeY() != rows)
    {
        auto* texture = UTexture2D::CreateTransient(kLbParticleMaterialWidth, rows, PF_A32B32G32R32F);
        if (!texture)
        {
            return false;
        }
        texture->SRGB = false; texture->Filter = TF_Nearest; texture->AddressX = texture->AddressY = TA_Clamp;
        auto& mip = texture->GetPlatformData()->Mips[0]; auto* pixels = mip.BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memzero(pixels, byteCount); FMemory::Memcpy(pixels, batch.ParticleValues.GetData(), batch.ParticleValues.Num() * sizeof(LiberaParticleMaterialValues));
        mip.BulkData.Unlock(); texture->UpdateResource(); batch.ParticleValuesTexture.Reset(texture);
    }
    else
    {
        auto* bytes = new uint8[byteCount]{};
        FMemory::Memcpy(bytes, batch.ParticleValues.GetData(), batch.ParticleValues.Num() * sizeof(LiberaParticleMaterialValues));
        auto* region = new FUpdateTextureRegion2D(0, 0, 0, 0, kLbParticleMaterialWidth, rows);
        batch.ParticleValuesTexture->UpdateTextureRegions(0, 1, region, kLbParticleMaterialWidth * 16, 16, bytes,
            [](uint8* data, const FUpdateTextureRegion2D* regions) { delete[] data; delete regions; });
    }
    batch.Material->SetTextureParameterValue(TEXT("ParticleValues"), batch.ParticleValuesTexture.Get());
    batch.Material->SetScalarParameterValue(TEXT("ParticleExtraCount"), batch.ExtraCount);
    if (batch.ExtraCount)
    {
        const auto layout = particleCustomTextureLayout(batch.ParticleValues.Num(), batch.ExtraCount, GMaxTextureDimensions);
        if (!layout || layout.width * layout.height * 16 > MAX_int32 || layout.floats != static_cast<SIZE_T>(batch.ExtraValues.Num())) return false;
        const auto extraBytes = layout.width * layout.height * 16;
        if (!batch.ExtraTexture.IsValid() || batch.ExtraTexture->GetSizeX() != layout.width || batch.ExtraTexture->GetSizeY() != layout.height)
        {
            auto* texture = UTexture2D::CreateTransient(layout.width, layout.height, PF_A32B32G32R32F);
            if (!texture) return false;
            texture->SRGB = false; texture->Filter = TF_Nearest; texture->AddressX = texture->AddressY = TA_Clamp;
            auto& mip = texture->GetPlatformData()->Mips[0]; auto* pixels = mip.BulkData.Lock(LOCK_READ_WRITE);
            FMemory::Memzero(pixels, extraBytes); FMemory::Memcpy(pixels, batch.ExtraValues.GetData(), layout.floats * sizeof(float));
            mip.BulkData.Unlock(); texture->UpdateResource(); batch.ExtraTexture.Reset(texture);
        }
        else
        {
            auto* pixels = new uint8[extraBytes]{};
            FMemory::Memcpy(pixels, batch.ExtraValues.GetData(), layout.floats * sizeof(float));
            auto* region = new FUpdateTextureRegion2D(0, 0, 0, 0, layout.width, layout.height);
            batch.ExtraTexture->UpdateTextureRegions(0, 1, region, layout.width * 16, 16, pixels,
                [](uint8* data, const FUpdateTextureRegion2D* regions) { delete[] data; delete regions; });
        }
        batch.Material->SetTextureParameterValue(TEXT("ParticleExtraValues"), batch.ExtraTexture.Get());
        batch.Material->SetScalarParameterValue(TEXT("ParticleExtraWidth"), layout.width);
    }
    return true;
}
}
