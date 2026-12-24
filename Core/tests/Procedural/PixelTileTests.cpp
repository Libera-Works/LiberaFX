// The tiles and shapes of the image nodes (#348, docs/design/procedural-textures-2.md section 5), compiled as C++ from the
// shader source Core/Shared/Shaders/Procedural/PixelTiles.lsl. With "--sheet file.ppm" it writes a picture of every kind.
#include "../../Source/Math/LbFloatPolicy.h"
#include "../../Source/Gpu/LbLslCpp.h"
#include "../TestCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <string_view>
#include <vector>

namespace liberafx::gpu_reference
{
#define LIBERA_DECLARATIONS
#define LIBERA_LOOP
#include "LiberaMath.lsl.inl"
#include "Random.lsl.inl"
#include "PixelNoise.lsl.inl"
#include "PixelTiles.lsl.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_LOOP
} // namespace liberafx::gpu_reference

namespace
{
using namespace liberafx::gpu_reference;

struct Tiling final
{
    const char* name;
    uint kind;
    float2 repeat;
    bool turned = false;
    float shift = 0.5f;
};
const Tiling kTilings[] = {
    {"Hexagons", 0, {7, 8}}, {"Hexagons, stretched", 0, {3, 10}}, {"Hexagons, turned", 0, {5, 6}, true}, {"one Hexagon", 0, {1, 2}},
    {"Bricks", 1, {4, 8}}, {"Bricks, a third", 1, {3, 4}, false, 0.375f}, {"Bricks, upright", 1, {6, 2}, true}, {"Squares", 1, {5, 5}, false, 0},
    {"Triangles", 2, {7, 8}}, {"Triangles, stretched", 2, {2, 10}}, {"Triangles, turned", 2, {4, 4}, true},
    {"Rhombuses", 3, {7, 4}}, {"Rhombuses, turned", 3, {3, 3}, true},
};
auto sample(const Tiling& test, float u, float v) -> float4 { return LiberaTiles({u, v}, test.kind, test.repeat, 9, test.shift, test.turned); }

struct Places final
{
    std::uint32_t state = 1;
    auto next() -> float
    {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 12u) / 1048576.0f;
    }
};

