#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"
#include <array>
#include "../../TestCheck.h"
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
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 5,
        indices.data(), 12, &counts) == LIBERA_INSUFFICIENT_WORK);
    LIBERAFX_CHECK(counts.vertices == 6 && counts.indices == 12 && vertices[0].x == 123 && indices[0] == 123);
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    LIBERAFX_CHECK(vertices[0].y == 0 && vertices[0].z == -1 && vertices[1].z == 1);
    LIBERAFX_CHECK(std::abs(vertices[2].u - 1.0f / 3.0f) < 1e-6f && vertices[4].u == 1);
    LIBERAFX_CHECK(vertices[2].g == 1 && vertices[4].b == 1);
    auto expected = std::array<uint32_t, 12>{0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5};
    LIBERAFX_CHECK(indices == expected);
    options.uvMode = 1;
    options.repeatLength = 2;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    LIBERAFX_CHECK(vertices[2].u == 0.5f && vertices[4].u == 1.5f);
    // #89 3-Slice: distances 0, 1 and 3 of a length-3 strip.
    const auto near = [](float a, double b) { return std::abs(static_cast<double>(a) - b) < 1e-6; };
    options.uvMode = LIBERA_RIBBON_UV_THREE_SLICE_LENGTH;
    options.headLength = 1;
    options.tailLength = 1;
    options.headU = 0.25f;
    options.tailU = 0.25f;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    LIBERAFX_CHECK(near(vertices[0].u, 0) && near(vertices[2].u, 0.25) && near(vertices[4].u, 1));
    options.headLength = 0.5f;
    options.tailLength = 0.5f;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    LIBERAFX_CHECK(near(vertices[2].u, 0.375) && near(vertices[4].u, 1));
    // Head and tail longer than the strip shrink proportionally (2 + 2 -> 1.5 + 1.5).
    options.headLength = 2;
    options.tailLength = 2;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    LIBERAFX_CHECK(near(vertices[2].u, 0.25 / 1.5) && near(vertices[4].u, 1));
    options.uvMode = LIBERA_RIBBON_UV_THREE_SLICE_RATIO;
    options.headRatio = 0.5f;
    options.tailRatio = 0.25f;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    LIBERAFX_CHECK(near(vertices[2].u, 0.25 / 1.5) && near(vertices[4].u, 1));
    options.headRatio = 0.8f;
    options.tailRatio = 0.5f;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_INVALID_ARGUMENT);
    options.headRatio = 0.5f;
    options.tailRatio = 0.25f;
    options.headU = 0.6f;
    options.tailU = 0.6f;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_INVALID_ARGUMENT);
    options.headU = 0.25f;
    options.tailU = 0.25f;
    options.uvMode = 5; // past Tile (World)
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_INVALID_ARGUMENT);
    options.uvMode = LIBERA_RIBBON_UV_TILE;
    options.facing = 1;
    options.cameraZ = 10;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    LIBERAFX_CHECK(std::abs(vertices[0].y) == 1);
    options.cameraZ = 0; // camera coincides with first point: deterministic fallback
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_OK);
    points[1].x = std::numeric_limits<float>::quiet_NaN();
    vertices[0].x = 123;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_INVALID_ARGUMENT && vertices[0].x == 123);
    points[1].x = 1;
    points[0].width = std::numeric_limits<float>::max();
    points[0].x = std::numeric_limits<float>::max();
    options.facing = 0;
    options.upX = 0;
    options.upY = 1;
    options.upZ = 0;
    options.repeatLength = std::numeric_limits<float>::min();
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, vertices.data(), 6,
        indices.data(), 12, &counts) == LIBERA_ARITHMETIC_OVERFLOW && vertices[0].x == 123);
    points[0] = {0, 0, 0, 2, 1, 0, 0, 1};
    points[1] = points[0];
    points[2] = points[0];
    points[3] = points[0];
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 4, &options, nullptr, 0,
        nullptr, 0, &counts) == LIBERA_OK && counts.vertices == 0);

    const auto historyUpdate = [](LiberaRibbonHistory* history, LiberaRibbonTimedPoint* store, uint32_t capacity,
        double time, double maxAge, const LiberaRibbonPoint* sample) {
        const auto limits = LiberaRibbonHistoryLimits{maxAge, 0, 0};
        return libera_ribbon_history_update(history, store, capacity, time, &limits, sample);
    };
    auto state = LiberaRibbonHistory{};
    auto storage = std::array<LiberaRibbonTimedPoint, 3>{};
    auto output = std::array<LiberaRibbonPoint, 3>{};
    auto count = uint32_t{};
    auto point = LiberaRibbonPoint{0, 0, 0, 1, 1, 1, 1, 1};
    for (auto i = 0u; i < 4; ++i)
    {
        point.x = static_cast<float>(i);
        LIBERAFX_CHECK(historyUpdate(&state, storage.data(), 3, i, 10, &point) == LIBERA_OK);
    }
    LIBERAFX_CHECK(state.count == 3 && storage[0].point.x == 1);
    point.x = 9;
    LIBERAFX_CHECK(historyUpdate(&state, storage.data(), 3, 3, 10, &point) == LIBERA_OK);
    LIBERAFX_CHECK(state.count == 3 && storage[2].point.x == 9);
    output[0].x = 123;
    LIBERAFX_CHECK(libera_ribbon_history_copy(&state, storage.data(), 3, output.data(), 2, &count)
        == LIBERA_INSUFFICIENT_WORK && count == 3 && output[0].x == 123);
    LIBERAFX_CHECK(historyUpdate(&state, storage.data(), 3, 4, 0.5, &point) == LIBERA_OK);
    LIBERAFX_CHECK(state.count == 1 && storage[0].time == 4);
    LIBERAFX_CHECK(historyUpdate(&state, storage.data(), 3, 1, 1, &point) == LIBERA_OK);
    LIBERAFX_CHECK(state.count == 1 && storage[0].time == 1);
    storage[0].time = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(historyUpdate(&state, storage.data(), 3, 2, 1, &point)
        == LIBERA_INVALID_ARGUMENT && state.count == 1);
    storage[0].time = 1;
    auto other = LiberaRibbonHistory{};
    auto otherStorage = std::array<LiberaRibbonTimedPoint, 3>{};
    LIBERAFX_CHECK(historyUpdate(&other, otherStorage.data(), 3, 5, 1, &point) == LIBERA_OK);
    libera_ribbon_history_reset(&state);
    LIBERAFX_CHECK(state.count == 0 && other.count == 1 && otherStorage[0].time == 5);
    LIBERAFX_CHECK(libera_ribbon_history_copy(&state, storage.data(), 3, output.data(), 3, &count)
        == LIBERA_OK && count == 0);

    // #149 Max Length: a source moving 1 unit per update along X, cut to 2.5 units. The oldest kept point sits
    // exactly 2.5 behind the newest (interpolated, keeping its own time and color mix), and every unit cut off adds to
    // emitted, so the trail's first point is always emitted units from where the trail began.
    {
        auto trail = LiberaRibbonHistory{};
        auto store = std::array<LiberaRibbonTimedPoint, 8>{};
        const auto limits = LiberaRibbonHistoryLimits{100, 2.5, 0};
        for (auto i = 0; i <= 6; ++i)
        {
            const auto sample = LiberaRibbonPoint{static_cast<float>(i), 0, 0, static_cast<float>(i), 1, 1, 1, 1};
            LIBERAFX_CHECK(libera_ribbon_history_update(&trail, store.data(), 8, i, &limits, &sample) == LIBERA_OK);
        }
        LIBERAFX_CHECK(trail.count == 4 && std::abs(store[0].point.x - 3.5f) < 1e-6f && store[3].point.x == 6);
        LIBERAFX_CHECK(std::abs(store[0].point.width - 3.5f) < 1e-6f && store[0].time == 3);
        LIBERAFX_CHECK(std::abs(trail.emitted - 3.5) < 1e-9);
        // Max Age still drops the moved point by its own time; the cut stays continuous.
        const auto aged = LiberaRibbonHistoryLimits{2.5, 2.5, 0};
        const auto sample = LiberaRibbonPoint{7, 0, 0, 7, 1, 1, 1, 1};
        LIBERAFX_CHECK(libera_ribbon_history_update(&trail, store.data(), 8, 7, &aged, &sample) == LIBERA_OK);
        LIBERAFX_CHECK(trail.count == 3 && store[0].point.x == 5 && std::abs(trail.emitted - 5) < 1e-9);
        // Going back in time starts over.
        LIBERAFX_CHECK(libera_ribbon_history_update(&trail, store.data(), 8, 1, &limits, &sample) == LIBERA_OK);
        LIBERAFX_CHECK(trail.count == 1 && trail.emitted == 0 && trail.flags == 0);
        const auto bad = LiberaRibbonHistoryLimits{1, -1, 0};
        LIBERAFX_CHECK(libera_ribbon_history_update(&trail, store.data(), 8, 2, &bad, &sample) == LIBERA_INVALID_ARGUMENT);
    }
    // #149 Min Distance: the newest point follows the source until it is that far from the point before it.
    {
        auto trail = LiberaRibbonHistory{};
        auto store = std::array<LiberaRibbonTimedPoint, 8>{};
        const auto limits = LiberaRibbonHistoryLimits{100, 0, 1};
        const float xs[] = {0, 0.4f, 0.8f, 1.2f, 1.5f, 2.3f};
        for (auto i = 0; i < 6; ++i)
        {
            const auto sample = LiberaRibbonPoint{xs[i], 0, 0, 1, 1, 1, 1, 1};
            LIBERAFX_CHECK(libera_ribbon_history_update(&trail, store.data(), 8, i, &limits, &sample) == LIBERA_OK);
        }
        // 0 committed; 0.4 and 0.8 followed; 1.2 committed; 1.5 followed; 2.3 committed.
        LIBERAFX_CHECK(trail.count == 3 && store[0].point.x == 0 && store[1].point.x == 1.2f && store[2].point.x == 2.3f);
        LIBERAFX_CHECK(trail.flags == 0);
        const auto sample = LiberaRibbonPoint{2.5f, 0, 0, 1, 1, 1, 1, 1};
        LIBERAFX_CHECK(libera_ribbon_history_update(&trail, store.data(), 8, 6, &limits, &sample) == LIBERA_OK);
        LIBERAFX_CHECK(trail.count == 4 && trail.flags == LIBERA_RIBBON_HISTORY_HEAD && store[3].point.x == 2.5f);
    }
    // #149 Tile (World): U = (uvOrigin + distance) / repeatLength, so a strip whose first point has emitted 1.5 of a
    // repeat 2 starts at U 0.75.
    {
        const LiberaRibbonPoint strip[2] = {{0, 0, 0, 1, 1, 1, 1, 1}, {1, 0, 0, 1, 1, 1, 1, 1}};
        auto world = LiberaRibbonOptions{};
        world.upZ = 1;
        world.uvMode = LIBERA_RIBBON_UV_TILE_WORLD;
        world.repeatLength = 2;
        world.uvOrigin = liberafx::ribbon::uvOriginOf(world, 5.5); // 5.5 mod 2 = 1.5
        LIBERAFX_CHECK(world.uvOrigin == 1.5f);
        std::array<LiberaSpriteVertex, 4> out{};
        std::array<uint32_t, 6> idx{};
        auto made = LiberaRibbonCounts{};
        LIBERAFX_CHECK(libera_ribbon_generate(strip, 2, &world, out.data(), 4, idx.data(), 6, &made) == LIBERA_OK);
        LIBERAFX_CHECK(std::abs(out[0].u - 0.75f) < 1e-6f && std::abs(out[2].u - 1.25f) < 1e-6f);
        uint32_t mode = 0;
        LIBERAFX_CHECK(liberafx::ribbon::uvModeFromName("tileWorld", mode) && mode == LIBERA_RIBBON_UV_TILE_WORLD);
        world.uvOrigin = -1;
        LIBERAFX_CHECK(libera_ribbon_generate(strip, 2, &world, out.data(), 4, idx.data(), 6, &made) == LIBERA_INVALID_ARGUMENT);
    }

    // #127: a per-point normal replaces the facing reference (side = tangent x normal): fixed up (0, 0, 1) puts the
    // sides along Y; normal (0, 1, 0) twists them onto Z. A zero normal keeps the facing.
    {
        const LiberaRibbonPoint strip[2] = {{0, 0, 0, 2, 1, 1, 1, 1}, {1, 0, 0, 2, 1, 1, 1, 1}};
        auto up = LiberaRibbonOptions{};
        up.upZ = 1;
        auto twisted = std::array<LiberaSpriteVertex, 4>{};
        auto plain = std::array<LiberaSpriteVertex, 4>{};
        auto twistIndices = std::array<uint32_t, 6>{};
        auto plainIndices = std::array<uint32_t, 6>{};
        auto twistCounts = LiberaRibbonCounts{};
        auto plainCounts = LiberaRibbonCounts{};
        const float normals[6] = {0, 1, 0, 0, 1, 0};
        const float zero[6] = {};
        LIBERAFX_CHECK(libera_ribbon_generate_ribbon_normals(strip, 2, normals, &up, 0, twisted.data(), 4, twistIndices.data(), 6,
            &twistCounts) == LIBERA_OK && twistCounts.vertices == 4);
        LIBERAFX_CHECK(libera_ribbon_generate_ribbon_normals(strip, 2, zero, &up, 0, plain.data(), 4, plainIndices.data(), 6,
            &plainCounts) == LIBERA_OK && plainCounts.vertices == 4);
        LIBERAFX_CHECK(std::abs(twisted[0].y) < 1e-6f && std::abs(std::abs(twisted[0].z) - 1) < 1e-6f);
        LIBERAFX_CHECK(std::abs(plain[0].z) < 1e-6f && std::abs(std::abs(plain[0].y) - 1) < 1e-6f);
        const float bad[6] = {std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, 0, 0};
        LIBERAFX_CHECK(libera_ribbon_generate_ribbon_normals(strip, 2, bad, &up, 0, plain.data(), 4, plainIndices.data(), 6,
            &plainCounts) == LIBERA_INVALID_ARGUMENT);
    }
    // #494: a width direction is the line the two edges lie on, whatever its length: slanted to the strip, over a normal, with
    // the author's sign at every point, and as wide as asked in a bend that holds other corners (#412). Zero changes nothing.
    {
        const LiberaRibbonPoint strip[4] = {{0, 0, 0, 2, 1, 1, 1, 1}, {1, 0, 0, 2, 1, 1, 1, 1}, {1, 1, 0, 2, 1, 1, 1, 1}, {0, 1, 0, 2, 1, 1, 1, 1}};
        auto up = LiberaRibbonOptions{};
        up.upZ = 1;
        const float normals[12] = {0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0};
        const float directions[12] = {3, 0, 4, 3, 0, 4, -.3f, 0, -.4f, 3, 0, 4};
        const float zero[12] = {};
        auto counts = LiberaRibbonCounts{};
        const auto make = [&](const float* given, const float* across) {
            auto vertices = std::array<LiberaSpriteVertex, 8>{};
            auto indices = std::array<uint32_t, 18>{};
            LIBERAFX_CHECK(libera_ribbon_generate_strip(strip, 4, given, across, &up, 0, 0, vertices.data(), 8, indices.data(), 18,
                nullptr, &counts) == LIBERA_OK && counts.vertices == 8);
            return vertices;
        };
        const auto slanted = make(normals, directions);
        for (auto index = 0; index < 4; ++index) {
            const auto sign = index == 2 ? -1.0f : 1.0f;
            const auto &left = slanted[index * 2], &right = slanted[index * 2 + 1];
            const auto near = [](float a, float b) { return std::abs(a - b) < 1e-6f; };
            LIBERAFX_CHECK(near(left.x, strip[index].x - .6f * sign) && near(left.y, strip[index].y) && near(left.z, -.8f * sign));
            LIBERAFX_CHECK(near(right.x, strip[index].x + .6f * sign) && near(right.y, strip[index].y) && near(right.z, .8f * sign));
            LIBERAFX_CHECK(left.v == 0 && right.v == 1);
        }
        const auto plain = make(normals, nullptr), same = make(normals, zero);
        LIBERAFX_CHECK(std::memcmp(plain.data(), same.data(), sizeof(plain)) == 0);
        float bad[12] = {};
        bad[7] = std::numeric_limits<float>::infinity();
        LIBERAFX_CHECK(libera_ribbon_generate_strip(strip, 4, nullptr, bad, &up, 0, 0, nullptr, 0, nullptr, 0, nullptr, &counts) == LIBERA_INVALID_ARGUMENT);
    }
    // #128: libera_ribbon_tangents is the generator's strip direction: smoothed inside, one-sided at the ends, a
    // repeated point takes its predecessor's, a single point gets zero.
    {
        const LiberaRibbonPoint strip[4] = {{0, 0, 0, 1, 1, 1, 1, 1}, {1, 0, 0, 1, 1, 1, 1, 1}, {1, 0, 0, 1, 1, 1, 1, 1},
            {1, 1, 0, 1, 1, 1, 1, 1}};
        float tangents[12] = {};
        LIBERAFX_CHECK(libera_ribbon_tangents(strip, 4, tangents) == LIBERA_OK);
        const auto near = [](float a, float b) { return std::abs(a - b) < 1e-6f; };
        const auto half = static_cast<float>(std::sqrt(0.5));
        LIBERAFX_CHECK(near(tangents[0], 1) && near(tangents[1], 0) && near(tangents[2], 0));
        LIBERAFX_CHECK(near(tangents[3], half) && near(tangents[4], half) && near(tangents[5], 0));
        LIBERAFX_CHECK(near(tangents[6], half) && near(tangents[7], half));
        LIBERAFX_CHECK(near(tangents[9], 0) && near(tangents[10], 1));
        float single[3] = {9, 9, 9};
        LIBERAFX_CHECK(libera_ribbon_tangents(strip, 1, single) == LIBERA_OK && single[0] == 0 && single[1] == 0 && single[2] == 0);
        LIBERAFX_CHECK(libera_ribbon_tangents(nullptr, 2, tangents) == LIBERA_INVALID_ARGUMENT);
        LIBERAFX_CHECK(libera_ribbon_tangents(nullptr, 0, nullptr) == LIBERA_OK);
    }

    // #128: the side keeps its sign along the strip (normals that flip between neighbours draw one surface, no bow-tie),
    // and a normal parallel to the tangent keeps the previous point's side.
    {
        const LiberaRibbonPoint strip[3] = {{0, 0, 0, 2, 1, 1, 1, 1}, {1, 0, 0, 2, 1, 1, 1, 1}, {2, 0, 0, 2, 1, 1, 1, 1}};
        auto up = LiberaRibbonOptions{};
        up.upZ = 1;
        auto out = std::array<LiberaSpriteVertex, 6>{};
        auto outIndices = std::array<uint32_t, 12>{};
        auto outCounts = LiberaRibbonCounts{};
        const float flipping[9] = {0, 1, 0, 0, -1, 0, 0, 1, 0};
        LIBERAFX_CHECK(libera_ribbon_generate_ribbon_normals(strip, 3, flipping, &up, 0, out.data(), 6, outIndices.data(), 12,
            &outCounts) == LIBERA_OK && outCounts.vertices == 6);
        LIBERAFX_CHECK(std::abs(std::abs(out[0].z) - 1) < 1e-6f && out[0].z * out[2].z > 0 && out[2].z * out[4].z > 0);
        const float parallel[9] = {0, 1, 0, 1, 0, 0, 1, 0, 0};
        LIBERAFX_CHECK(libera_ribbon_generate_ribbon_normals(strip, 3, parallel, &up, 0, out.data(), 6, outIndices.data(), 12,
            &outCounts) == LIBERA_OK);
        LIBERAFX_CHECK(std::abs(out[2].z - out[0].z) < 1e-6f && std::abs(out[4].z - out[0].z) < 1e-6f && std::abs(out[2].y) < 1e-6f);
    }
}
