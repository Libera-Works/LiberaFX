// #166 CPU noise nodes: the GPU formulas (values recorded from the GPU noise of GradientNoise.lsl),
// determinism, the curl magnitude, domain guards and registration as built-in nodes.
#include "../../Source/Fields/LbFieldNoise.h"
#include "../../Source/Math/LbNoiseNodes.h"
#include "../Vm/CustomInvocationFixture.h"
#include "../TestCheck.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>
#include <cmath>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace liberafx::noise_node_tests
{
using Inputs = std::array<double, 16>;
using Outputs = std::array<double, 4>;
namespace noise = world_field::noise;

auto node(unsigned id) -> const CustomNodeDescriptor&
{
    for (const auto& entry : noise_node_detail::noiseNodeDescriptors())
        if (entry.typeId[15] == id) return entry;
    std::abort();
}

auto evaluate(unsigned id, const Inputs& inputs, Outputs& outputs) -> Result
{
    outputs = {};
    return runtime_test_fixture::invokeCustom(node(id), inputs, outputs);
}

auto input(double x, double y, double z, double seed, double octaves = 3, double gain = 0.5) -> Inputs
{
    auto values = Inputs{};
    values[0] = x;
    values[1] = y;
    values[2] = z;
    values[4] = seed;
    values[8] = octaves;
    values[12] = gain;
    return values;
}

void near(double actual, double expected, const char* what)
{
    // Float math in a different order (fused multiply-add) may move the last bits.
    if (std::abs(actual - expected) > 2e-6)
    {
        std::fprintf(stderr, "%s: actual=%.9g expected=%.9g\n", what, actual, expected);
        LIBERAFX_CHECK(false);
    }
}

void runGpuValues()
{
    struct Case
    {
        double x, y, z, seed;
        double gradient, fbm, turbulence, curl[3];
    };
    // GpuNoise.GradientNoise3D / Fbm / Turbulence / CurlNoise (3 octaves, gain 0.5) at these points.
    const Case cases[] = {
        {0.25, 0.5, 0.75, 0, 0.034800053, 0.1270286, 0.1270286, {-0.3112898, -0.21742518, 0.0568806}},
        {-3.7, 1.25, 9.5, 17, 0.042408403, 0.0035752484, 0.094272435, {-0.0018362359, -0.01873473, -0.2706971}},
        {12.3, -0.6, -4.1, 4000000000.0, -0.085104965, 0.07733709, 0.17507134, {-0.66124403, 0.32955033, -0.16566439}}};
    for (const auto& c : cases)
    {
        auto out = Outputs{};
        LIBERAFX_CHECK(evaluate(1, input(c.x, c.y, c.z, c.seed), out) == Result::Ok);
        near(out[0], c.gradient, "gradient");
        LIBERAFX_CHECK(evaluate(2, input(c.x, c.y, c.z, c.seed), out) == Result::Ok);
        near(out[0], c.fbm, "fbm");
        LIBERAFX_CHECK(evaluate(3, input(c.x, c.y, c.z, c.seed), out) == Result::Ok);
        near(out[0], c.turbulence, "turbulence");
        LIBERAFX_CHECK(evaluate(4, input(c.x, c.y, c.z, c.seed), out) == Result::Ok);
        for (auto lane = 0; lane < 3; ++lane) near(out[lane], c.curl[lane], "curl");
        // Deterministic: the same inputs give the same bits.
        auto again = Outputs{};
        LIBERAFX_CHECK(evaluate(4, input(c.x, c.y, c.z, c.seed), again) == Result::Ok && again == out);
    }
}

void runCurlMagnitude()
{
    // RMS length about 0.5 whatever the octaves and gain; no long vectors.
    auto state = 17u;
    auto next = [&state] {
        state = noise::hash(state + 0x9e3779b9u);
        return static_cast<float>(state) / 4294967296.0f * 20.0f - 10.0f;
    };
    for (const auto gain : {0.3f, 0.5f, 1.0f})
        for (auto octaves = 1; octaves <= 8; ++octaves)
        {
            auto sum = 0.0, longest = 0.0;
            const auto count = 3000;
            for (auto i = 0; i < count; ++i)
            {
                const auto c = noise::curl({next(), next(), next()}, 3, octaves, gain);
                const auto length = std::sqrt(double(c[0]) * c[0] + double(c[1]) * c[1] + double(c[2]) * c[2]);
                sum += length * length;
                longest = std::max(longest, length);
            }
            const auto rms = std::sqrt(sum / count);
            if (!(rms > 0.44 && rms < 0.54 && longest < 1.8))
                std::fprintf(stderr, "curl octaves %d gain %g: rms %g max %g\n", octaves, gain, rms, longest);
            LIBERAFX_CHECK(rms > 0.44 && rms < 0.54 && longest < 1.8);
        }
}

// #270: curl walks the lattice once for its three FBMs. It must give the bits of the three separate fbmDerivative
// calls it replaced, for every octave count, gain, seed and sign of the coordinates.
void runCurlMatchesSeparateFbm()
{
    const auto reference = [](const noise::Float3& p, std::uint32_t seed, std::int32_t octaves, float gain) -> noise::Float3 {
        if (!noise::fractalDomain(p, octaves, gain)) return {0, 0, 0};
        const auto dx = noise::fbmDerivative(p, noise::hash(seed ^ 0xa511e9b3u), octaves, gain);
        const auto dy = noise::fbmDerivative(p, noise::hash(seed ^ 0x63d83595u), octaves, gain);
        const auto dz = noise::fbmDerivative(p, noise::hash(seed ^ 0xb8d4c729u), octaves, gain);
        auto weight = 0.0f, frequencyWeight = 0.0f, amplitude = 1.0f, frequency = 1.0f;
        for (auto octave = 0; octave < octaves; ++octave)
        {
            weight += amplitude;
            frequencyWeight += amplitude * frequency * amplitude * frequency;
            amplitude *= gain;
            frequency *= 2.0f;
        }
        const auto scale = 0.4f * weight / std::sqrt(frequencyWeight);
        return {(dz[2] - dy[3]) * scale, (dx[3] - dz[1]) * scale, (dy[1] - dx[2]) * scale};
    };
    auto state = 270u;
    auto next = [&state](float range) {
        state = noise::hash(state + 0x9e3779b9u);
        return static_cast<float>(state) / 4294967296.0f * 2.0f * range - range;
    };
    for (auto i = 0; i < 20000; ++i)
    {
        const auto range = i % 3 == 0 ? 4.0f : i % 3 == 1 ? 300.0f : 4000.0f;
        const noise::Float3 p{next(range), next(range), next(range)};
        const auto octaves = 1 + i % 8;
        const auto gain = i % 5 == 0 ? 1.0f : i % 5 == 1 ? 0.0f : (next(1.0f) + 1.0f) * 0.5f;
        const auto seed = state;
        const auto a = noise::curl(p, seed, octaves, gain), b = reference(p, seed, octaves, gain);
        LIBERAFX_CHECK(std::memcmp(a.data(), b.data(), sizeof(a)) == 0);
    }
}

void runGuards()
{
    auto out = Outputs{};
    // Octaves outside 1..8 or not whole, and a gain outside 0..1, give 0 (as the GPU).
    for (const auto octaves : {0.0, 9.0, 2.5, -1.0})
    {
        LIBERAFX_CHECK(evaluate(4, input(0.3, 0.2, 0.1, 1, octaves), out) == Result::Ok);
        LIBERAFX_CHECK(out[0] == 0 && out[1] == 0 && out[2] == 0);
    }
    LIBERAFX_CHECK(evaluate(2, input(0.3, 0.2, 0.1, 1, 3, 1.5), out) == Result::Ok && out[0] == 0);
    // Outside the coordinate domain: 0.
    LIBERAFX_CHECK(evaluate(1, input(2000000, 0, 0, 1), out) == Result::Ok && out[0] == 0);
    // #581: another seed than a whole number 0..4294967295 is the nearest one; an input that is not finite gives 0.
    for (const auto& [seed, nearest] : {std::pair{1.5, 1.0}, std::pair{-1.0, 0.0}})
    {
        LIBERAFX_CHECK(evaluate(1, input(0.3, 0.2, 0.1, seed), out) == Result::ValueReplaced);
        const auto replaced = out[0];
        LIBERAFX_CHECK(evaluate(1, input(0.3, 0.2, 0.1, nearest), out) == Result::Ok && out[0] == replaced);
    }
    LIBERAFX_CHECK(evaluate(3, input(std::nan(""), 0.2, 0.1, 1), out) == Result::NonFinite); // the VM makes 0 of it
    // Turbulence stays in 0..1, Fbm in -1..1.
    for (auto i = 0; i < 200; ++i)
    {
        const auto p = input(i * 0.37 - 30, i * 0.21 + 1, 5 - i * 0.13, i);
        LIBERAFX_CHECK(evaluate(3, p, out) == Result::Ok && out[0] >= 0 && out[0] <= 1);
        LIBERAFX_CHECK(evaluate(2, p, out) == Result::Ok && out[0] >= -1 && out[0] <= 1);
    }
}

void runRegistry()
{
    auto count = std::size_t{};
    const auto* registry = builtinNodes(count);
    for (const auto& entry : noise_node_detail::noiseNodeDescriptors())
    {
        auto found = 0;
        for (auto i = std::size_t{}; i < count; ++i)
        {
            auto same = true;
            for (auto byte = 0; byte < 16; ++byte) same = same && registry[i].typeId[byte] == entry.typeId[byte];
            found += same ? 1 : 0;
        }
        LIBERAFX_CHECK(found == 1);
    }
}
} // namespace liberafx::noise_node_tests

int main()
{
    using namespace liberafx::noise_node_tests;
    runGpuValues();
    runCurlMagnitude();
    runCurlMatchesSeparateFbm();
    runGuards();
    runRegistry();
    std::puts("noise node tests passed");
    return 0;
}
