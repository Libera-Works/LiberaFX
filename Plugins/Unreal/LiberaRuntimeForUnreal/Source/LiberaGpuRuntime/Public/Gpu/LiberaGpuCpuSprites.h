// #151 fix 2b (docs/design/cpu-particle-speed.md, "Fix 2b"): a CPU Sprite Renderer drawn through the GPU sprite path.
// The game thread packs the live CPU particles (liberafx/engine/Renderer/LbCpuSpriteGpu.h) and this writer uploads them, then runs the
// GPU Sprite Renderer's chain on them in the GPU Scene update: the draw's compiled Render Graph (LiberaGpuRenderGraph),
// the particle sort, LiberaGpuSpriteInstances (with its CPU flag: CPU instance random, part-major order) and the scene
// writer, into a compute-written instanced primitive. Only the precision changes (float); the CPU semantics stay.
#pragma once

#include "CoreMinimal.h"
#include "Gpu/LiberaGpuEffect.h"
#include "Gpu/LiberaGpuModelShare.h"
#include "Render/LiberaRenderTargetPass.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbDrawnPlaces.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"

class FSceneInterface;
struct FPrimitiveSceneDesc;
struct FLiberaGpuCpuSpriteResources;
struct FLiberaGpuCpuSpriteBounds;

// One frame of a CPU sprite draw, packed on the game thread and read on the render thread.
struct FLiberaGpuCpuSpriteFrame
{
    TArray<uint32> Particles; // liberafx::gpu::gpuParticleWords(ParticleLayout) per particle
    uint32 ParticleLayout = 0; // the draw's CpuSpriteGpuProgram::particleLayout (#394)
    int32 Count = 0;
    // Render View and draw context in effect space (row-major, column vectors: M[row][3] is the translation), as the
    // CPU evaluator's setView / setContext take them; EffectToHost is the coordinate basis, HostOrigin the instance origin.
    FMatrix44f View = FMatrix44f::Identity;
    FMatrix44f Draw = FMatrix44f::Identity;
    FMatrix44f EffectToHost = FMatrix44f::Identity;
    FVector HostOrigin = FVector::ZeroVector;
    FVector4f Projection = FVector4f(0, UE_HALF_PI, 1, 0.1f);
    float SizeScale = 1; // the draw's Draw scale
    uint32 QualityTier = 0;
    FVector2f Finish = FVector2f::ZeroVector; // #290 FinishTime (seconds + 1 while finishing, else 0) and FinishProgress
    float Time = 0; // #368: the seconds its scope has run, set only for a graph that reads a clock
    std::array<float, liberafx::ScopeClock::kLbShared> Clock{}; // #562: ScopeClock::shared
    // Procedural materials: write each instance's particle index as channel 20 (the primitive needs 24 custom floats).
    bool bParticleIndex = false;
    // Auto bounds from the CPU positions (cpu-particle-speed.md, "Bounds"): this frame's position box in host space
    // relative to HostOrigin; when valid, the written instances are downloaded (asynchronously, at most two in
    // flight) to measure how far the sprites, each the mesh box MeshCentre +- MeshExtent, reach past it.
    liberafx::CpuSpriteGpuBox Positions;
    FVector MeshCentre = FVector::ZeroVector;
    FVector MeshExtent = FVector(0.5, 0.5, 0);
    // #265 draw batching (docs/design/draw-batching.md): a batch frame holds several effects' draws of one program.
    // Empty for one draw. Else Segments holds kLbSegmentVectors float4 per member (LiberaGpuCpuSpriteSegment) and
    // SegmentOf each particle's member; View, Draw, QualityTier and SizeScale above are the first member's,
    // HostOrigin is the batch origin (the first member's) and Positions the members' boxes relative to it.
    static constexpr int32 kLbSegmentVectors = 12;
    TArray<FVector4f> Segments;
    TArray<uint32> SegmentOf;
    // A batch frame may leave Particles, Custom and SegmentOf empty and name its members' frames here instead: the
    // render thread then gathers them straight into the upload (no copy on the game thread). Count is their sum.
    TArray<TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>> Parts;
    // #573, opaque and masked models: which particle each of Particles is (empty: no velocity). PlaceSalt: another one for each draw, so
    // that the particles of two draws are never taken for each other. PlaceRows: the slots, those of all Parts for a batch.
    TArray<liberafx::CpuParticlePlace> Places;
    uint32 PlaceSalt = 0;
    int32 PlaceRows = 0;
    // A batch frame: where the slots of each of Parts begin in the table of the frame before (INDEX_NONE: not in it) and in this one's.
    TArray<FIntPoint> PartPlaces;
    // Whether Particles (or Parts) hold Count particles.
    bool HasParticles() const;
};

