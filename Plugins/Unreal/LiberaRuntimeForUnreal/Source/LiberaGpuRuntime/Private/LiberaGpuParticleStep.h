// #574: one step of GPU particle systems, from Core's list (liberafx/engine/Gpu/LbGpuWork.h). LiberaGpuParticleDispatch.cpp: one system.
// LiberaGpuBatchDispatch.cpp: the systems of one pool.
#pragma once
#include "LiberaGpuWork.h"

struct FLiberaGpuFrame;

// The external buffers and textures of a step's list, and where each of them is among them.
struct FLiberaGpuStepInputs
{
    liberafx::gpu_work::ParticleStepBuffers Buffers;
    TArray<FLiberaGpuWorkInput, TInlineAllocator<16>> Values;

    void Add(uint32& index, const FLiberaGpuWorkInput& input) { index = uint32(Values.Add(input)); }
};

// The values of a frame. fieldMappings: FLiberaGpuState::PrepareSimulationInputs; they stay where they are until the list is made.
liberafx::gpu_work::ParticleStepInput LiberaGpuParticleStep(const FLiberaGpuFrame& frame, uint32 capacity, const FVector4f* fieldMappings);

// Records a step's list and counts its passes, uploads and groups. The buffers: as AddLiberaGpuWork.
TArrayView<FRDGBufferRef> AddLiberaGpuParticleWork(FRDGBuilder& graph, const liberafx::gpu_work::List& list, const FLiberaGpuStepInputs& inputs,
    const TCHAR* profile);

void LiberaGpuCountDispatch(uint64 graphs, uint64 passes, uint64 uploads);
void LiberaGpuCountSimulationGroups(uint64 groups);
