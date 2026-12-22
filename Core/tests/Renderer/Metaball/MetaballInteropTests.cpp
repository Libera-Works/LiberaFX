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
    LIBERAFX_CHECK(libera_metaball_build(spheres, 2, 0.5f, 0.1f, 32, nullptr, 0, &count) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(count > 0 && count % 3 == 0);

    liberafx::metaball::Sphere sphere{{0.0f, 0.0f, 0.0f}, 0.5f, 1.0f, {0.2f, 0.8f, 0.4f, 1.0f}};
    const auto reference = liberafx::metaball::BuildMesh(&sphere, 1, liberafx::metaball::Settings{0.5f, 0.1f, 32});
    LIBERAFX_CHECK(reference.vertices.size() == count);

    std::vector<float> vertices(static_cast<std::size_t>(count) * 12);
    uint32_t written = 0;
    LIBERAFX_CHECK(libera_metaball_build(spheres, 2, 0.5f, 0.1f, 32, vertices.data(), count, &written) == LIBERA_OK);
    LIBERAFX_CHECK(written == count);
    for (uint32_t i = 0; i < count; ++i) {
        const float* v = vertices.data() + static_cast<std::size_t>(i) * 12;
        const auto& r = reference.vertices[i];
        for (int a = 0; a < 3; ++a) LIBERAFX_CHECK(v[a] == r.position[a] && v[3 + a] == r.normal[a]);
        LIBERAFX_CHECK(v[6] == r.uv[0] && v[7] == r.uv[1]);
        for (int c = 0; c < 4; ++c) LIBERAFX_CHECK(v[8 + c] == r.color[c]);
    }
    LIBERAFX_CHECK(libera_metaball_build(nullptr, 0, 0.5f, 0.1f, 32, nullptr, 0, &written) == LIBERA_OK && written == 0);
    LIBERAFX_CHECK(libera_metaball_build(spheres, 1, 0.5f, 0.1f, 32, nullptr, 0, nullptr) == LIBERA_INVALID_ARGUMENT);
    std::printf("MetaballInteropTests passed.\n");
    return 0;
}