// #265: appends member's segment of a batch whose origin is batchOrigin (host world): its view and draw rows, its origin
// offset in effect space (EffectToHost is the batch's shared coordinate basis) with its Draw scale, its LOD Fade and
// quality tier. False when the basis cannot be inverted.
LIBERAGPURUNTIME_API bool LiberaGpuCpuSpriteSegment(const FLiberaGpuCpuSpriteFrame& member, const FVector& batchOrigin,
    TArray<FVector4f>& segments);

// #285 tests: how many times a slot pass ran a CPU sprite's chain for a Render Texture target (render thread count).
LIBERAGPURUNTIME_API uint64 LiberaGpuCpuSpriteTargetDispatches();
// #300 tests: how many times gpu-instance-parameters ran, for any renderer (render thread count).
LIBERAGPURUNTIME_API uint64 LiberaGpuInstanceParameterDispatches();

class LIBERAGPURUNTIME_API FLiberaGpuCpuSprites
{
public:
    FLiberaGpuCpuSprites();
    ~FLiberaGpuCpuSprites();
    // The draw's gpuRenderGraph as a GPU sprite flow step (with its sort and sprite timeline). False when the draw
    // has none.
    bool Configure(const liberafx::draw::Draw& draw);
    int32 Parts() const;
    // Instances the primitive needs for count particles.
    int32 InstanceCount(int32 count) const { return count * Parts(); }
    // Queues the chain for this frame; the primitive (CreateForCompute, 20 extra floats) must hold capacity instances
    // (at least InstanceCount(frame.Count)); the rest are hidden. share (models): which of them it shows.
    bool Write(FSceneInterface* scene, FPrimitiveSceneDesc* primitive, int32 capacity,
        TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> frame, const FLiberaGpuModelShare& share = {});
    // #285 stage 1: the chain for a Render Texture target: the slot pass runs it on frame in each view that draws the
    // slot and draws the instances it writes (rows relative to frame.HostOrigin, channels 4-19). Empty without a step.
    FLiberaRenderTargetGpuSource RenderTargetSource(TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> frame) const;
    // Whether the chain sorts its particles (the renderer's Sort Mode): sorted instances do not draw in particle order.
    bool Sorted() const { return Step.IsValid() && Step->SortMode != 0; }
    // The parity test (#151): runs the chain on frame now and reads back InstanceCount(frame.Count) instances, 16
    // floats each (three host rows relative to HostOrigin, colour), their channels 4-19 (16 floats each) and the
    // particle index each draws (channel 20). parameters (#300): the instances' material parameter blocks.
    bool ReadInstances(const FLiberaGpuCpuSpriteFrame& frame, TArray<float>& instances, TArray<float>& channels,
        TArray<uint32>& slots, TArray<float>* parameters = nullptr);
    // How far the drawn sprites reach past the CPU position box (liberafx::CpuSpriteGpuReachTracker::margin, host
    // units): measured from the downloads, else estimate (liberafx::cpuSpriteGpuSizeReach; negative when there is
    // none); false without either.
    bool ReachMargin(double estimate, double& margin) const;
    // #265: a hash of all that the chain does (Render Graph packet, sort, sprite timeline, parameters): draws with the same
    // one can share one batch. Made when it is configured; 0 before.
    uint64 ChainHash() const { return Chain; }

private:
    uint64 Chain = 0;
    TSharedPtr<const FLiberaGpuFlowStep, ESPMode::ThreadSafe> Step;
    TSharedPtr<FLiberaGpuCpuSpriteResources, ESPMode::ThreadSafe> Resources;
    TSharedPtr<FLiberaGpuCpuSpriteBounds, ESPMode::ThreadSafe> Bounds;
};
