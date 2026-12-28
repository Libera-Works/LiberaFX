#pragma once
#include "CoreMinimal.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/LiberaFX.h"

class UTexture;
struct FLiberaProceduralMaterialBinding
{
    UTexture* Program = nullptr;
    UTexture* Textures[LIBERA_PIXEL_MAX_TEXTURES]{};
    uint32 Count = 0; // procedural::programCount; 0 is no program
    int32 Result = 0; // a register, or -1 - n for constant row n
    float Time = 0, Emission = 1;
    float Surface = -2; // procedural_adapter::surfaceValue (#343)
    float MetresPerUnit = 0; // of the effect's basis (#162)
    bool operator==(const FLiberaProceduralMaterialBinding&) const = default;
};
class LIBERAGPURUNTIME_API FLiberaProceduralGpu final
{
public:
    FLiberaProceduralGpu();
    ~FLiberaProceduralGpu();
    bool Initialize(const LiberaProceduralPixelProgram& program, TConstArrayView<float> rows,
        TConstArrayView<UTexture*> textures, FString& error);
    bool Update(TConstArrayView<float> rows, double time);
    UTexture* GetTexture() const;
private:
    struct FState;
    TSharedPtr<FState, ESPMode::ThreadSafe> State;
    TStrongObjectPtr<UTextureRenderTarget2D> Output;
};
