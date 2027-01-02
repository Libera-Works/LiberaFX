// #265 draw batching (docs/design/draw-batching.md): CPU sprites and models (#394) drawn through the GPU sprite chain (#151 fix 2b) by
// effects of one world share one engine primitive per batch key: same chain (Render Graph program, sort, sprite
// timeline), mesh, material (parent and parameter values), coordinate basis, draw order (#130) and Render View. Each
// member keeps its own view and draw rows, origin, Draw scale, quality tier, LOD Fade, bounds, anchor and visibility
// as data (FLiberaGpuCpuSpriteFrame::Segments); delta time and time scale are not part of the key (the simulation ran
// per effect; the render reads no delta). The shared effect world collects the members its completion updates and
// builds every batch once after them (Flush).
#pragma once

#include "CoreMinimal.h"
#include "RHITypes.h"
#include "UObject/StrongObjectPtr.h"
#include "LiberaDrawPlacement.h"
#include "liberafx/LiberaFX.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FLiberaGpuCpuSprites;
class FLiberaNativeInstancedMeshPrimitive;
class FLiberaEffectPlay;
class ULiberaEffectComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UWorld;
struct FLiberaGpuCpuSpriteFrame;
class FSceneView;

// One effect draw in a batch, held by the draw's FBatch (released with it) and read by the world's batches.
struct FLiberaCpuSpriteBatchMember
{
    ~FLiberaCpuSpriteBatchMember();
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ULiberaEffectComponent> Owner;
    TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> Frame;
    TSharedPtr<FLiberaGpuCpuSprites, ESPMode::ThreadSafe> Sprites;
    int32 ExtraFloats = 0; // custom data floats after the colour (#300: more with material parameters)
    bool bVertexOffset = false; // FLiberaNativeInstancedMeshPrimitive's
    TStrongObjectPtr<UStaticMesh> Mesh;
    TStrongObjectPtr<UMaterialInstanceDynamic> Material;
    // #394: a CPU model. ModelMaterials: the Engine Material of each slot of its mesh; with a Procedural Material (bProcedural)
    // Material is drawn on every slot instead.
    bool bModel = false;
    bool bMirrored = false; // #625: the CPU knows that a model of it is
    TArray<TStrongObjectPtr<UMaterialInterface>> ModelMaterials;
    FLiberaDrawPlacement Placement;
    // What Core compares of it (LiberaCpuSpriteBatches::MakeKeys; liberafx/engine/Renderer/LbDrawBatches.h).
    uint64 Chain = 0, View = 0, MaterialValues = 0, Shape = 0;
    // Host world: the draw's true box (measured + placement; IsValid false = unknown, the batch covers the world) and
    // its anchor (the sort point a separate primitive would use).
    FBox Box = FBox(ForceInit);
    // The measured box before the placement (what a separate primitive is given; invalid = unknown).
    FBox Measured = FBox(ForceInit);
    FVector Anchor = FVector::ZeroVector;
    bool bVisible = true;
    uint64 Serial = 0;
    // A Procedural Material: this frame's particle values (LiberaParticleMaterialValues bytes, one per particle) and
    // ExtraCount extra custom floats per particle. The batch concatenates them into one values texture; channel 20
    // (the drawn slot) indexes the batch's particles, so each member reads its own rows.
    // The values are moved from the packed draw, never copied: MaterialBytes (prepared on the game's threads, rows
    // padded) or MaterialRows (packed here); Values() points at the first MaterialCount of either.
    // Shared and not changed while somebody holds it (TLiberaKeptData), so the render thread reads it while the game thread
    // moves on.
    bool bProcedural = false;
    bool bValues = false; // #394: its program reads them; else there is no MaterialData and no values texture
    struct FMaterialData
    {
        TArray<uint8> Bytes; // whole rows of the texture, or empty
        TArray<LiberaParticleMaterialValues> Rows;
        int32 Count = 0;
        FUpdateTextureRegion2D Region{0, 0, 0, 0, 0, 0}; // of a separate draw's upload, which reads it later
        const LiberaParticleMaterialValues* Values() const
        {
            return Bytes.IsEmpty() ? Rows.GetData() : reinterpret_cast<const LiberaParticleMaterialValues*>(Bytes.GetData());
        }
    };
    TSharedPtr<const FMaterialData, ESPMode::ThreadSafe> MaterialData;
    int32 MaterialCount() const { return MaterialData ? MaterialData->Count : 0; }
    const LiberaParticleMaterialValues* Values() const { return MaterialData ? MaterialData->Values() : nullptr; }
    TArray<float> Extras;
    uint32 ExtraCount = 0;
    // #573: where its slots begin in the table of places of the batch primitive that drew it, in its last two frames there.
    struct FPlaces
    {
        uint64 Frame = 0;
        const void* Primitive = nullptr;
        int32 First = 0;
    };
    FPlaces PlacesNow, PlacesBefore;
    // The batch primitive that drew this member at the last flush (null when none), for the #135 skip and the sort
    // info of tests. Game thread.
    FLiberaNativeInstancedMeshPrimitive* DrawnBy = nullptr;
    // Whether the member's box was in a view of the last rendered frame (the #135 skip asks this, not only whether the
    // batch was drawn: a batch is drawn when any member is seen). Game thread.
    bool bOnScreen = true;
};

