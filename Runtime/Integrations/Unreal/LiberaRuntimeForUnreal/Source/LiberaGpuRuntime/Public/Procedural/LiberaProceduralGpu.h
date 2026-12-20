#pragma once
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/LbProceduralPixel.h"

class UTexture;
class UTextureRenderTarget2D;
struct FLiberaProceduralMaterialBinding
{
    UTexture* Program = nullptr;
    UTexture* Textures[4]{};
    uint32 Count = 0, OutputRegister = 0;
    float Time = 0, Emission = 1;
    float Surface = -2; // procedural_adapter::surfaceValue (#343)
};
class LIBERAGPURUNTIME_API FLiberaProceduralGpu final
{
public:
    FLiberaProceduralGpu();
    ~FLiberaProceduralGpu();
    bool Initialize(uint32 resolution, uint32 operationCount, uint32 outputRegister,
        TConstArrayView<UTexture*> textures, FString& error);
    bool Update(const LiberaProceduralPixelOperation* operations, uint32 count, double time);
    UTexture* GetTexture() const;
private:
    struct FState;
    TSharedPtr<FState, ESPMode::ThreadSafe> State;
    TStrongObjectPtr<UTextureRenderTarget2D> Output;
};
