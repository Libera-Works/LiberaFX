// #270 F-Curve tables (docs/design/vm-speed.md, "F-Curve tables"):
//  - Core's integer round to float (curveLutRoundToFloat) equals the IEEE conversion for every tested uint;
//  - the CurveLut section of Core/Shared/Shaders/GpuShared/GpuInterpreterCore.lsl, compiled here as C++ through a small HLSL shim, gives the same bits
//    as Core's curveLutLookup for 8, 16 and 24 bit tables (packed across word boundaries), at and between samples,
//    before and after the range and for NaN, with and without step markers (a held sample holds to the next one);
//  - the lookup stays inside [bias, bias + levels * 256 * unit] and reads the sample values at the samples' steps.
#include "../../Source/Math/LbCurveLut.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

namespace
{
const std::vector<std::uint32_t>* lslWords = nullptr;
}

namespace lfx_lsl
{
using uint = std::uint32_t;
struct float4
{
    float x, y, z, w;
};
inline float asfloat(uint v) { float f; std::memcpy(&f, &v, sizeof f); return f; }
inline uint asuint(float v) { uint u; std::memcpy(&u, &v, sizeof u); return u; }
inline int min(int a, int b) { return a < b ? a : b; }
inline uint min(uint a, uint b) { return a < b ? a : b; }
inline uint LiberaGpuConstantWord(uint k) { return (*lslWords)[k]; }
#include "CurveLut.lsl.inl"
} // namespace lfx_lsl

namespace
{
namespace rt = liberafx::vfx_runtime_detail;
auto failures = 0;

void require(bool condition, const char* what)
{
    if (condition) return;
    if (++failures <= 20) std::printf("FAILED: %s\n", what);
}

auto bitsOf(float value) -> std::uint32_t
{
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

void roundToFloat()
{
    std::mt19937 random(270);
    const std::uint32_t edges[] = {0u, 1u, (1u << 24) - 1u, 1u << 24, (1u << 24) + 1u, (1u << 24) + 2u, (1u << 24) + 3u,
                                   (1u << 25) + 2u, (1u << 25) + 6u, 0x7fffffffu, 0x80000000u, 0xffffff7fu, 0xffffff80u,
                                   0xffffff81u, 0xffffffffu};
    auto check = [](std::uint32_t value) {
        require(bitsOf(rt::curveLutRoundToFloat(value)) == bitsOf(static_cast<float>(value)), "Core rounds like IEEE");
        require(bitsOf(lfx_lsl::LiberaGpuCurveLutRound(value)) == bitsOf(static_cast<float>(value)), "LSL rounds like IEEE");
    };
    for (auto value : edges) check(value);
    for (auto index = 0; index < 1000000; ++index) check(random());
}

// A table of `samples` random levels of `bits` bits, packed as the editor packs them.
// With steps, every third sample (and the second to last) holds.
auto makeTable(std::uint32_t samples, std::uint32_t bits, bool steps, std::mt19937& random, std::vector<std::uint32_t>& words)
    -> rt::CurveLut
{
    words.assign(rt::curveLutWordCount(samples, bits, steps) + 3u, 0u);
    const auto first = 3u; // the pool does not start at word 0 in a packet either
    for (auto index = 0u; index < samples; ++index)
    {
        const auto level = random() & ((1u << bits) - 1u);
        const auto bit = index * bits;
        words[first + bit / 32] |= level << (bit % 32);
        if (bit % 32 + bits > 32) words[first + bit / 32 + 1] |= level >> (32 - bit % 32);
    }
    if (steps)
        for (auto index = 0u; index < samples; ++index)
            if (index % 3u == 1u || index == samples - 2u)
                words[3u + rt::curveLutWordCount(samples, bits) + index / 32u] |= 1u << (index % 32u);
    auto lut = rt::CurveLut{};
    lut.steps = steps;
    lut.timeMin = -0.75f;
    lut.stepsPerSecond = static_cast<float>((samples - 1) * 256) / 2.5f;
    lut.unit = std::ldexp(1.0f, -20);
    lut.bias = -3.125f;
    lut.samples = samples;
    lut.bits = bits;
    lut.words = words.data() + first;
    return lut;
}

void lookupParity()
{
    std::mt19937 random(271);
    for (auto steps : {false, true})
    for (auto bits : {8u, 16u, 24u})
        for (auto samples : {2u, 3u, 17u, 512u})
        {
            auto words = std::vector<std::uint32_t>{};
            const auto lut = makeTable(samples, bits, steps, random, words);
            lslWords = &words;
            const auto header = lfx_lsl::float4{lut.timeMin, lut.stepsPerSecond, lut.unit, lut.bias};
            auto check = [&](float time) {
                const auto core = rt::curveLutLookup(lut, time);
                const auto gpu = lfx_lsl::LiberaGpuCurveLut(time, header, 3u, samples | bits << 16u | (steps ? 1u << 24u : 0u));
                require(bitsOf(core) == bitsOf(gpu), "the LSL lookup gives Core's bits");
                const auto high = lut.bias + rt::curveLutRoundToFloat(((1u << bits) - 1u) * 256u) * lut.unit;
                require(core >= lut.bias && core <= high, "the lookup stays inside the table's range");
            };
            std::uniform_real_distribution<float> times(-1.5f, 2.5f);
            for (auto index = 0; index < 20000; ++index) check(times(random));
            for (auto index = 0u; index < samples; ++index)
            {
                const auto time = lut.timeMin + static_cast<float>(index * 256u) / lut.stepsPerSecond;
                check(time);
                check(std::nextafter(time, 1e30f));
                check(std::nextafter(time, -1e30f));
            }
            check(-1e30f);
            check(1e30f);
            check(std::numeric_limits<float>::infinity());
            check(std::numeric_limits<float>::quiet_NaN());
            if (steps)
                // A holding sample reads its own value up to the next sample, and the next sample at its time.
                for (auto index = 1u; index + 1u < samples; index += 3u)
                {
                    const auto at = [&](std::uint32_t sample) {
                        return lut.bias + rt::curveLutRoundToFloat(rt::curveLutLevel(lut, sample) * 256u) * lut.unit;
                    };
                    const auto next = lut.timeMin + static_cast<float>((index + 1u) * 256u) / lut.stepsPerSecond;
                    const auto before = std::nextafter(next, -1e30f);
                    if (static_cast<std::uint32_t>((before - lut.timeMin) * lut.stepsPerSecond) / 256u == index)
                        require(bitsOf(rt::curveLutLookup(lut, before)) == bitsOf(at(index)), "a step holds up to the next sample");
                    if (static_cast<std::uint32_t>((next - lut.timeMin) * lut.stepsPerSecond) == (index + 1u) * 256u)
                        require(bitsOf(rt::curveLutLookup(lut, next)) == bitsOf(at(index + 1u)), "the step lands on the next sample");
                }
            const auto first = rt::curveLutLevel(lut, 0);
            const auto atFirst = rt::curveLutLookup(lut, std::numeric_limits<float>::quiet_NaN());
            require(bitsOf(atFirst) == bitsOf(lut.bias + rt::curveLutRoundToFloat(first * 256u) * lut.unit),
                    "a NaN time reads the first sample");
        }
}
} // namespace

int main()
{
    roundToFloat();
    lookupParity();
    if (failures != 0)
    {
        std::printf("%d curve table check(s) failed\n", failures);
        return 1;
    }
    std::printf("curve table checks passed\n");
    return 0;
}
