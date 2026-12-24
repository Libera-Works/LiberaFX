#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"
#include "liberafx/engine/Renderer/LbDrawnBox.h"

class FRDGBuffer;
class FRDGBuilder;

/// What an editor's preview measures of GPU draws (#413, docs/design/bounds.md, "What the preview measures"): the box of the
/// sprites, models and strips that were drawn, in the space of their Bounds. Only an effect whose preview gave it a log
/// (ULiberaSpawnableComponent::DrawBoxes) has one: in a game nothing is dispatched or read back.
struct FLiberaGpuDrawBoxKey
{
    /// The GPU Particle's node id, and in it the flow id of a sprite or model, or the node id of a Ribbon Renderer.
    FString Node, Renderer;
    /// The Bounds are a Camera box, so the box is given around the camera.
    bool bCamera = false;

    bool operator==(const FLiberaGpuDrawBoxKey& other) const
    {
        return bCamera == other.bCamera && Node == other.Node && Renderer == other.Renderer;
    }
    friend uint32 GetTypeHash(const FLiberaGpuDrawBoxKey& key)
    {
        return HashCombine(HashCombine(GetTypeHash(key.Node), GetTypeHash(key.Renderer)), key.bCamera ? 1u : 0u);
    }
};

/// Everything the effect drew over all plays, copies and Spawnable instances of one program. The preview keeps it, and it keeps
/// its downloads, so what a short effect drew last still counts when it is over.
struct FLiberaGpuDrawBoxLog : TSharedFromThis<FLiberaGpuDrawBoxLog, ESPMode::ThreadSafe>
{
    struct FBox
    {
        FLiberaGpuDrawBoxKey Key;
        liberafx::host::DrawnBoxSeen Seen;
    };

    LIBERAGPURUNTIME_API FLiberaGpuDrawBoxLog();
    LIBERAGPURUNTIME_API ~FLiberaGpuDrawBoxLog();
    FLiberaGpuDrawBoxLog(const FLiberaGpuDrawBoxLog&) = delete;
    auto operator=(const FLiberaGpuDrawBoxLog&) -> FLiberaGpuDrawBoxLog& = delete;

    /// Game thread: what is known now, by node and renderer; also asks the render thread for the finished downloads.
    LIBERAGPURUNTIME_API TArray<FBox> Read();

    /// Render thread: takes the finished downloads.
    void Poll();
    /// Render thread: whether a download of this draw is on its way. A frame that finds one is left out, never waited for.
    bool IsPending(const void* draw, const FString& renderer) const;
    /// Render thread: words, written by a kernel of this graph, come back a few frames later.
    void Download(FRDGBuilder& graph, FRDGBuffer* words, const void* draw, const FLiberaGpuDrawBoxKey& key, const FVector& eye);

private:
    struct FDownload;
    TArray<TUniquePtr<FDownload>> Downloads; // render thread
    FCriticalSection Lock;
    TMap<FLiberaGpuDrawBoxKey, liberafx::host::DrawnBoxSeen> Seen;
};

/// Where the game thread placed one draw this frame, for the render thread.
struct FLiberaGpuDrawBoxPlace
{
    TSharedPtr<FLiberaGpuDrawBoxLog, ESPMode::ThreadSafe> Log;
    FLiberaGpuDrawBoxKey Key;
    FMatrix WorldToBox = FMatrix::Identity;
    FVector Eye = FVector::ZeroVector; // the camera, in the box's space
    FVector MeshCentre = FVector::ZeroVector, MeshExtent = FVector::ZeroVector;
};
