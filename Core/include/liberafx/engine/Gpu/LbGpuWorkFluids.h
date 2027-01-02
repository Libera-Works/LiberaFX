#pragma once

// The work of a fluid as a list (docs/design/fluid-lists.md, #574): the first start, the substeps, spray, the grids for its readers and the volume
// textures. The engine keeps the buffers and a Fluid3DWork, uploads what the readers' Fields say, and records the list.

#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluid3DEvents.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"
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
    std::uint32_t filled = 0;        // the Field that fills it was read (docs/design/fluid-fill.md)
    double time = 0;                 // of the simulation, seconds
    double discarded = 0;            // time that was longer than the steps of a frame may take, in all
    double owed = 0;                 // seconds that wait for room on the graphics card (LbFluidBudget.h)
    std::uint64_t ticket = 0;        // its place among those that wait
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
    std::uint32_t cellsMade = 0;                  // 1: cells is UNBOUND, and the list has a table of its own
    std::uint32_t cpuGrid = 0, cpuGridTag = 0;    // 1: the coarse grid for the CPU, which is read back
    std::uint32_t gpuGrid = 0;                    // 1: the coarse grid for the GPU; Divergence holds it after the list
    std::uint32_t volumeFields = kLbUnbound, volumeHeat = kLbUnbound; // both or none: textures of the size of the grid, rgba16f
};

struct Fluid3DStepResult {
    std::uint32_t valid = 0;    // 0: the settings, the delta or the matrix are not usable. Nothing was added, and the fluid is as it was
    std::uint32_t recorded = 0; // 1: the fluid wrote its fields, and what was asked for is made
    std::uint32_t substeps = 0;
};

// Before a step that has a delta: false: a smoke that stands still (Fluid3DSettings::still) has the shape already, so the frame needs no step, no words
// and no light. shape: what the engine keeps with the fluid, 0 for one that has not started. words: those of the Fields of its scope, as they are given
// to the step. domainToEffect: row-major. A Field that is another one in every frame, such as particles, asks for a step in every frame.
LIBERA_RUNTIME_CORE_API auto fluid3DNeedsStep(std::uint64_t& shape, const gpu::Fluid3DSettings& settings, const std::uint32_t* words, std::size_t wordCount,
    const float (&domainToEffect)[16]) noexcept -> bool;

// Adds the work of one frame. A delta of 0 starts a fluid that has not started, and else only clears the spray of the frame before.
LIBERA_RUNTIME_CORE_API auto addFluid3DStep(Builder& builder, Fluid3DWork& work, const gpu::Fluid3DSettings& settings, const Fluid3DStep& input)
    -> Fluid3DStepResult;

// The fluid stops: the next step starts it anew. Adds what clears its spray; input: only fields, sprays and sprayCount are read.
LIBERA_RUNTIME_CORE_API void addFluid3DStop(Builder& builder, Fluid3DWork& work, const gpu::Fluid3DSettings& settings, const Fluid3DStep& input);

// The external textures of the light on a Fluid 3D (docs/design/fluid-3d-light.md).
struct Fluid3DLightTextures {
    std::uint32_t structSize = sizeof(Fluid3DLightTextures);
    std::uint32_t fields = 0, heat = 0;  // the volume textures of the draw
    std::uint32_t embers = kLbUnbound;   // written, then read: needed when the plan has embers
    std::uint32_t grid = 0;              // written
    // One texel for what a kernel declares and does not use: a black volume to read, and one to write that nobody reads. No texture is ever read
    // and written in one dispatch. unwritten may be kLbUnbound for an executor that leaves out what a kernel does not use.
    std::uint32_t unread = 0, unwritten = kLbUnbound;
};

// Adds what fills the light grid: Embers when the plan has them, then Light. The engine asks when Fluid3DLightPlan::version is not the one that the
// grid was made from, or the smoke moved. False: nothing was added, as the plan has no cells or its embers have no texture.
LIBERA_RUNTIME_CORE_API auto addFluid3DLight(Builder& builder, const gpu::Fluid3DLightPlan& plan, const Fluid3DLightTextures& textures) -> bool;

