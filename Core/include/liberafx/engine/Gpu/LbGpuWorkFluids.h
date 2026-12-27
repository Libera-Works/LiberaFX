#pragma once

// The work of a fluid as a list (docs/design/fluid-lists.md, #574): the first start, the substeps, spray, the grids for its readers and the volume
// textures. The engine keeps the buffers and a Fluid3DWork, uploads what the readers' Fields say, and records the list.

#include "liberafx/engine/Fields/LbFluid3DEvents.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"

#include <array>
#include <cstdint>

namespace liberafx::gpu_work {

inline constexpr std::uint32_t kLbFluid3DFields = static_cast<std::uint32_t>(gpu::kLbFluid3DFieldCount);

// The memory of a fluid between frames. The engine keeps it and does not look inside; a new one is a fluid that has not started.
struct Fluid3DWork {
    std::uint32_t started = 0;
    std::uint32_t steppedFrames = 0; // frames that threw spray: the random numbers of the next one
    std::uint32_t sprayed = 0;       // the records hold points
    double time = 0;                 // of the simulation, seconds
    double discarded = 0;            // time that was longer than the steps of a frame may take, in all
};

// One Point Set that takes the spray of the water. records: external, gpu::fluid3DEventPoints records of a particle.
struct Fluid3DSpray {
    gpu::Fluid3DEvents events;
    std::uint32_t records = 0;
};

// Buffers and textures are external, by index; kLbUnbound: not wanted.
struct Fluid3DStep {
    std::uint32_t structSize = sizeof(Fluid3DStep);
    double delta = 0;
    float domainToEffect[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // row-major, for column vectors
    std::uint32_t fields[kLbFluid3DFields] = {};  // by gpu::Fluid3DField
    std::uint32_t nodes = 0;                      // gpu::makeFluid3DNodes
    std::uint32_t worldFields = kLbUnbound, worldFieldWords = 0; // of the Fields that push it, with the grids behind them
    std::uint32_t seed = 0;                       // of the instance
    std::uint32_t sprayCount = 0;
    const Fluid3DSpray* sprays = nullptr;
    std::uint32_t cells = kLbUnbound, cellSlots = 0; // the table of dense cells for World Fields (GpuFieldReduce), which is read back
    float cellSize = 1;                           // metres
    std::uint32_t cellsTag = 0;
    std::uint32_t cpuGrid = 0, cpuGridTag = 0;    // 1: the coarse grid for the CPU, which is read back
    std::uint32_t gpuGrid = 0;                    // 1: the coarse grid for the GPU; Divergence holds it after the list
    std::uint32_t volumeFields = kLbUnbound, volumeHeat = kLbUnbound; // both or none: textures of the size of the grid, rgba16f
};

struct Fluid3DStepResult {
    std::uint32_t valid = 0;    // 0: the settings, the delta or the matrix are not usable. Nothing was added, and the fluid is as it was
    std::uint32_t recorded = 0; // 1: the fluid wrote its fields, and what was asked for is made
    std::uint32_t substeps = 0;
};

// Adds the work of one frame. A delta of 0 starts a fluid that has not started, and else only clears the spray of the frame before.
LIBERA_RUNTIME_CORE_API auto addFluid3DStep(Builder& builder, Fluid3DWork& work, const gpu::Fluid3DSettings& settings, const Fluid3DStep& input)
    -> Fluid3DStepResult;

// The fluid stops: the next step starts it anew. Adds what clears its spray; input: only fields, sprays and sprayCount are read.
LIBERA_RUNTIME_CORE_API void addFluid3DStop(Builder& builder, Fluid3DWork& work, const gpu::Fluid3DSettings& settings, const Fluid3DStep& input);

} // namespace liberafx::gpu_work
