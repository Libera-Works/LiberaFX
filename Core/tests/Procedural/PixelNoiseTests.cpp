// The noises of the image nodes (#357, docs/design/procedural-textures-2.md section 3), compiled as C++ from the shader
// source Core/Shared/Shaders/Procedural/PixelNoise.lsl. With "--sheet file.pgm" it writes a picture of every kind.
#include "../../Source/Math/LbFloatPolicy.h"
#include "../../Source/Gpu/LbLslCpp.h"
#include "../TestCheck.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <vector>

namespace liberafx::gpu_reference
{
#define LIBERA_DECLARATIONS
#define LIBERA_LOOP
#include "LiberaMath.lsl.inl"
#include "Random.lsl.inl"
#include "PixelNoise.lsl.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_LOOP
} // namespace liberafx::gpu_reference

namespace
{
using namespace liberafx::gpu_reference;

struct Case final
{
    const char* name;
    uint kind, metric, octaves;
};
constexpr Case kCases[] = {
    {"White", 0, 0, 1}, {"Value", 1, 0, 1}, {"Perlin", 2, 0, 1}, {"Simplex", 3, 0, 1},
    {"Worley F1", 4, 0, 1}, {"Worley F1 Manhattan", 4, 1, 1}, {"Worley F1 Chebyshev", 4, 2, 1},
    {"Worley F2", 5, 0, 1}, {"Worley F2 Manhattan", 5, 1, 1}, {"Worley F2 Chebyshev", 5, 2, 1},
    {"Worley F2 - F1", 6, 0, 1}, {"Worley F2 - F1 Manhattan", 6, 1, 1}, {"Worley F2 - F1 Chebyshev", 6, 2, 1},
    {"Voronoi borders", 7, 0, 1}, {"Gabor", 8, 0, 1},
    {"fBm, 1 octave", 9, 0, 1}, {"fBm", 9, 0, 6}, {"Turbulence, 1 octave", 10, 0, 1}, {"Turbulence", 10, 0, 6},
    {"Ridged multifractal, 1 octave", 11, 0, 1}, {"Ridged multifractal", 11, 0, 6},
};

auto sample(const Case& test, float u, float v, float2 scale, uint seed = 1) -> float4
{ return LiberaNoise({u, v}, test.kind, scale, seed, test.metric, test.octaves, 0.5f, {0.6f, 2.0f, 0.25f}); }

// Places on a grid of 1/4096, so that u + 1 is the same place in the next picture and not a rounded one.
struct Places final
{
    std::uint32_t state = 1;
    auto next() -> float
    {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 20u) / 4096.0f;
    }
};

auto sameBits(float a, float b) -> bool { return asuint(a) == asuint(b); }