inline constexpr std::uint32_t kLbFluid2DFields = 7; // gpu::Fluid2DField without None

// The memory of a Fluid 2D between frames, as Fluid3DWork. {}: the next step starts it anew.
struct Fluid2DWork {
    std::uint32_t started = 0;
    std::uint32_t served = 0; // a Flow Map: the readers (kLbFluidReadByCpu, kLbFluidReadByGpu) that have its grid
    double time = 0;          // of the simulation, seconds
    double discarded = 0;     // time that was longer than the steps of a frame may take, in all
    double owed = 0;          // seconds that wait for room on the graphics card (LbFluidBudget.h)
    std::uint64_t ticket = 0; // its place among those that wait
    std::uint32_t partly = 0; // a Flow Map: the readers that have a grid of a texture of which some was missing
    std::uint32_t waited = 0; // steps in which it waited for the rest of its texture (fluid2DWaitsForMap)
};

// Buffers and textures are external, by index; kLbUnbound: there is none.
struct Fluid2DStep {
    std::uint32_t structSize = sizeof(Fluid2DStep);
    double delta = 0;
    float domainToEffect[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // row-major, for column vectors
    std::uint32_t fields[kLbFluid2DFields] = {};  // by gpu::Fluid2DField
    std::uint32_t dye = 0, raw = 0, color = 0;    // textures to write: rgba16f premultiplied; rgba32f velocity, density, temperature; rgba16f straight
    std::uint32_t worldFields = kLbUnbound, worldFieldWords = 0; // of the Fields that push it, with the grids behind them
    std::uint32_t sourceMap = kLbUnbound;         // the texture of a Flow Map; without one it is not usable
    std::uint32_t sourceMapWhole = 1;             // 0: some of it comes in later (fluid2DWaitsForMap)
    std::uint32_t sourceMapFromBottom = 0;        // 1: the first row of the texture is the last of the picture
    std::uint32_t cpuGrid = 0, cpuGridTag = 0;    // 1: the coarse grid for the CPU, which is read back
    std::uint32_t gpuGrid = 0;                    // 1: the coarse grid for the GPU; Divergence holds it after the list
};

struct Fluid2DStepResult {
    std::uint32_t valid = 0;     // 0: the settings, the delta or the matrix are not usable. Nothing was added, and the fluid is as it was
    std::uint32_t recorded = 0;  // 1: the fluid wrote its fields and textures, and what was asked for is made
    std::uint32_t substeps = 0;
    std::uint32_t constants = 0; // gpu::Fluid2DUniforms of the last substep, in List::data; for tests
};

// Before a frame takes a read-back or keeps a grid for it. False: a Flow Map stands still, and every reader has its grid; the frame needs no step.
// readers: now; lost: a read-back for the CPU did not arrive.
LIBERA_RUNTIME_CORE_API auto fluid2DNeedsStep(Fluid2DWork& work, const gpu::Fluid2DSettings& settings, std::uint32_t readers, bool lost) noexcept -> bool;

inline constexpr std::uint32_t kLbFlowMapPatience = 120; // steps

// After fluid2DNeedsStep said true, for an engine that brings the large copies of a texture in later. True: the frame makes no step.
// Each reader of a Flow Map gets its grid once, from the whole texture, so that every engine gives the same flow and the same number of read-backs,
// however its texture comes in. An engine that has no room may never bring all of it: after kLbFlowMapPatience steps the readers get, once, the flow of
// what there is, and the right one when the rest has come. whole: now; ask for the texture as long as this is asked.
LIBERA_RUNTIME_CORE_API auto fluid2DWaitsForMap(Fluid2DWork& work, const gpu::Fluid2DSettings& settings, std::uint32_t readers, bool whole) noexcept -> bool;

// Adds the work of one frame. A delta of 0 starts a fluid that has not started: its textures show how it begins. Else it adds nothing.
LIBERA_RUNTIME_CORE_API auto addFluid2DStep(Builder& builder, Fluid2DWork& work, const gpu::Fluid2DSettings& settings, const Fluid2DStep& input)
    -> Fluid2DStepResult;

} // namespace liberafx::gpu_work
