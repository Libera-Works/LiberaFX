#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include "../../TestCheck.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

// The Metaball C ABI (libera_metaball_build / libera_metaball_tri_table) that Unity uses.
int main() {
    std::vector<int32_t> table(4096, 7);
    LIBERAFX_CHECK(libera_metaball_tri_table(table.data(), 4095) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(libera_metaball_tri_table(table.data(), 4096) == LIBERA_OK);
    LIBERAFX_CHECK(table[0] == -1 && table[16] == 0 && table[17] == 8 && table[18] == 3 && table[19] == -1);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float spheres[18]{
        0.0f, 0.0f, 0.0f, 0.5f, 1.0f, 0.2f, 0.8f, 0.4f, 1.0f,
        nan, 0.0f, 0.0f, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    uint32_t count = 0;
    LIBERAFX_CHECK(libera_metaball_build(spheres, nullptr, 2, 0.5f, 0.1f, 32, nullptr, 0, &count) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(count > 0 && count % 3 == 0);

    liberafx::metaball::Sphere sphere{{0.0f, 0.0f, 0.0f}, 0.5f, 1.0f, {0.2f, 0.8f, 0.4f, 1.0f}};
    const auto reference = liberafx::metaball::BuildMesh(&sphere, 1, liberafx::metaball::Settings{0.5f, 0.1f, 32});
    LIBERAFX_CHECK(reference.indices.size() == count);

    std::vector<float> vertices(static_cast<std::size_t>(count) * 12);
    uint32_t written = 0;
    LIBERAFX_CHECK(libera_metaball_build(spheres, nullptr, 2, 0.5f, 0.1f, 32, vertices.data(), count, &written) == LIBERA_OK);
    LIBERAFX_CHECK(written == count);
    for (uint32_t i = 0; i < count; ++i) {
        const float* v = vertices.data() + static_cast<std::size_t>(i) * 12;
        const auto& r = reference.vertices[reference.indices[i]];
        for (int a = 0; a < 3; ++a) LIBERAFX_CHECK(v[a] == r.position[a] && v[3 + a] == r.normal[a]);
        LIBERAFX_CHECK(v[6] == r.uv[0] && v[7] == r.uv[1]);
        for (int c = 0; c < 4; ++c) LIBERAFX_CHECK(v[8 + c] == r.color[c]);
    }
    LIBERAFX_CHECK(libera_metaball_build(nullptr, nullptr, 0, 0.5f, 0.1f, 32, nullptr, 0, &written) == LIBERA_OK && written == 0);
    LIBERAFX_CHECK(libera_metaball_build(spheres, nullptr, 1, 0.5f, 0.1f, 32, nullptr, 0, nullptr) == LIBERA_INVALID_ARGUMENT);
    LiberaMetaballMemoryHandle memory = nullptr;
    LIBERAFX_CHECK(libera_metaball_memory_create(nullptr) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_metaball_memory_create(&memory) == LIBERA_OK && memory);
    const double place[2]{1.0, 2.0};
    uint32_t must = 7;
    const auto ask = [&](const float* balls, uint32_t ballCount, float iso) {
        LIBERAFX_CHECK(libera_metaball_memory_must_build(memory, balls, nullptr, ballCount, iso, 0.1f, 32, place, 2, &must) == LIBERA_OK);
        return must;
    };
    LIBERAFX_CHECK(ask(spheres, 2, 0.5f) == 1 && ask(spheres, 2, 0.5f) == 1); // the mesh never came to the host
    LIBERAFX_CHECK(libera_metaball_memory_built(memory) == LIBERA_OK);
    LIBERAFX_CHECK(ask(spheres, 2, 0.5f) == 0 && ask(spheres, 1, 0.5f) == 1);
    LIBERAFX_CHECK(libera_metaball_memory_built(memory) == LIBERA_OK && ask(spheres, 1, 0.5f) == 0 && ask(spheres, 1, 0.6f) == 1);
    LIBERAFX_CHECK(libera_metaball_memory_must_build(nullptr, spheres, nullptr, 1, 0.5f, 0.1f, 32, nullptr, 0, &must) == LIBERA_INVALID_HANDLE);
    LIBERAFX_CHECK(libera_metaball_memory_must_build(memory, nullptr, nullptr, 1, 0.5f, 0.1f, 32, nullptr, 0, &must) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_metaball_memory_built(nullptr) == LIBERA_INVALID_HANDLE);

    // #499: the surface with shared vertices, its threads, and the question whether two surfaces are the same.
    LIBERAFX_CHECK(ask(spheres, 2, 0.5f) == 1);
    LiberaThreads threads{};
    threads.structSize = sizeof(threads);
    LIBERAFX_CHECK(libera_metaball_memory_set_threads(memory, &threads) == LIBERA_OK && libera_metaball_memory_set_threads(memory, nullptr) == LIBERA_OK);
    threads.workerThreads = 12345;
    LIBERAFX_CHECK(libera_metaball_memory_set_threads(memory, &threads) == LIBERA_INVALID_HANDLE);
    uint32_t vertexCount = 0, indexCount = 0;
    LIBERAFX_CHECK(libera_metaball_memory_build(memory, &vertexCount, &indexCount) == LIBERA_OK);
    LIBERAFX_CHECK(vertexCount == reference.vertices.size() && indexCount == reference.indices.size());
    std::vector<uint32_t> indices(indexCount);
    LIBERAFX_CHECK(libera_metaball_memory_read(memory, vertices.data(), vertexCount - 1, indices.data(), indexCount) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(libera_metaball_memory_read(memory, vertices.data(), vertexCount, nullptr, indexCount) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_metaball_memory_read(memory, vertices.data(), vertexCount, indices.data(), indexCount) == LIBERA_OK);
    LIBERAFX_CHECK(indices == reference.indices && vertices[0] == reference.vertices[0].position[0]);
    LiberaMetaballMemoryHandle other = nullptr;
    uint32_t same = 7;
    LIBERAFX_CHECK(libera_metaball_memory_create(&other) == LIBERA_OK);
    LIBERAFX_CHECK(libera_metaball_memory_must_build(other, spheres, nullptr, 2, 0.5f, 0.1f, 32, place, 2, &must) == LIBERA_OK);
    LIBERAFX_CHECK(libera_metaball_memory_same(memory, other, &same) == LIBERA_OK && same == 0); // the other has no mesh yet
    LIBERAFX_CHECK(libera_metaball_memory_built(other) == LIBERA_OK);
    LIBERAFX_CHECK(libera_metaball_memory_same(memory, other, &same) == LIBERA_OK && same == 1);
    LIBERAFX_CHECK(ask(spheres, 1, 0.5f) == 1 && libera_metaball_memory_same(memory, other, &same) == LIBERA_OK && same == 0);
    LIBERAFX_CHECK(libera_metaball_memory_same(memory, nullptr, &same) == LIBERA_INVALID_HANDLE);
    LIBERAFX_CHECK(libera_metaball_memory_build(nullptr, &vertexCount, &indexCount) == LIBERA_INVALID_HANDLE);
    // #489: fourteen floats for each ball say that it is a box, a capsule or a ring.
    const float shapes[28]{1, 0.6f, 0.4f, 0.5f, 0.1f, 1, 0, 0, 0, 1, 0, 0, 0, 1};
    liberafx::metaball::Shape shape{1, {0.6f, 0.4f, 0.5f}, 0.1f};
    const auto box = liberafx::metaball::BuildMesh(&sphere, 1, liberafx::metaball::Settings{0.5f, 0.1f, 32}, {}, &shape);
    LIBERAFX_CHECK(libera_metaball_build(spheres, shapes, 1, 0.5f, 0.1f, 32, nullptr, 0, &count) == LIBERA_INSUFFICIENT_WORK && count == box.indices.size());
    vertices.resize(static_cast<std::size_t>(count) * 12);
    LIBERAFX_CHECK(libera_metaball_build(spheres, shapes, 1, 0.5f, 0.1f, 32, vertices.data(), count, &written) == LIBERA_OK && written == count);
    for (uint32_t i = 0; i < count; ++i)
        for (int a = 0; a < 3; ++a) LIBERAFX_CHECK(vertices[static_cast<std::size_t>(i) * 12 + a] == box.vertices[box.indices[i]].position[a]);
    const auto shaped = [&](const float* given) {
        LIBERAFX_CHECK(libera_metaball_memory_must_build(other, spheres, given, 1, 0.5f, 0.1f, 32, nullptr, 0, &must) == LIBERA_OK);
        return must;
    };
    LIBERAFX_CHECK(shaped(nullptr) == 1 && libera_metaball_memory_built(other) == LIBERA_OK && shaped(nullptr) == 0 && shaped(shapes) == 1);
    LIBERAFX_CHECK(libera_metaball_memory_build(other, &vertexCount, &indexCount) == LIBERA_OK);
    LIBERAFX_CHECK(vertexCount == box.vertices.size() && indexCount == box.indices.size());
    libera_metaball_memory_destroy(other);
    libera_metaball_memory_destroy(memory);
    libera_metaball_memory_destroy(nullptr);
    std::printf("MetaballInteropTests passed.\n");
    return 0;
}