namespace LiberaCpuSpriteBatches
{
// Whether draws completed now join batches: Libera.Render.BatchDraws is on and the shared effect world is completing
// its components (FCollect). Game thread.
bool Collecting();
struct FCollect
{
    explicit FCollect(UWorld* world);
    ~FCollect();
    UWorld* World;
};
// Sets the member's keys (Owner, Frame, Sprites, Mesh, Material and Placement set).
void MakeKeys(FLiberaCpuSpriteBatchMember& member);
// Registers or refreshes member for the current collection (Serial advances). Game thread.
void Submit(const TSharedRef<FLiberaCpuSpriteBatchMember>& member);
// The instance capacity of a compute-written sprite primitive for needed instances, one rule for a draw's own primitive
// and a batch's: needed + 1/8, in steps of 64 (the engine culls and updates every allocated instance each frame, so
// a power of two would make a 100,000-instance batch carry 31% empty instances). Grown only.
inline int32 Capacity(int32 needed)
{
    const auto value = int64(FMath::Max(needed, 1)) + FMath::Max(needed, 1) / 8;
    return static_cast<int32>(FMath::Min<int64>(MAX_int32, FMath::Max<int64>(64, (value + 63) / 64 * 64)));
}
// Marks the member's batch to rebuild (visibility changed). Game thread.
void Touch(FLiberaCpuSpriteBatchMember& member);
// Builds every batch of world whose members changed: one primitive and one GPU sprite chain per batch. Game thread.
void Flush(UWorld* world);
// One batch frame of members' frames (the first is the batch origin and the sort view): their particles concatenated,
// one segment each (FLiberaGpuCpuSpriteFrame::Segments). Null when a frame does not fit (custom stride, basis).
// #135: notes a view about to render (FSceneView::SetupView, game thread); a member counts as seen when its box is in a
// view of the last rendered frame.
void NoteView(const UWorld* world, const FSceneView& view);
LIBERARUNTIMEFORUNREAL_API TSharedPtr<FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> BuildFrame(TConstArrayView<TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>> members);
// Tests: the batches of world that drew something at the last flush, and their members.
LIBERARUNTIMEFORUNREAL_API void Stats(const UWorld* world, int32& batches, int32& members);
// Tests (#300): the batch primitives made since the start, in every world. Drawing on must not make more.
LIBERARUNTIMEFORUNREAL_API int64 PrimitivesMade();
// The batch primitives owner holds for its world (each batch primitive is held by one member's component): their
// count, allocated instance capacity and submitted bytes, added to the outputs, so submission statistics count every
// primitive once. Game thread.
void AddOwnedStats(const ULiberaEffectComponent* owner, int32& primitives, int32& capacity, uint64& bytes);
}
