#include "LiberaProceduralMaterial.h"
#include "LiberaShippedAsset.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/Texture2D.h"

namespace LiberaProceduralMaterial
{
FName TextureParameter(int32 slot)
{
    static const auto names = []
    {
        TStaticArray<FName, LIBERA_PIXEL_MAX_TEXTURES> made;
        for (auto index = 0; index < LIBERA_PIXEL_MAX_TEXTURES; ++index) made[index] = FName(*FString::Printf(TEXT("PixelTexture%d"), index));
        return made;
    }();
    return names[slot];
}
static UTexture2D* OnePixel(TStrongObjectPtr<UTexture2D>& kept, FColor color)
{
    if (!kept.IsValid())
    {
        auto* texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
        if (!texture)
        {
            return nullptr;
        }
        texture->SRGB = false;
        auto& mip = texture->GetPlatformData()->Mips[0];
        auto* pixel = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
        *pixel = color;
        mip.BulkData.Unlock();
        texture->UpdateResource();
        kept.Reset(texture);
    }
    return kept.Get();
}
UTexture2D* WhiteTexture()
{
    static TStrongObjectPtr<UTexture2D> white;
    return OnePixel(white, FColor::White);
}
UTexture2D* ClearTexture()
{
    static TStrongObjectPtr<UTexture2D> clear;
    return OnePixel(clear, FColor(0, 0, 0, 0));
}
// The kinds in the order of their masters' names.
static UMaterialInterface* master(liberafx::procedural_adapter::Blend blend, bool doubleSided, FString& error, int32 kind, bool fog)
{
    static const TCHAR* const kinds[] = {TEXT("Mesh"), TEXT("Ribbon"), TEXT("Sprite"), TEXT("Moving")};
    static const TCHAR* const blends[] = {TEXT("Alpha"), TEXT("Additive"), TEXT("Opaque"), TEXT("Masked")};
    static TStrongObjectPtr<UMaterialInterface> kept[UE_ARRAY_COUNT(kinds)][UE_ARRAY_COUNT(blends)][2][2];
    fog |= liberafx::procedural_adapter::writesDepth(blend);
    auto& slot = kept[kind][static_cast<int32>(blend)][doubleSided ? 0 : 1][fog ? 0 : 1];
    return slot.IsValid() ? slot.Get() : LiberaShippedMaster(slot, FString::Printf(TEXT("M_Procedural_%s_%s_%s%s"), kinds[kind],
        blends[static_cast<int32>(blend)], doubleSided ? TEXT("Double") : TEXT("Single"), fog ? TEXT("") : TEXT("_NoFog")), error);
}

UMaterialInterface* Resolve(liberafx::procedural_adapter::Blend blend, bool doubleSided, FString& error, bool ribbon, bool fog)
{
    return master(blend, doubleSided, error, ribbon ? 1 : 0, fog);
}

UMaterialInterface* ResolveSprite(liberafx::procedural_adapter::Blend blend, FString& error, bool doubleSided, bool moving, bool fog)
{
    return master(blend, doubleSided, error, moving ? 3 : 2, fog);
}
}
