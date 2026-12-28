#pragma once

// #150 the fake lights of the Light Renderer (docs/design/light-renderer.md sections 7.2, 7.4 and 7.6): every view adds up the lights that
// it sees in a target of 1/n of its picture and puts the sum onto the picture once (Core/Shared/Shaders/FakeLight). A view
// that sees no light gets no pass.

#include "CoreMinimal.h"
#include "PrimitiveComponentId.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "Render/LiberaReturnedLists.h"
#include "Templates/RefCounting.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <vector>

class FRDGBuffer;
class FRDGBuilder;
class FRDGPooledBuffer;
class FSceneInterface;

namespace LiberaFakeLights
{
/** The Render Graph output rows of a GPU Light Renderer: particles that give no light have zero rows. */
struct FRows
{
    FRDGBuffer* Outputs = nullptr; // floats
    uint32 Count = 0, Stride = 0;  // particles, floats a particle
    FUintVector4 Slots;            // position, color, brightness, radius
    FMatrix ToWorld;               // the rows' space to Unreal's world
};
/** The camera and the time that the rows are made for. */
struct FRowView
{
    FMatrix CameraInverseView = FMatrix::Identity;
    FVector CameraOrigin = FVector::ZeroVector;
    FVector4d CameraProjection = FVector4d(0, 0, 0, 0);
    float Time = 0;
};
/** Who makes the rows; one for the life of the lights. */
class FRowSource
{
public:
    virtual ~FRowSource() = default;
    /** Render thread, inside the frame's graph; false: there are none. kept: empty for the first view after a ShowRows, which makes the
        rows; the other views take them from it. */
    virtual bool Rows(FRDGBuilder& graph, const FRowView& view, TRefCountPtr<FRDGPooledBuffer>& kept, FRows& out) = 0;
};
using FRowSourceRef = TSharedPtr<FRowSource, ESPMode::ThreadSafe>;

/** The lights of one card in one scope instance. Game thread; the render thread gets a copy of every list shown. */
class LIBERAGPURUNTIME_API FSet
{
public:
    FSet(FSceneInterface* scene, double unitsPerMetre);
    ~FSet();
    FSet(const FSet&) = delete;
    FSet& operator=(const FSet&) = delete;

    /** The views that hide one of the tokens do not see the lights (LiberaRenderViewTokens.h). An empty list: no lights. */
    void Show(const std::vector<liberafx::draw::Light>& lights, FPrimitiveComponentId view, FPrimitiveComponentId lod);
    /** The lights of GPU particles, instead of a list: they stay on the GPU. Only views that see box (Unreal's world, holds what the
        lights reach) ask for them. An empty source: no lights. */
    void ShowRows(const FRowSourceRef& source, const FRowView& camera, const FBox& box, FPrimitiveComponentId view, FPrimitiveComponentId lod);
    /** No lights, of either kind. */
    void Hide();
    int32 Num() const { return Count; }

private:
    using FLists = TLiberaReturnedLists<std::vector<liberafx::draw::Light>>;
    uint64 Key;
    int32 Count = 0;
    TSharedRef<FLists, ESPMode::ThreadSafe> Lists = MakeShared<FLists, ESPMode::ThreadSafe>();
};

/** Whether fake lights can be drawn there. Not with OpenGL: the balls read the lights in the vertex shader. */
LIBERAGPURUNTIME_API bool Supported(EShaderPlatform platform);
/** Why a world cannot draw them now (also MSAA, which a game may change), for liberafx::draw::LightCardInput::noFake; null: it can. */
LIBERAGPURUNTIME_API const char* Unsupported(EShaderPlatform platform, ERHIFeatureLevel::Type level);
/** The size of the sum: 0 = automatic, else 1, 0.5, 0.33 or 0.25 of the picture. A wrong value changes nothing. Game thread. */
LIBERAGPURUNTIME_API void SetResolution(double value);
LIBERAGPURUNTIME_API double Resolution();
/** What the view with this key (FSceneView::GetViewKey) drew last; 0 = it sees no light. */
LIBERAGPURUNTIME_API double UsedResolution(uint32 viewKey);
/** The same of the view of a local player (FSceneView::PlayerIndex, its controller id) in one scene. */
LIBERAGPURUNTIME_API double UsedResolution(const FSceneInterface* scene, int32 player);
/** Verification: how many passes all views have drawn since the start. After FlushRenderingCommands. */
LIBERAGPURUNTIME_API int64 DrawnPasses();
}
