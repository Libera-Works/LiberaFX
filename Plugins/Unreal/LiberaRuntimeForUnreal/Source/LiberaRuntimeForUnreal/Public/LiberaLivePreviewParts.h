#pragma once

#include "LiberaEditorConnection.h"
#include "LiberaLiveGameEndpointComponent.h"
#include "liberafx/engine/Live/LbSpawnableDebugJob.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <vector>

class UStaticMesh;

/// The live game of an endpoint component: the editor starts effects in a running game.
struct ILiberaLiveGame
{
    virtual ~ILiberaLiveGame() = default; // ends the effects it plays
    /// Answers what the editor asked since the last frame, and writes the component's LastError.
    virtual void Pump() = 0;
    virtual FLiberaLiveGameSession* GetSession() = 0;
};

/// The texts and models of an effect's debug draws, which only a package for the editor's preview has.
struct ILiberaDebugDraw
{
    using FReadValue = TFunction<ELiberaRuntimeResult(FGuid, FVector4&, int32&)>;
    using FResolveModel = TFunction<UStaticMesh*(const FString&)>;
    virtual ~ILiberaDebugDraw() = default;
    /// Takes the DebugText and DebugModel draws of Core's descriptions (describeRender with includePreview).
    virtual bool Configure(const std::vector<liberafx::draw::Draw>& draws, AActor& actor, FReadValue read, FResolveModel resolve,
        int64 sequence, FString& error) = 0;
    /// Another sequence than Configure's takes the draws away. origin and basis: the effect's, in effect coordinates.
    virtual bool Update(int64 sequence, const FVector& origin, const liberafx::CoordinateBasis& basis, FString& error) = 0;
    virtual int32 Count() const = 0;
};

/// Core's request under a name that the component's header can declare.
struct FLiberaDebugRequest
{
    liberafx::host::SpawnableDebugJob::Request Job;
};

/// The editor's step debugger while it holds an effect: the effect's work runs on a worker then, which the editor can halt.
struct ILiberaStepDebugger
{
    using FRequest = liberafx::host::SpawnableDebugJob::Request;
    virtual ~ILiberaStepDebugger() = default; // disconnects, waits for the worker and gives the host back
    virtual liberafx::Result Submit(const FRequest& request) = 0;
    /// True while the worker has the host: nobody else may touch it.
    virtual bool IsPending() const = 0;
    /// True once when the work is done, with its result.
    virtual bool Poll(liberafx::Result& result) = 0;

    FRequest Last;             // that Submit took
    int32 Attempts = 0;        // of a step whose queue was full
    bool bSkipSignals = false; // #440: resumed while the worker had the host
};

/// The border to the module LiberaLivePreview. It fills these when it is loaded and empties them when it goes. Shipping builds do not
/// contain it, so there they are null, and what needs one does without. Game thread.
struct FLiberaLivePreviewParts
{
    /// Null when it could not start.
    TSharedPtr<ILiberaEditorConnection, ESPMode::NotThreadSafe> (*MakeEditorConnection)(ULiberaEditorConnectionComponent& owner) = nullptr;
    /// Null when it could not start; the component's LastError says why.
    TSharedPtr<ILiberaLiveGame, ESPMode::NotThreadSafe> (*MakeLiveGame)(ULiberaLiveGameEndpointComponent& owner) = nullptr;
    TUniquePtr<ILiberaDebugDraw> (*MakeDebugDraw)() = nullptr;
    /// Null when it could not start, and result says why. Null as a function too where the debugger does not run (it needs Windows).
    TSharedPtr<ILiberaStepDebugger, ESPMode::NotThreadSafe> (*MakeStepDebugger)(liberafx::SpawnableHost& host,
        const liberafx::SpawnableDebugTarget& target, uint64 identity, const FString& invitation, liberafx::Result& result) = nullptr;
};
LIBERARUNTIMEFORUNREAL_API FLiberaLivePreviewParts& LiberaLivePreviewParts();
