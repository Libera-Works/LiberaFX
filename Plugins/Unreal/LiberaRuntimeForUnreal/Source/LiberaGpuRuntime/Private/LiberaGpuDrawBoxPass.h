#pragma once
#include "Gpu/LiberaGpuDrawBoxes.h"
#include "RenderGraphFwd.h"

struct FLiberaGpuRenderView;
struct FLiberaGpuTopology;

// #413, render thread: measures what a draw drew, when its place asks for it and no download of it is on its way.
// draw: tells the draws of one renderer in several effects and instances apart; compared only.

// instances: count of them, 4 float4 each, relative to hostOrigin.
void AddLiberaGpuDrawBoxPass(FRDGBuilder& graph, const FLiberaGpuDrawBoxPlace& place, const void* draw, FRDGBufferRef instances,
    int32 count, const FVector& hostOrigin);
// points: the ones that the ribbon draws in this view, in effect world.
void AddLiberaGpuStripBoxPass(FRDGBuilder& graph, const FLiberaGpuTopology& topology, FRDGBufferRef points,
    const FLiberaGpuRenderView& render);
