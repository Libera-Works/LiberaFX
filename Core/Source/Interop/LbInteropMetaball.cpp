#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbMetaballMemory.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include <cstring>
#include <new>
#include <vector>

// Metaball Renderer C ABI (LiberaFX.h): a C ABI host (Unity today) builds its CPU metaball mesh and uploads the GPU
// TriTable through these, so every engine meshes with the same Core code.
LiberaResult LIBERA_INTEROP_CALL libera_metaball_build(
    const float* spheres, uint32_t count, float isoLevel, float voxelSize, int32_t maxGridResolution,
    float* vertices, uint32_t vertexCapacity, uint32_t* vertexCount)
{
    if (!vertexCount || (count > 0 && !spheres)) return LIBERA_INVALID_ARGUMENT;
    *vertexCount = 0;
    try
    {
        auto input = std::vector<liberafx::metaball::Sphere>(count);
        for (auto i = 0u; i < count; ++i)
        {
            const auto* source = spheres + static_cast<std::size_t>(i) * 9;
            auto& sphere = input[i];
            std::memcpy(sphere.position, source, sizeof(float) * 3);
            sphere.radius = source[3];
            sphere.weight = source[4];
            std::memcpy(sphere.color, source + 5, sizeof(float) * 4);
        }
        const liberafx::metaball::Settings settings{isoLevel, voxelSize, maxGridResolution};
        const auto mesh = liberafx::metaball::BuildMesh(input.data(), input.size(), settings);
        if (mesh.indices.size() > UINT32_MAX) return LIBERA_INSUFFICIENT_WORK;
        *vertexCount = static_cast<uint32_t>(mesh.indices.size());
        if (mesh.indices.empty()) return LIBERA_OK;
        if (!vertices || vertexCapacity < mesh.indices.size()) return LIBERA_INSUFFICIENT_WORK;
        auto* out = vertices;
        for (const auto index : mesh.indices)
        {
            const auto& vertex = mesh.vertices[index];
            std::memcpy(out, vertex.position, sizeof(float) * 3);
            std::memcpy(out + 3, vertex.normal, sizeof(float) * 3);
            std::memcpy(out + 6, vertex.uv, sizeof(float) * 2);
            std::memcpy(out + 8, vertex.color, sizeof(float) * 4);
            out += 12;
        }
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
}

struct LiberaMetaballMemory
{
    liberafx::metaball::SurfaceMemory memory;
    std::vector<liberafx::metaball::Sphere> spheres;
};

LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_create(LiberaMetaballMemoryHandle* memory)
{
    if (!memory) return LIBERA_INVALID_ARGUMENT;
    *memory = new (std::nothrow) LiberaMetaballMemory{};
    return *memory ? LIBERA_OK : LIBERA_INSUFFICIENT_WORK;
}

void LIBERA_INTEROP_CALL libera_metaball_memory_destroy(LiberaMetaballMemoryHandle memory)
{
    delete memory;
}

LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_must_build(LiberaMetaballMemoryHandle memory,
    const float* spheres, uint32_t count, float isoLevel, float voxelSize, int32_t maxGridResolution,
    const double* place, uint32_t placeCount, uint32_t* mustBuild)
{
    if (!memory) return LIBERA_INVALID_HANDLE;
    if (!mustBuild || (count > 0 && !spheres) || (placeCount > 0 && !place)) return LIBERA_INVALID_ARGUMENT;
    *mustBuild = 1;
    try
    {
        auto& input = memory->spheres;
        input.resize(count);
        if (count > 0) std::memcpy(static_cast<void*>(input.data()), spheres, count * sizeof(liberafx::metaball::Sphere));
        *mustBuild = memory->memory.mustBuild(input.data(), count, {isoLevel, voxelSize, maxGridResolution}, place, placeCount);
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_built(LiberaMetaballMemoryHandle memory)
{
    if (!memory) return LIBERA_INVALID_HANDLE;
    memory->memory.built();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_metaball_tri_table(int32_t* table, uint32_t capacity)
{
    if (!table) return LIBERA_INVALID_ARGUMENT;
    if (capacity < liberafx::metaball::kLbTriTableSize) return LIBERA_INSUFFICIENT_WORK;
    const auto* source = liberafx::metaball::TriTable();
    for (auto i = std::size_t{}; i < liberafx::metaball::kLbTriTableSize; ++i) table[i] = static_cast<int32_t>(source[i]);
    return LIBERA_OK;
}
