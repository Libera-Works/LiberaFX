#include "LbInteropThreads.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbMetaballMemory.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include <cstring>
#include <new>
#include <vector>

namespace
{
auto shapesOf(const float* shapes, uint32_t count) -> std::vector<liberafx::metaball::Shape>
{
    auto made = std::vector<liberafx::metaball::Shape>(shapes ? count : 0);
    if (!made.empty()) std::memcpy(static_cast<void*>(made.data()), shapes, made.size() * sizeof(liberafx::metaball::Shape));
    return made;
}
} // namespace

// Metaball Renderer C ABI (LiberaFX.h): a C ABI host (Unity today) builds its CPU metaball mesh and uploads the GPU
// TriTable through these, so every engine meshes with the same Core code.
LiberaResult LIBERA_INTEROP_CALL libera_metaball_build(
    const float* spheres, const float* shapes, uint32_t count, float isoLevel, float voxelSize, int32_t maxGridResolution,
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
        const auto made = shapesOf(shapes, count);
        const auto mesh = liberafx::metaball::BuildMesh(input.data(), input.size(), settings, {}, shapes ? made.data() : nullptr);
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
    std::vector<liberafx::metaball::Shape> shapes;
    liberafx::metaball::Mesh mesh;
    liberafx::Threads threads;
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
    const float* spheres, const float* shapes, uint32_t count, float isoLevel, float voxelSize, int32_t maxGridResolution,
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
        memory->shapes = shapesOf(shapes, count);
        *mustBuild = memory->memory.mustBuild(input.data(), count, {isoLevel, voxelSize, maxGridResolution}, place, placeCount,
            shapes ? memory->shapes.data() : nullptr);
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

LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_set_threads(LiberaMetaballMemoryHandle memory, const LiberaThreads* threads)
{
    if (!memory) return LIBERA_INVALID_HANDLE;
    try
    {
        return liberafx::interop_detail::toThreads(threads, memory->threads);
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_build(LiberaMetaballMemoryHandle memory, uint32_t* vertexCount,
    uint32_t* indexCount)
{
    if (!memory) return LIBERA_INVALID_HANDLE;
    if (!vertexCount || !indexCount) return LIBERA_INVALID_ARGUMENT;
    *vertexCount = *indexCount = 0;
    try
    {
        const auto& balls = memory->memory.spheres();
        memory->mesh = liberafx::metaball::BuildMesh(balls.data(), balls.size(), memory->memory.settings(), memory->threads,
            memory->memory.shapes());
        *vertexCount = static_cast<uint32_t>(memory->mesh.vertices.size());
        *indexCount = static_cast<uint32_t>(memory->mesh.indices.size());
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_read(LiberaMetaballMemoryHandle memory, float* vertices,
    uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity)
{
    static_assert(sizeof(liberafx::metaball::Vertex) == 12 * sizeof(float), "position, normal, uv and color, as documented");
    if (!memory) return LIBERA_INVALID_HANDLE;
    const auto& mesh = memory->mesh;
    if (vertexCapacity < mesh.vertices.size() || indexCapacity < mesh.indices.size()) return LIBERA_INSUFFICIENT_WORK;
    if (!mesh.indices.empty())
    {
        if (!vertices || !indices) return LIBERA_INVALID_ARGUMENT;
        std::memcpy(vertices, mesh.vertices.data(), mesh.vertices.size() * sizeof(liberafx::metaball::Vertex));
        std::memcpy(indices, mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t));
    }
    memory->mesh = {};
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_same(LiberaMetaballMemoryHandle memory, LiberaMetaballMemoryHandle other,
    uint32_t* isSame)
{
    if (!memory || !other) return LIBERA_INVALID_HANDLE;
    if (!isSame) return LIBERA_INVALID_ARGUMENT;
    *isSame = memory->memory.sameAs(other->memory) ? 1u : 0u;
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