// Both edges: the next picture to each side has the same bits, for every kind, scale and stretch.
void testTiling()
{
    const float2 scales[] = {{1, 1}, {2, 2}, {3, 3}, {7, 7}, {16, 16}, {8, 2}, {3, 7}, {7, 3}, {1, 16}, {16, 1}};
    const float2 moves[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    for (const auto& test : kCases)
        for (const auto& scale : scales)
        {
            auto places = Places{};
            for (auto i = 0; i < 4000; ++i)
            {
                const auto u = places.next(), v = places.next();
                const auto here = sample(test, u, v, scale);
                for (const auto& move : moves)
                {
                    const auto there = sample(test, u + move.x, v + move.y, scale);
                    if (!sameBits(here.x, there.x) || !sameBits(here.y, there.y))
                        std::fprintf(stderr, "%s, scale %g x %g: a seam at %g, %g\n", test.name, scale.x, scale.y, u, v);
                    LIBERAFX_CHECK(sameBits(here.x, there.x) && sameBits(here.y, there.y));
                    const auto cells = test.kind >= 4 && test.kind <= 7;
                    LIBERAFX_CHECK(!cells || (std::fabs(there.z - here.z - move.x) < 1e-6f && std::fabs(there.w - here.w - move.y) < 1e-6f));
                }
            }
        }
}

// The noises that must have no jump: a small move changes the value a little, also at cell borders and picture edges.
void testContinuity()
{
    for (const auto& test : kCases)
    {
        if (test.kind == 0) continue;
        auto places = Places{};
        for (auto i = 0; i < 40000; ++i)
        {
            // Every other place is just left of a cell border (scale 8), where a jump would be.
            const auto u = i % 2 != 0 ? std::floor(places.next() * 8 + 1) / 8 - 1e-6f : places.next();
            const auto v = places.next();
            const auto a = sample(test, u, v, {8, 8}).x, b = sample(test, u + 2e-6f, v, {8, 8}).x;
            if (!(std::fabs(a - b) < 0.004f)) std::fprintf(stderr, "%s: a jump of %g at %g, %g\n", test.name, a - b, u, v);
            LIBERAFX_CHECK(std::fabs(a - b) < 0.004f);
        }
    }
}

// The rings searched on demand find what a search of 11 x 11 cells finds.
void testCells()
{
    auto places = Places{};
    for (auto i = 0; i < 100000; ++i)
        for (auto metric = 0u; metric < 3u; ++metric)
        {
            const auto p = float2{places.next() * 64 + 1.0f / 8192, places.next() * 64 + 1.0f / 8192}, period = float2{64, 64};
            const auto cell = floor(p), f = p - cell;
            auto offsets = std::vector<float2>{};
            for (auto y = -5; y <= 5; ++y)
                for (auto x = -5; x <= 5; ++x)
                {
                    const auto place = float2(static_cast<float>(x), static_cast<float>(y));
                    offsets.push_back(place + LiberaNoisePair(LiberaNoiseHash(cell + place, period, 5)) - f);
                }
            std::sort(offsets.begin(), offsets.end(), [&](const float2& a, const float2& b)
                { return LiberaNoiseDistance(a, metric) < LiberaNoiseDistance(b, metric); });
            const auto first = LiberaNoiseDistance(offsets[0], metric), second = LiberaNoiseDistance(offsets[1], metric);
            LIBERAFX_CHECK(LiberaNoiseCells(p, period, 5, metric, 0).x == first);
            LIBERAFX_CHECK(LiberaNoiseCells(p, period, 5, metric, 1).x == second);
            LIBERAFX_CHECK(LiberaNoiseCells(p, period, 5, metric, 2).x == second - first);
            if (metric != 0) continue;
            auto border = 1000.0f;
            for (auto k = std::size_t{1}; k < offsets.size(); ++k)
            {
                const auto between = offsets[k] - offsets[0];
                border = min(border, dot(offsets[k] + offsets[0], between) * 0.5f / std::sqrt(dot(between, between)));
            }
            LIBERAFX_CHECK(LiberaNoiseCells(p, period, 5, 0, 3).x == border);
        }
}

// The results stay in 0 to 1 and use the range; another seed gives another picture.
void testRange()
{
    for (const auto& test : kCases)
    {
        auto places = Places{};
        auto low = 1.0f, high = 0.0f;
        auto sum = 0.0, clipped = 0.0, changed = 0.0;
        constexpr auto count = 20000;
        for (auto i = 0; i < count; ++i)
        {
            const auto u = places.next(), v = places.next();
            const auto value = sample(test, u, v, {16, 16}).x;
            LIBERAFX_CHECK(value >= 0 && value <= 1);
            low = std::min(low, value);
            high = std::max(high, value);
            sum += value;
            clipped += value == 0 || value == 1;
            changed += value != sample(test, u, v, {16, 16}, 2).x;
        }
        std::printf("%-30s %.2f to %.2f, mean %.2f, clipped %.2f%%\n", test.name, low, high, sum / count, 100 * clipped / count);
        LIBERAFX_CHECK(high - low > 0.6f && clipped < count * 0.03 && changed > count * 0.9);
        const auto centred = test.kind <= 3 || test.kind == 8 || test.kind == 9;
        LIBERAFX_CHECK(!centred || std::fabs(sum / count - 0.5) < 0.03);
    }
}

// The same bits from every compiler and processor: a sum over the bits of each kind, recorded once
// (print them with "--bits" after a wanted change of the noises).
void testBits(bool print)
{
    constexpr std::uint32_t expected[std::size(kCases)] = {
        0xd33ceb25u, 0x28aaf2bdu, 0xeaa6bcc1u, 0x03b50461u, 0x54a1f27cu, 0x235a1d48u, 0x3cc78521u,
        0x53cc6ebau, 0xfcde23e8u, 0x7575e7a1u, 0x58e3d0e1u, 0x60cff708u, 0x29d4b621u, 0x310d2c31u,
        0x9d3c82f1u, 0xbef97549u, 0x944dca45u, 0x6f755e3du, 0xdecbbfa9u, 0x5e30ab61u, 0x8881a045u};
    for (auto k = std::size_t{}; k < std::size(kCases); ++k)
    {
        auto places = Places{};
        auto bits = 2166136261u;
        for (auto i = 0; i < 4000; ++i)
        {
            const auto u = places.next(), v = places.next();
            const auto value = sample(kCases[k], u, v, i % 2 != 0 ? float2{7, 7} : float2{8, 3}, i % 5u);
            for (const auto lane : {value.x, value.y, value.z, value.w}) bits = (bits ^ asuint(lane)) * 16777619u;
        }
        if (print) std::printf("0x%08xu, ", bits);
        else LIBERAFX_CHECK(bits == expected[k]);
    }
    if (print) std::printf("\n");
}

// Each kind as 2 x 2 tiles in the order of kCases, then Voronoi cells and the stretched fBm.
auto writeSheet(const char* path) -> int
{
    constexpr auto tile = 160, gap = 8, columns = 6;
    constexpr auto pictures = static_cast<int>(std::size(kCases)) + 3, rows = (pictures + columns - 1) / columns;
    constexpr auto side = tile * 2 + gap, width = side * columns, height = side * rows;
    auto image = std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height, 0);
    for (auto n = 0; n < pictures; ++n)
        for (auto y = 0; y < tile * 2; ++y)
            for (auto x = 0; x < tile * 2; ++x)
            {
                const auto extra = n - static_cast<int>(std::size(kCases));
                const auto& test = extra < 0 ? kCases[n] : extra == 0 ? kCases[4] : extra == 1 ? kCases[16] : kCases[20];
                const auto scale = extra > 0 ? float2{8, 2} : test.kind == 0 ? float2{40, 40} : test.kind >= 9 ? float2{4, 4} : float2{6, 6};
                const auto value = sample(test, (x + 0.5f) / tile, (y + 0.5f) / tile, scale);
                image[static_cast<std::size_t>(n / columns * side + y) * width + n % columns * side + x] =
                    static_cast<std::uint8_t>((extra == 0 ? value.y : value.x) * 255.0f + 0.5f);
            }
    auto* file = std::fopen(path, "wb");
    if (!file) return 1;
    std::fprintf(file, "P5\n%d %d\n255\n", width, height);
    const auto written = std::fwrite(image.data(), 1, image.size(), file);
    return std::fclose(file) == 0 && written == image.size() ? 0 : 1;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && std::string_view{argv[1]} == "--sheet") return writeSheet(argv[2]);
    if (argc == 2 && std::string_view{argv[1]} == "--bits") return testBits(true), 0;
    testTiling();
    testContinuity();
    testCells();
    testRange();
    testBits(false);
    std::puts("Pixel noise tests passed.");
    return 0;
}
