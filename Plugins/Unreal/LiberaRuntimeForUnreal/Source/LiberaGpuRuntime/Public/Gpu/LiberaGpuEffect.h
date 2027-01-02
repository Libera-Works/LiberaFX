#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture2D.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include "UObject/StrongObjectPtr.h"

#include <memory>

// One step of a program as the draws take it, made from Core's renderer when the program is read. CPU sprites make their own.
struct FLiberaGpuFlowStep
{
    bool bSpriteAnimation = false;
    int32 SpritePartCount = 0;
    TArray<float> SpriteValues;
    // Crossfade between flipbook frames (the blend channel follows the fractional frame).
    bool bFrameBlend = false;
    // #168 Sprite / Model: the per-particle draw order (0 none, 1 view depth, 2 distance, 3 oldest, 4 youngest first).
    int32 SortMode = 0;
    // #226 the method (0 exact, 1 cells, 2 buckets) and its resolution; Cells / Buckets cut the renderer's Fixed bounds
    // box (effect space; bSortBox false = no box, sorted exactly).
    int32 SortMethod = 0;
    int32 SortResolution = 0;
    bool bSortBox = false;
    FVector SortBoxCenter = FVector::ZeroVector;
    FVector SortBoxExtent = FVector::ZeroVector;
    FString Kind;
    int32 Index = INDEX_NONE;
    FString Id;
    float SizeScale = 1;

    // Compiled Render Graph of a RenderSprite step: Render-stage register packet and the
    // float offsets of its Sprite contract outputs in the per-particle output row.
    TArray<uint8> RenderPacket;
    int32 RenderStride = 0;

    // #225, #394: which rows the particles have (LbGpuLayout.generated.h): the program's layout word, or
    // liberafx::gpu::gpuUploadLayout for uploaded CPU particles. 
    uint32 ParticleLayout = liberafx::gpu::kLbGpuFullParticleLayout;
    int32 RenderPositionSlot = 0;
    int32 RenderRightSlot = 0;
    int32 RenderUpSlot = 0;
    int32 RenderSizeSlot = 0;
    int32 RenderColorSlot = 0;

    // A GPU Model Renderer step ("builtin:model"): no texture and no raster pass of its own; the
    // engine model draws through engine instancing. Its Render Graph declares position, xAxis
    // (RenderRightSlot), yAxis (RenderUpSlot), zAxis, scale and color.
    bool bModel = false;
    int32 RenderZAxisSlot = 0;
    int32 RenderScaleSlot = 0;

    // #300 Sprite / Model: the material parameters every instance holds (liberafx::draw::MaterialParameters): four custom
    // data channels per block from ParameterFirstChannel, read from the output row at the block's offset, or (offset
    // negative) the block's four values. No blocks: no parameters.
    int32 ParameterFirstChannel = 0;
    TArray<int32> ParameterOffsets;
    TArray<float> ParameterValues;

    // #351: the block with the place in a Vertex Animation (its offset is one number of the output row); -1: none.
    int32 ParameterAnimationBlock = INDEX_NONE;

    // A GPU Metaball Renderer step ("builtin:metaball"): extracts a fused Marching Cubes mesh
    // from position, radius (RenderRightSlot), weight (RenderUpSlot) and color (RenderColorSlot).
    bool bMetaball = false;
    int32 RenderShapeSlot = 0; // #489: where the floats of a shape start in a row; 0: all are balls
    float MetaballIsoLevel = 0.5f;
    float MetaballVoxelSize = 0.1f;
    int32 MetaballMaxGridResolution = 48;

    // #175 a GPU Decal Renderer step ("builtin:decal"): its Render Graph rows (position, xAxis (RenderRightSlot), yAxis
    // (RenderUpSlot), zAxis, size (RenderScaleSlot) and color) are read back and placed as engine decals.
    bool bDecal = false;

    // #150 a GPU Light Renderer step ("builtin:light"): its rows are position, color (RenderRightSlot), brightness (RenderUpSlot)
    // and radius (RenderZAxisSlot).
    bool bLight = false;

    // Its rows become objects of the scene: they are read back, and no instances are drawn.
    bool MakesObjects() const { return bDecal || bLight; }
};

// A Core node id (compiler big-endian GUID bytes) as an FGuid.
LIBERAGPURUNTIME_API FGuid LiberaGpuGuid(const liberafx::gpu_payload::Id& id);

// A GPU particle program of a package with what its draws take from it. Core reads and checks the program
// (liberafx/engine/Gpu/LbGpuPayload.h), and everything that runs it reads Core's Program in place. Keeps the textures alive.
class LIBERAGPURUNTIME_API FLiberaGpuEffect
{
public:
    using FProgram = std::shared_ptr<const liberafx::gpu_payload::Program>;

    // A texture's package identity to its UTexture2D; null when it is missing or not a Texture2D. builtin:white and
    // builtin:sceneDepth never reach it.
    using FTextureResolver = TFunctionRef<UTexture2D*(const FString& identity)>;
    // Null with the reason in error unless the program and all its textures are there.
    static TSharedPtr<const FLiberaGpuEffect> Create(FProgram program, FTextureResolver resolve, FString& error);
    ~FLiberaGpuEffect();

    int32 GetCapacity() const { return int32(Program->capacity); }
    const FProgram& GetProgram() const { return Program; } // never null
    const TArray<FLiberaGpuFlowStep>& GetFlow() const { return Flow; }
    // By the index of Program::resources; null for a builtin or a generated one.
    const TArray<TStrongObjectPtr<UTexture2D>>& GetTextures() const { return Textures; }

private:
    FLiberaGpuEffect();

    FProgram Program;
    TArray<FLiberaGpuFlowStep> Flow;
    TArray<TStrongObjectPtr<UTexture2D>> Textures;
};
