#pragma once

// What ULiberaEffectComponent has in its properties and gives to its callers.
#include "CoreMinimal.h"
#include "LiberaName.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/ObjectKey.h"
#include "LiberaEffectTypes.generated.h"

class UMaterialInterface;
class UStaticMesh;

// #290 (docs/design/game-api.md §11): what the game gave an Input Property of an effect component. The component has the list,
// and its playback reads it.
struct FLiberaGameValue
{
    FLiberaName Name;
    TArray<double> Values;
    TOptional<ELiberaSpatialValueKind> Kind; // in Unreal's world: converted when it is given to a play
    FObjectKey ToldOf;                       // the package that cannot take it, once the log says so
};

USTRUCT(BlueprintType)
struct FLiberaSpawnableAssetBinding
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    FString Identity;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    TObjectPtr<UObject> Asset;
};

// #103 Engine Mesh Point Sets: a Static Mesh's vertices and triangles, read in the editor and
// saved with the component so cooked builds need no CPU access to the mesh. Mesh space; 18
// floats a vertex (position, normal, tangent + sign, UV0, UV1, color).
USTRUCT()
struct FLiberaPointSetMeshBake
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, Category = "Libera Runtime")
    FString Identity;

    UPROPERTY()
    TArray<float> Vertices;

    UPROPERTY()
    TArray<uint32> Indices;

    // Skeletal meshes (#103 phase 5): four reference-skeleton bone indices and weights per vertex.
    UPROPERTY()
    TArray<uint16> Bones;

    UPROPERTY()
    TArray<float> Weights;

    UPROPERTY()
    int32 BoneCount = 0;

    // Reference-skeleton bone names, in bone order (bone groups in Point Set Weight).
    UPROPERTY()
    TArray<FString> BoneNames;

    // Morph targets (in the mesh's order, at most 256): 6 floats a vertex a morph (position delta, normal delta).
    UPROPERTY()
    TArray<float> Morphs;

    UPROPERTY()
    int32 MorphCount = 0;

    // Sections (#101): the first triangle of each mesh section, and its material slot name (Point Set Weight Sections).
    UPROPERTY()
    TArray<uint32> SectionFirst;

    UPROPERTY()
    TArray<FString> SectionNames;
};

// #102 Point Texture (docs/design/morph-colors.md): a texture's pixels as Point Attributes read them, read in the
// editor from the texture's source and saved with the component, so cooked builds need no source data.
// RGBA8, rows top first (UV v = 0 at the top), at most 2048 a side.
USTRUCT()
struct FLiberaPointSetTextureBake
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, Category = "Libera Runtime")
    FString Identity;

    UPROPERTY()
    int32 Width = 0;

    UPROPERTY()
    int32 Height = 0;

    UPROPERTY()
    bool bSRGB = true;

    UPROPERTY()
    TArray<uint8> Pixels;
};

// #105 Engine Spline Point Sets: the Spline Components that fill a slot the effect names, in order
// (spline 0, 1, …). A slot with no entry uses the Spline Components of the owning actor, in order.
USTRUCT(BlueprintType)
struct FLiberaPointSetSplineSlot
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    FString Slot = TEXT("Spline");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    TArray<TObjectPtr<class USplineComponent>> Splines;
};

// #165 bones and sockets: the points that fill an External Points slot of the effect (docs/design/bones.md).
USTRUCT(BlueprintType)
struct FLiberaBoneSlot
{
    GENERATED_BODY()

    /** The slot that External Points names in the effect. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    FString Slot = TEXT("Bones");

    /** Names of bones and sockets with commas, for example "hand_l, hand_r". Point 0 is the first one. "finger_*" takes
        every name that fits, sorted by name. ";" starts a new group: a line joins the points of one group. Empty: the list
        that the effect brings for the slot. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    FString Bones;

    /** The mesh whose bones these are. Empty: the one this effect is attached to, else the only one of the owner. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime")
    TObjectPtr<class USkinnedMeshComponent> Skeleton;
};

/** One ordinary Draw as the native renderer submits it (for inspection and tests). */
struct FLiberaNativeDrawInfo
{
    /** The CPU Particle or Direct Draw that is drawn. Several renderers of one system share it: a search by id finds the first. */
    FGuid DrawId;
    FGuid ContainerId;
    int64 InstanceId = 0;
    UStaticMesh* Mesh = nullptr;
    /** The Draw's material instances, by slot. */
    TArray<UMaterialInterface*> Materials;
    /** Host space, relative to the owner's root component. */
    FTransform LocalTransform;
    FTransform WorldTransform;
    /** Translucent layer order (Sprite Composition draw order). */
    int32 TranslucentSortPriority = 0;
    /** Drawn as one instance of a shared opaque batch rather than by its own primitive. */
    bool bBatched = false;
    /** The renderer has created the primitive's scene proxy. */
    bool bHasSceneProxy = false;
    /** #285 stage 2, a CPU Model Renderer: how it draws: instanced-gpu (the GPU chain writes the instances) or
        instanced-cpu (no GPU form). Empty for other draws. */
    FString Route;
};

/** One native scene primitive's draw order and bounds as the scene got them (#130, #133; inspection and tests). */
struct FLiberaNativePrimitiveSortInfo
{
    /** cpuSprite, cpuModel, cpuMetaball, directDraw, ribbon, gpuSprite, gpuModel, gpuMetaball or proceduralModel. */
    FString Kind;
    FGuid RendererId;
    /** The bounds the scene sorts and culls with (centred on the anchor for a sorted Framebuffer draw). */
    FBoxSphereBounds SceneBounds;
    /** The bounds of the drawn geometry as measured (GPU draws: the whole world). */
    FBoxSphereBounds MeasuredBounds;
    int32 SortPriority = 0;
    float SortDistanceOffset = 0;
    bool bHasProxy = false;
    /** An instanced draw's custom data floats per instance (#300: up to its last material parameter); 0 for others. */
    int32 CustomDataFloats = 0;
    /** #135: drawn, unseen (built within the grace frames) or "skipped (not visible)" in the last frame. */
    FString Visibility;
    /** #135: frames the renderer card's render data was built / skipped because the engine did not draw it. */
    int64 BuiltFrames = 0;
    int64 SkippedFrames = 0;
};
