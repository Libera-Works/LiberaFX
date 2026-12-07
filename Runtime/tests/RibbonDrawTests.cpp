#include "liberafx/LbRibbonDraw.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>

int main()
{
    auto points = std::array<LiberaRibbonPoint, 4>{{
        {0, 0, 0, 2, 1, 0, 0, 1},
        {1, 0, 0, 4, 0, 1, 0, 1},
        {1, 0, 0, 9, 1, 1, 1, 1},
        {3, 0, 0, 6, 0, 0, 1, 1}
    }};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 5, 1};
    auto vertices = std::array<LiberaSpriteVertex, 6>{};
    auto indices = std::array<uint32_t, 12>{};
    auto counts = LiberaRibbonCounts{};
    vertices[0].x = 123;
    indices[0] = 123;
    assert(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 5,
        indices.data(), 12, &counts) == LIBERA_INSUFFICIENT_WORK);
    assert(counts.vertices == 6 && counts.indices == 12 && vertices[0].x == 123 && indices[0] == 123);
    assert(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    assert(vertices[0].y == 0 && vertices[0].z == -1 && vertices[1].z == 1);
    assert(std::abs(vertices[2].u - 1.0f / 3.0f) < 1e-6f && vertices[4].u == 1);
    assert(vertices[2].g == 1 && vertices[4].b == 1);
    auto expected = std::array<uint32_t, 12>{0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5};
    assert(indices == expected);
    options.uvMode = 1;
    options.repeatLength = 2;
    assert(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    assert(vertices[2].u == 0.5f && vertices[4].u == 1.5f);
    options.facing = 1;
    options.cameraZ = 10;
    assert(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    assert(std::abs(vertices[0].y) == 1);
    options.cameraZ = 0; // camera coincides with first point: deterministic fallback
    assert(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    points[1].x = std::numeric_limits<float>::quiet_NaN();
    vertices[0].x = 123;
    assert(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_INVALID_ARGUMENT && vertices[0].x == 123);
    points[1].x = 1;
    points[0].width = std::numeric_limits<float>::max();
    points[0].x = std::numeric_limits<float>::max();
    options.facing = 0;
    options.upX = 0;
    options.upY = 1;
    options.upZ = 0;
    options.repeatLength = std::numeric_limits<float>::min();
    assert(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_ARITHMETIC_OVERFLOW && vertices[0].x == 123);
    points[0] = {0, 0, 0, 2, 1, 0, 0, 1};
    points[1] = points[0];
    points[2] = points[0];
    points[3] = points[0];
    assert(libera_ribbon_generate(points.data(), 4, &options, nullptr, 0,
        nullptr, 0, &counts) == LIBERA_OK && counts.vertices == 0);

    auto state = LiberaRibbonHistory{};
    auto storage = std::array<LiberaRibbonTimedPoint, 3>{};
    auto output = std::array<LiberaRibbonPoint, 3>{};
    auto count = uint32_t{};
    auto point = LiberaRibbonPoint{0, 0, 0, 1, 1, 1, 1, 1};
    for (auto i = 0u; i < 4; ++i)
    {
        point.x = static_cast<float>(i);
        assert(libera_ribbon_history_update(&state, storage.data(), 3, i, 10, &point) == LIBERA_OK);
    }
    assert(state.count == 3 && storage[0].point.x == 1);
    point.x = 9;
    assert(libera_ribbon_history_update(&state, storage.data(), 3, 3, 10, &point) == LIBERA_OK);
    assert(state.count == 3 && storage[2].point.x == 9);
    output[0].x = 123;
    assert(libera_ribbon_history_copy(&state, storage.data(), 3, output.data(), 2, &count)
        == LIBERA_INSUFFICIENT_WORK && count == 3 && output[0].x == 123);
    assert(libera_ribbon_history_update(&state, storage.data(), 3, 4, 0.5, &point) == LIBERA_OK);
    assert(state.count == 1 && storage[0].time == 4);
    assert(libera_ribbon_history_update(&state, storage.data(), 3, 1, 1, &point) == LIBERA_OK);
    assert(state.count == 1 && storage[0].time == 1);
    storage[0].time = std::numeric_limits<double>::quiet_NaN();
    assert(libera_ribbon_history_update(&state, storage.data(), 3, 2, 1, &point)
        == LIBERA_INVALID_ARGUMENT && state.count == 1);
    storage[0].time = 1;
    auto other = LiberaRibbonHistory{};
    auto otherStorage = std::array<LiberaRibbonTimedPoint, 3>{};
    assert(libera_ribbon_history_update(&other, otherStorage.data(), 3, 5, 1, &point) == LIBERA_OK);
    libera_ribbon_history_reset(&state);
    assert(state.count == 0 && other.count == 1 && otherStorage[0].time == 5);
    assert(libera_ribbon_history_copy(&state, storage.data(), 3, output.data(), 3, &count)
        == LIBERA_OK && count == 0);
}