// The next picture to each side is the same, and a tile's middle moves with it.
void testTiling()
{
    const float2 moves[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    for (const auto& test : kTilings)
    {
        auto places = Places{};
        for (auto i = 0; i < 4000; ++i)
        {
            const auto u = places.next(), v = places.next();
            const auto here = sample(test, u, v);
            if (here.x < 0.001f) continue; // either tile is right on an edge
            for (const auto& move : moves)
            {
                const auto there = sample(test, u + move.x, v + move.y);
                const auto same = std::fabs(here.x - there.x) < 1e-4f && here.y == there.y && std::fabs(there.z - here.z - move.x) < 1e-5f &&
                    std::fabs(there.w - here.w - move.y) < 1e-5f;
                if (!same) std::fprintf(stderr, "%s: a seam at %g, %g\n", test.name, u, v);
                LIBERAFX_CHECK(same);
            }
        }
    }
}

// The distance is right: a step that is a little shorter stays in the tile in every direction, a little longer one leaves it in some.
void testDistance()
{
    for (const auto& test : kTilings)
    {
        const auto radius = LiberaTileRadius(test.kind, test.repeat);
        auto places = Places{};
        auto most = 0.0f;
        for (auto i = 0; i < 2000; ++i)
        {
            const auto u = places.next(), v = places.next();
            const auto here = sample(test, u, v);
            LIBERAFX_CHECK(here.x >= 0 && here.x <= 1 && here.y >= 0 && here.y < 1);
            most = std::max(most, here.x);
            const auto leaves = [&](float reach) {
                auto count = 0;
                for (auto n = 0; n < 720; ++n)
                {
                    const auto angle = static_cast<float>(n) * 0.00872664626f;
                    const auto there = sample(test, u + std::cos(angle) * reach, v + std::sin(angle) * reach);
                    count += std::fabs(there.z - here.z) > 1e-4f || std::fabs(there.w - here.w) > 1e-4f;
                }
                return count;
            };
            const auto reach = here.x * radius;
            const auto right = leaves(std::max(reach - 1e-4f, 0.0f)) == 0 && leaves(reach + 1e-4f + reach * 1e-3f) > 0;
            if (!right) std::fprintf(stderr, "%s: a wrong distance %g at %g, %g\n", test.name, here.x, u, v);
            LIBERAFX_CHECK(right);
            // The middle of a tile is in it, and there the distance is 1.
            const auto middle = sample(test, here.z, here.w);
            LIBERAFX_CHECK(std::fabs(middle.z - here.z) < 1e-5f && std::fabs(middle.w - here.w) < 1e-5f && middle.y == here.y);
            LIBERAFX_CHECK(middle.x > 0.999f);
        }
        LIBERAFX_CHECK(most > 0.8f);
    }
}

// The random values differ from tile to tile and with the seed.
void testValues()
{
    for (const auto& test : kTilings)
    {
        if (test.repeat.x * test.repeat.y < 8) continue;
        auto values = std::vector<float>{};
        auto places = Places{};
        auto changed = 0;
        for (auto i = 0; i < 4000; ++i)
        {
            const auto u = places.next(), v = places.next();
            const auto value = sample(test, u, v).y;
            changed += LiberaTiles({u, v}, test.kind, test.repeat, 10, test.shift, test.turned).y != value;
            if (std::find(values.begin(), values.end(), value) == values.end()) values.push_back(value);
        }
        const auto tiles = static_cast<std::size_t>(test.repeat.x * test.repeat.y) * (test.kind >= 2 ? 2 : 1);
        if (values.size() != tiles) std::fprintf(stderr, "%s: %zu values for %zu tiles\n", test.name, values.size(), tiles);
        LIBERAFX_CHECK(values.size() == tiles && changed == 4000);
    }
}

// Shapes against their corners: the distance to the outline, by its straight sides.
void testShapes()
{
    struct Case final { bool star; float corners, dent; };
    for (const auto& test : {Case{false, 3, 0}, Case{false, 4, 0}, Case{false, 6, 0}, Case{false, 11, 0}, Case{true, 5, 0.4f}, Case{true, 5, 0.1f}, Case{true, 12, 0.7f}})
    {
        const auto size = 0.4f, turn = 0.3f;
        const float2 middle{0.45f, 0.55f};
        auto outline = std::vector<float2>{};
        const auto count = static_cast<int>(test.corners) * (test.star ? 2 : 1);
        for (auto n = 0; n < count; ++n)
        {
            const auto angle = turn + (test.star ? 0 : 3.14159265f * (1 + 1 / test.corners)) + 6.28318531f * static_cast<float>(n) / static_cast<float>(count);
            const auto reach = test.star && n % 2 != 0 ? size * test.dent : size;
            outline.push_back({middle.x + std::sin(angle) * reach, middle.y - std::cos(angle) * reach});
        }
        const auto away = [&](float2 p) {
            auto nearest = 1000.0f;
            auto inside = false;
            for (auto n = std::size_t{}; n < outline.size(); ++n)
            {
                const auto a = outline[n], b = outline[(n + 1) % outline.size()];
                const auto side = b - a, from = p - a;
                nearest = std::min(nearest, length(from - side * saturate(dot(from, side) / dot(side, side))));
                if ((a.y > p.y) != (b.y > p.y) && p.x < side.x * (p.y - a.y) / side.y + a.x) inside = !inside;
            }
            return inside ? nearest : -nearest;
        };
        auto places = Places{};
        for (auto i = 0; i < 20000; ++i)
        {
            const float2 p{places.next(), places.next()};
            const auto got = LiberaShape(p, test.star, middle, size, turn, test.corners, test.dent, 0);
            if (!(std::fabs(got.x * got.y - away(p)) < 2e-5f))
                std::fprintf(stderr, "%g corners%s: %g, expected %g at %g, %g\n", test.corners, test.star ? " of a star" : "", got.x * got.y, away(p), p.x, p.y);
            LIBERAFX_CHECK(std::fabs(got.x * got.y - away(p)) < 2e-5f);
        }
        LIBERAFX_CHECK(std::fabs(LiberaShape(middle, test.star, middle, size, turn, test.corners, test.dent, 0).x - 1) < 1e-4f);
        // Without a turn a polygon stands on a flat side, so another number of corners never tips it over.
        if (!test.star)
        {
            const auto down = size * std::cos(3.14159265f / test.corners), half = size * std::sin(3.14159265f / test.corners);
            for (const auto x : {-0.9f, 0.0f, 0.9f})
                LIBERAFX_CHECK(std::fabs(LiberaShape(middle + float2{x * half, down}, false, middle, size, 0, test.corners, 0, 0).x) < 1e-5f);
        }
        // Rounding cuts the corners off and never adds anything; at the end a circle is left.
        for (auto i = 0; i < 4000; ++i)
        {
            const float2 p{places.next(), places.next()};
            const auto sharp = LiberaShape(p, false, middle, size, turn, test.corners, 0, 0);
            const auto round = LiberaShape(p, false, middle, size, turn, test.corners, 0, 0.5f);
            LIBERAFX_CHECK(round.x * round.y <= sharp.x * sharp.y + 1e-5f);
            const auto circle = LiberaShape(p, false, middle, size, turn, test.corners, 0, 0.999f);
            LIBERAFX_CHECK(std::fabs(circle.x * circle.y - (size * std::cos(3.14159265f / test.corners) - length(p - middle))) < 1e-3f);
        }
    }
}

// Lines: as wide as asked, weaker instead of broken when thinner than a pixel, and their mean when the tiles are too small to see.
void testEdges()
{
    const auto test = kTilings[0];
    const auto line = [&](float u, float v, float width, float softness, float pixel) {
        return LiberaEdge(test.kind, sample(test, u, v), test.repeat, width, softness, {pixel, pixel});
    };
    const auto mean = [&](float width, float pixel) {
        auto places = Places{};
        auto sum = 0.0f, most = 0.0f;
        for (auto i = 0; i < 20000; ++i)
        {
            const auto value = line(places.next(), places.next(), width, 0, pixel);
            LIBERAFX_CHECK(value >= 0 && value <= 1);
            sum += value;
            most = std::max(most, value);
        }
        return float2{sum / 20000.0f, most};
    };
    const auto close = mean(0.1f, 0.0001f);
    LIBERAFX_CHECK(std::fabs(close.x - 0.19f) < 0.01f && close.y == 1); // the rest of a tile is 0.9 x 0.9 of it
    for (const auto pixel : {0.002f, 0.01f, 0.03f, 0.06f}) LIBERAFX_CHECK(std::fabs(mean(0.1f, pixel).x - close.x) < 0.06f);
    LIBERAFX_CHECK(mean(0.01f, 0.01f).y < 0.5f);
    const auto far = mean(0.1f, 0.5f);
    LIBERAFX_CHECK(std::fabs(far.x - 0.19f) < 0.001f && std::fabs(far.y - 0.19f) < 0.001f);
    LIBERAFX_CHECK(mean(0, 0.01f).y == 0);
    // A filled shape is 1 in the middle, 0 outside, and one half on the edge.
    const auto fill = [](float x) { return LiberaEdge(5, {x, 0.2f, 0, 0}, {1, 1}, 0, 0, {0.01f, 0.01f}); };
    LIBERAFX_CHECK(fill(1) == 1 && fill(-1) == 0 && std::fabs(fill(0) - 0.5f) < 1e-5f);
    const auto outline = [](float x) { return LiberaEdge(4, {x, 0.2f, 0, 0}, {1, 1}, 0.2f, 0, {0.001f, 0.001f}); };
    LIBERAFX_CHECK(outline(0) == 1 && outline(0.15f) == 1 && outline(-0.15f) == 1 && outline(0.3f) == 0 && outline(-0.3f) == 0);
}

void testPolar()
{
    const auto at = [](float u, float v, float turn = 0) { return LiberaPolar({u, v}, {0.5f, 0.5f}, turn, 2); };
    LIBERAFX_CHECK(std::fabs(at(0.5f, 0.25f).x) < 1e-6f && std::fabs(at(0.5f, 0.25f).y - 0.5f) < 1e-6f);
    LIBERAFX_CHECK(std::fabs(at(1, 0.5f).x - 0.25f) < 1e-6f && std::fabs(at(0.5f, 1).x - 0.5f) < 1e-6f && std::fabs(at(0, 0.5f).x - 0.75f) < 1e-6f);
    LIBERAFX_CHECK(std::fabs(at(1, 0.5f, 0.5f).x - 0.75f) < 1e-6f && at(0.5f, 0.5f).x == 0 && at(0.5f, 0.5f).y == 0);
}

auto direction(float2 uv) -> float3
{
    const auto around = 6.2831853f * uv.x, up = 3.14159265f * uv.y;
    return {std::sin(up) * std::cos(around), -std::cos(up), std::sin(up) * std::sin(around)};
}
auto apart(float2 a, float2 b) -> float { return length(direction(a) - direction(b)); }

// The cells of a sphere: 10 n n + 2 of them, 12 smaller and the others of nearly one size, and one middle and one value for each.
void testSphere()
{
    struct Cell final { float2 middle; int places = 0; };
    for (const auto parts : {1, 2, 3, 6})
    {
        auto cells = std::map<float, Cell>{};
        auto places = Places{};
        const auto count = parts == 6 ? 400000 : 60000;
        const auto size = 1.1071487f / static_cast<float>(parts);
        for (auto i = 0; i < count; ++i)
        {
            const auto uv = float2{places.next(), std::acos(1 - 2 * places.next()) / 3.14159265f};
            const auto row = LiberaSphereTiles(uv, static_cast<float>(parts), 9);
            const auto middle = float2{row.z, row.w};
            LIBERAFX_CHECK(row.x >= 0 && row.x <= 1 && row.y >= 0 && row.y < 1);
            LIBERAFX_CHECK(row.w >= 0 && row.w <= 1 && std::fabs(row.z - uv.x) <= 0.50001f);
            auto& cell = cells[row.y];
            if (cell.places++ == 0) cell.middle = middle;
            LIBERAFX_CHECK(apart(cell.middle, middle) < 0.002f); // one value, one middle, from whichever face it is reached
            LIBERAFX_CHECK(apart(uv, middle) < size * 0.72f);    // and the place is near it
            // The next turn around the sphere is the same.
            const auto next = LiberaSphereTiles({uv.x + 1, uv.y}, static_cast<float>(parts), 9);
            LIBERAFX_CHECK(row.x < 0.01f || (next.y == row.y && std::fabs(next.z - row.z - 1) < 0.0001f && std::fabs(next.x - row.x) < 0.001f));
        }
        LIBERAFX_CHECK(static_cast<int>(cells.size()) == 10 * parts * parts + 2);
        auto sizes = std::vector<int>{};
        for (const auto& [value, cell] : cells)
        {
            sizes.push_back(cell.places);
            const auto row = LiberaSphereTiles(cell.middle, static_cast<float>(parts), 9);
            LIBERAFX_CHECK(row.y == value && row.x > 0.99f);
        }
        std::sort(sizes.begin(), sizes.end());
        if (parts > 1) LIBERAFX_CHECK(sizes[12] > sizes.back() * 0.7f && sizes[0] > sizes.back() * 0.5f);
    }
    // Over the line between two cells the distance falls to 0 and rises again: nothing jumps, not at the faces, the seam or the poles.
    for (auto line = 0; line < 200; ++line)
    {
        const auto step = 0.0004f, v = (static_cast<float>(line) + 0.5f) / 200;
        auto before = LiberaSphereTiles({0, v}, 3, 9);
        const auto turn = step / std::max(std::sin(3.14159265f * v), 0.02f);
        for (auto u = turn; u < 1.1f; u += turn)
        {
            const auto row = LiberaSphereTiles({u, v}, 3, 9);
            LIBERAFX_CHECK(std::fabs(row.x - before.x) < 0.03f && (row.y == before.y || std::max(row.x, before.x) < 0.03f));
            before = row;
        }
    }
    // Lines keep their width in pixels: near a pole a step in u is short, and a pixel that is large is a mean.
    const auto edge = [](float2 pixel) { return LiberaEdge(6, {0.5f, 0.2f, 0, 0.02f}, {15, 1}, 0.08f, 0, pixel); };
    LIBERAFX_CHECK(edge({0.001f, 0.001f}) == 0 && edge({0.05f, 0.001f}) == 0 && edge({0.001f, 0.2f}) > 0.05f);
}

void testSpherePolar()
{
    // On a small part of the equator it is the flat one, once u and v are of one length.
    auto places = Places{};
    for (auto i = 0; i < 2000; ++i)
    {
        const auto x = (places.next() - 0.5f) * 0.02f, y = (places.next() - 0.5f) * 0.02f;
        const auto flat = LiberaPolar({0.5f + x, 0.5f + y}, {0.5f, 0.5f}, 0.1f, 1);
        const auto ball = LiberaSpherePolar({0.3f + x * 0.5f, 0.5f + y}, {0.3f, 0.5f}, 0.1f, 1, false);
        const auto turn = std::fabs(flat.x - ball.x);
        LIBERAFX_CHECK(std::fabs(flat.y - ball.y) < 0.0001f && (flat.y < 0.002f || std::min(turn, 1 - turn) < 0.002f));
    }
    // Along the surface: the opposite side is 1, over the seam and over a pole too, and the same both ways.
    const auto far = [](float2 a, float2 b) { return LiberaSpherePolar(a, b, 0, 1, false).y; };
    LIBERAFX_CHECK(std::fabs(far({0.1f, 0.3f}, {0.6f, 0.7f}) - 1) < 0.001f && std::fabs(far({0.98f, 0.5f}, {0.03f, 0.5f}) - 0.1f) < 0.0001f);
    LIBERAFX_CHECK(std::fabs(far({0.2f, 0.95f}, {0.7f, 0.95f}) - 0.1f) < 0.0001f && far({0.4f, 0.2f}, {0.4f, 0.2f}) < 0.0005f);
    for (auto i = 0; i < 2000; ++i)
    {
        const auto a = float2{places.next(), places.next()}, b = float2{places.next(), places.next()};
        LIBERAFX_CHECK(std::fabs(far(a, b) - far(b, a)) < 0.001f && std::fabs(2 * std::sin(far(a, b) * 1.5707963f) - apart(a, b)) < 0.002f);
        const auto at = LiberaSpherePolar(a, b, 0, 1, true);
        LIBERAFX_CHECK(std::fabs(length(at - float2{0.5f, 0.5f}) - far(a, b)) < 0.001f);
    }
}

// Every kind (rows of the sheet) with each of its outputs, then shapes, then what a few more nodes make of them.
auto writeSheet(const char* path) -> int
{
    constexpr auto tile = 256, gap = 8, columns = 5, side = tile + gap;
    const float2 pixel{1.0f / tile, 1.0f / tile};
    const auto grey = [](float value) { return float3{value, value, value}; };
    using Picture = std::function<float3(float2)>;
    auto pictures = std::vector<Picture>{};
    for (const auto& test : {Tiling{"", 0, {7, 8}}, Tiling{"", 1, {4, 8}}, Tiling{"", 2, {7, 8}}, Tiling{"", 3, {7, 4}}})
    {
        const auto at = [=](float2 uv) { return sample(test, uv.x, uv.y); };
        pictures.push_back([=](float2 uv) { return grey(LiberaEdge(test.kind, at(uv), test.repeat, 0.08f, 0.04f, pixel)); });
        pictures.push_back([=](float2 uv) { return grey(at(uv).x); });
        pictures.push_back([=](float2 uv) { return grey(at(uv).y); });
        pictures.push_back([=](float2 uv) { return float3{saturate(at(uv).z), saturate(at(uv).w), 0}; });
        pictures.push_back([=](float2 uv) {
            const auto row = at(uv);
            const auto up = test.kind == 0 || test.kind == 2 ? 0.75f : 1.0f;
            return float3{saturate((uv.x - row.z) * test.repeat.x + 0.5f), saturate((uv.y - row.w) * test.repeat.y * up + 0.5f), 0};
        });
    }
    struct Form final { bool star; float corners, dent, roundness; };
    const Form forms[] = {{false, 3, 1, 0}, {false, 6, 1, 0}, {false, 4, 1, 0.5f}, {true, 5, 0.45f, 0}, {true, 8, 0.6f, 0.4f}};
    const auto shape = [](const Form& form, float2 uv) { return LiberaShape(uv, form.star, {0.5f, 0.5f}, 0.42f, 0, form.corners, form.dent, form.roundness); };
    for (const auto& form : forms) pictures.push_back([=](float2 uv) { return grey(LiberaEdge(5, shape(form, uv), {1, 1}, 0, 0, pixel)); });
    for (const auto& form : forms) pictures.push_back([=](float2 uv) { return grey(LiberaEdge(4, shape(form, uv), {1, 1}, 0.06f, 0.04f, pixel)); });
    // A shield: lines, brighter tiles near a hit, tiles that flicker apart. A glow around a star. Spikes from Polar UV.
    const auto shield = Tiling{"", 0, {12, 14}};
    pictures.push_back([=](float2 uv) {
        const auto row = sample(shield, uv.x, uv.y);
        const auto line = LiberaEdge(0, row, shield.repeat, 0.06f, 0.25f, pixel);
        const auto away = length(float2{row.z - 0.62f, row.w - 0.4f});
        const auto wave = std::exp(-std::pow((away - 0.24f) * 14, 2.0f)), light = 0.12f + 0.25f * row.y * row.y + 1.3f * wave;
        const auto glow = line * (0.35f + light) + light * 0.35f;
        return float3{saturate(glow * 0.35f), saturate(glow * 0.8f), saturate(glow * 1.5f)};
    });
    pictures.push_back([=](float2 uv) {
        const auto row = sample(Tiling{"", 1, {5, 10}}, uv.x, uv.y);
        const auto stone = saturate(row.x * 5 - 0.4f) * (0.55f + 0.45f * row.y);
        return float3{0.10f + stone * 0.72f, 0.09f + stone * 0.36f, 0.08f + stone * 0.24f};
    });
    pictures.push_back([=](float2 uv) {
        const auto row = sample(Tiling{"", 2, {8, 10}}, uv.x, uv.y);
        const auto t = saturate(row.y * 0.8f + row.w * 0.3f) * (0.75f + 0.25f * row.x);
        return float3{t * 0.95f, 0.15f + t * 0.45f, 0.45f + t * 0.35f};
    });
    pictures.push_back([=](float2 uv) {
        const auto row = LiberaShape(uv, true, {0.5f, 0.5f}, 0.3f, 0, 5, 0.45f, 0.15f);
        const auto fill = LiberaEdge(5, row, {1, 1}, 0, 0.2f, pixel), glow = std::exp(std::min(row.x, 0.0f) * 3.5f);
        return float3{saturate(fill + glow * 0.95f), saturate(fill * 0.95f + glow * 0.55f), saturate(fill * 0.7f + glow * 0.12f)};
    });
    pictures.push_back([=](float2 uv) {
        const auto polar = LiberaPolar(uv, {0.5f, 0.5f}, 0, 2);
        const auto sector = std::floor(polar.x * 22);
        const auto reach = 0.3f + 0.65f * LiberaNoiseWhite({sector, 0.5f}, {22, 1}, 5), across = 1 - std::fabs((polar.x * 22 - sector) * 2 - 1);
        const auto spike = saturate((across - polar.y / reach) * 2.5f), core = std::exp(-polar.y * polar.y * 14);
        return float3{saturate(spike * 1.2f + core), saturate(spike * 0.75f + core), saturate(spike * 0.25f + core)};
    });
    const auto rows = (static_cast<int>(pictures.size()) + columns - 1) / columns, width = side * columns, height = side * rows;
    auto image = std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 3, 40);
    for (auto n = 0; n < static_cast<int>(pictures.size()); ++n)
        for (auto y = 0; y < tile; ++y)
            for (auto x = 0; x < tile; ++x)
            {
                const auto colour = pictures[static_cast<std::size_t>(n)]({(x + 0.5f) / tile, (y + 0.5f) / tile});
                auto* to = image.data() + (static_cast<std::size_t>(n / columns * side + y) * width + n % columns * side + x) * 3;
                to[0] = static_cast<std::uint8_t>(colour.x * 255 + 0.5f);
                to[1] = static_cast<std::uint8_t>(colour.y * 255 + 0.5f);
                to[2] = static_cast<std::uint8_t>(colour.z * 255 + 0.5f);
            }
    auto* file = std::fopen(path, "wb");
    if (!file) return 1;
    std::fprintf(file, "P6\n%d %d\n255\n", width, height);
    const auto written = std::fwrite(image.data(), 1, image.size(), file);
    return std::fclose(file) == 0 && written == image.size() ? 0 : 1;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && std::string_view{argv[1]} == "--sheet") return writeSheet(argv[2]);
    testTiling();
    testDistance();
    testValues();
    testShapes();
    testEdges();
    testPolar();
    testSphere();
    testSpherePolar();
    std::puts("Pixel tile tests passed.");
    return 0;
}
