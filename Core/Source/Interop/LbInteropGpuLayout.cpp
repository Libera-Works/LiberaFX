// #139 GPU particle constants and the Particle Field grid through the C ABI (liberafx/Gpu.h).
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <cstring>

namespace interop_gpu_layout_detail {

namespace gpu = liberafx::gpu;
namespace field = liberafx::particle_field;

static_assert(LIBERA_PARTICLE_FIELD_WORDS_PER_CELL == field::kLbWordsPerCell);
static_assert(LIBERA_PARTICLE_FIELD_MAX_PARTICLES == field::kLbMaxParticles);
static_assert(LIBERA_PARTICLE_FIELD_MAX_AXIS_CELLS == field::kLbMaxAxisCells);
static_assert(LIBERA_PARTICLE_FIELD_MAX_CELLS == field::kLbMaxCells);
static_assert(sizeof(LiberaGpuParticleLayout::attributeTypes) / sizeof(uint32_t) == gpu::kLbGpuAttributeTypes.size());
static_assert(sizeof(LiberaGpuParticleLayout::uniformByteOffsets) / sizeof(uint32_t) ==
    gpu::kLbGpuUniformByteOffsets.size());

auto validDims(const uint32_t dims[3]) -> bool
{
    auto total = uint64_t{1};
    for (auto axis = 0; axis < 3; ++axis) {
        if (dims[axis] == 0 || dims[axis] > field::kLbMaxAxisCells) return false;
        total *= dims[axis];
    }
    return total <= field::kLbMaxCells;
}

} // namespace interop_gpu_layout_detail
using namespace interop_gpu_layout_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_layout(LiberaGpuParticleLayout* outLayout)
{
    if (!outLayout || outLayout->structSize < sizeof(LiberaGpuParticleLayout)) return LIBERA_INVALID_ARGUMENT;
    auto full = LiberaGpuParticleLayout{};
    full.structSize = sizeof(full);
    full.particleStrideBytes = gpu::kLbGpuFullParticleBytes;
    full.uniformBufferBytes = gpu::kLbGpuUniformBufferBytes;
    full.instructionBytes = gpu::kLbGpuInstructionBytes;
    full.kernelThreadsX = gpu::kLbGpuKernelThreadsX;
    full.maxRegisterWords = gpu::kLbGpuMaxRegisterWords;
    full.maxParticlesPerPlayer = gpu::kLbGpuMaxParticlesPerPlayer;
    full.maxFlowSteps = gpu::kLbGpuMaxFlowSteps;
    full.maxTextureSlots = gpu::kLbGpuMaxFlowResources;
    full.maxFlowBytes = gpu::kLbGpuMaxFlowBytes;
    full.flowHeaderBytes = gpu::kLbGpuFlowHeaderBytes;
    full.fieldMappingRowsPerSlot = gpu::kLbGpuFieldMappingRowsPerSlot;
    full.discontinuityRow = gpu::kLbGpuDiscontinuityRow;
    full.discontinuityRowCount = gpu::kLbGpuDiscontinuityRowCount;
    full.fieldMappingRowCount = gpu::kLbGpuFieldMappingRowCount;
    full.packetVersion = gpu::kLbGpuPacketVersion;
    full.metadataVersion = gpu::kLbGpuMetadataVersion;
    full.attributeCount = static_cast<uint32_t>(gpu::kLbGpuAttributeTypes.size());
    for (auto index = std::size_t{}; index < gpu::kLbGpuAttributeTypes.size(); ++index)
        full.attributeTypes[index] = gpu::kLbGpuAttributeTypes[index];
    full.uniformCount = static_cast<uint32_t>(gpu::kLbGpuUniformByteOffsets.size());
    for (auto index = std::size_t{}; index < gpu::kLbGpuUniformByteOffsets.size(); ++index)
        full.uniformByteOffsets[index] = gpu::kLbGpuUniformByteOffsets[index];
    full.maxWorkBytes = gpu::kLbGpuMaxWorkBytes;
    full.maxSpawnRate = gpu::kLbGpuMaxSpawnRate;
    std::memcpy(full.packetMagic, gpu::kLbGpuPacketMagic.data(), sizeof(full.packetMagic));
    *outLayout = full;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_storage_bytes(uint32_t capacity, uint32_t particleLayout, uint32_t customStride,
    uint64_t* outBytes)
{
    if (!outBytes) return LIBERA_INVALID_ARGUMENT;
    *outBytes = gpu::gpuParticleStorageBytes(capacity, particleLayout, customStride);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_valid_attribute(uint32_t slot, uint32_t type,
    uint32_t customStride, uint32_t* outValid)
{
    if (!outValid) return LIBERA_INVALID_ARGUMENT;
    *outValid = gpu::validGpuAttribute(slot, type, customStride) ? 1u : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_presentation(uint32_t capacity, uint32_t customStride,
    uint32_t maxDimension, uint32_t* outStride, uint32_t* outColumns)
{
    if (!outStride || !outColumns) return LIBERA_INVALID_ARGUMENT;
    *outStride = gpu::gpuPresentationStride(customStride);
    *outColumns = gpu::gpuPresentationColumns(capacity, customStride, maxDimension);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_field_grid_dims(const double half[3], double cell, uint32_t dims[3])
{
    if (!half || !dims) return LIBERA_INVALID_ARGUMENT;
    uint32_t value[3]{};
    if (!field::gridDims(half, cell, value)) return LIBERA_INVALID_ARGUMENT;
    std::memcpy(dims, value, sizeof(value));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_field_scatter(const float g[3], const float value[3],
    const uint32_t dims[3], uint32_t* cells, uint64_t cellWordCount)
{
    if (!g || !dims || !cells || !validDims(dims)) return LIBERA_INVALID_ARGUMENT;
    const auto words = uint64_t{dims[0]} * dims[1] * dims[2] * field::kLbWordsPerCell;
    if (cellWordCount < words) return LIBERA_INVALID_ARGUMENT;
    static constexpr float none[3]{};
    field::scatter(g, value ? value : none, value != nullptr, dims, cells);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_field_grid_from_simulation(const double drawMatrix[16],
    const double boxMin[3], double cell, float rows[12])
{
    if (!boxMin || !rows) return LIBERA_INVALID_ARGUMENT;
    float value[12]{};
    if (!field::gridFromSimulation(drawMatrix, boxMin, cell, value)) return LIBERA_INVALID_ARGUMENT;
    std::memcpy(rows, value, sizeof(value));
    return LIBERA_OK;
}

} // extern "C"
