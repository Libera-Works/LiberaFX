// #356: every operation of a pixel program (LbPixelProgram.h) on the CPU, which runs the text of the engines' shaders
// (LbPixelShader.generated.inl), with the results written here by hand.
#include "PixelProgramBuilder.h"
#include "../../Source/Gpu/LbLslCpp.h"
#include "../../Source/Procedural/LbPixelInterpreter.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Procedural/LbPixelProgram.h"
#include "../TestCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <functional>
#include <limits>
#include <set>
#include <vector>

// The two forms of a material's shader, from the one text: with eight registers in variables, and with an array of 32.
#define LIBERA_PIXEL_FORM liberafx::pixel_small
#define LIBERA_PIXEL_ARRAY 0
#include "../../Source/Procedural/LbPixelShaderForm.inl"
#define LIBERA_PIXEL_FORM liberafx::pixel_large
#define LIBERA_PIXEL_ARRAY 32
#include "../../Source/Procedural/LbPixelShaderForm.inl"
// The same text in a view whose light is multiplied by 0.25, as an engine's material defines it (#284).
#undef LIBERA_EXPOSURE
#define LIBERA_EXPOSURE 0.25f
#define LIBERA_PIXEL_FORM liberafx::pixel_dark_view
#define LIBERA_PIXEL_ARRAY 0
#include "../../Source/Procedural/LbPixelShaderForm.inl"

namespace
{
using namespace liberafx::procedural;
using namespace liberafx::pixel_program_test;

struct Place final
{
    float u = 0.25f, v = 0.75f;
    double time = 0;
    LiberaProceduralPixelSampleTexture sampler = nullptr;
    void* context = nullptr;
    const LiberaParticleMaterialValues* particle = nullptr;
    std::vector<float> extra;
};
std::set<std::uint32_t> operationsRun;
// Both forms give the same bits as the program that was checked. The small one has no more than eight registers.
void checkForms(const ProgramBuilder& program, const std::vector<float>& rows, const Place& at, const Row& wanted)
{
    const auto count = static_cast<std::uint32_t>(rows.size() / 4);
    auto registers = std::uint32_t{1};
    for (auto step = std::size_t{}; step < program.header.stepCount; ++step)
    {
        registers = std::max(registers, static_cast<std::uint32_t>(rows[step * 8 + 1]) % liberafx::procedural::kPixelSaturate + 1);
        operationsRun.insert(static_cast<std::uint32_t>(rows[step * 8]));
        // A material's shader does not have it.
        if (static_cast<std::uint32_t>(rows[step * 8]) == static_cast<std::uint32_t>(PixelOperation::Lines)) return;
    }
    const auto check = [&](auto form) {
        auto rgba = Row{};
        LIBERAFX_CHECK(form(program.header, rows.data(), count, at.u, at.v, static_cast<float>(at.time), at.sampler, at.context, at.particle,
            at.extra.data(), static_cast<std::uint32_t>(at.extra.size()), rgba.data()) == LIBERA_OK);
        LIBERAFX_CHECK(std::memcmp(rgba.data(), wanted.data(), sizeof(rgba)) == 0);
    };
    if (registers <= 8) check(liberafx::pixel_small::run);
    if (registers <= 32) check(liberafx::pixel_large::run);
}
auto trySample(ProgramBuilder& program, const Place& at, Row& rgba) -> LiberaResult
{
    const auto rows = program.rows();
    const auto result = libera_procedural_pixel_sample_particle_custom(&program.header, rows.data(), static_cast<std::uint32_t>(rows.size() / 4), at.u, at.v,
        at.time, at.sampler, at.context, at.particle, at.extra.data(), static_cast<std::uint32_t>(at.extra.size()), rgba.data());
    if (result == LIBERA_OK) checkForms(program, rows, at, rgba);
    return result;
}
auto run(ProgramBuilder& program, const Place& at = {}) -> Row
{
    auto rgba = Row{};
    LIBERAFX_CHECK(trySample(program, at, rgba) == LIBERA_OK);
    return rgba;
}
auto usesTime(ProgramBuilder& program) -> bool
{
    const auto rows = program.rows();
    auto time = 0u;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program.header, rows.data(), static_cast<std::uint32_t>(rows.size() / 4), &time) == LIBERA_OK);
    return time != 0;
}
auto near(const Row& a, const Row& b, float tolerance = 1e-5f) -> bool
{
    for (auto lane = std::size_t{}; lane < 4; ++lane)
        if (!(std::fabs(a[lane] - b[lane]) <= tolerance)) return false;
    return true;
}
void expect(const char* what, const Row& got, const Row& wanted, float tolerance = 1e-5f)
{
    if (!near(got, wanted, tolerance))
        std::printf("%s: %g %g %g %g, expected %g %g %g %g\n", what, got[0], got[1], got[2], got[3], wanted[0], wanted[1], wanted[2], wanted[3]);
    LIBERAFX_CHECK(near(got, wanted, tolerance));
}
auto all(float value) -> Row { return {value, value, value, value}; }

// The operations of the shared table: four lanes, one of them without an answer. Round takes a half away from 0, as both VMs do (#395).
void testMaths()
{
    struct Case final
    {
        const char* name;
        std::uint32_t operation;
        int inputs;
        Row result;
    };
    const Row a{4, -2.5f, 0, 0.5f}, b{2, 2, 0, -1}, c{3, 0.5f, 1, 0.25f};
    const Case cases[] = {
        {"Add", 3, 2, {6, -0.5f, 0, -0.5f}}, {"Sub", 4, 2, {2, -4.5f, 0, 1.5f}}, {"Mul", 5, 2, {8, -5, 0, -0.5f}},
        {"Div", 6, 2, {2, -1.25f, 0, -0.5f}}, {"Sin", 7, 1, {std::sin(4.0f), std::sin(-2.5f), 0, std::sin(0.5f)}},
        {"Cos", 8, 1, {std::cos(4.0f), std::cos(2.5f), 1, std::cos(0.5f)}}, {"Clamp", 9, 3, {3, 0.5f, 0, 0.25f}},
        {"Min", 10, 2, {2, -2.5f, 0, -1}}, {"Max", 11, 2, {4, 2, 0, 0.5f}}, {"Abs", 19, 1, {4, 2.5f, 0, 0.5f}},
        {"Floor", 20, 1, {4, -3, 0, 0}}, {"Ceil", 21, 1, {4, -2, 0, 1}}, {"Round", 22, 1, {4, -3, 0, 1}},
        {"Frac", 23, 1, {0, 0.5f, 0, 0.5f}}, {"Mod", 24, 2, {0, -0.5f, 0, 0.5f}}, {"Sign", 25, 1, {1, -1, 0, 1}},
        {"Pow", 26, 2, {16, 6.25f, 1, 2}}, {"Sqrt", 27, 1, {2, 0, 0, std::sqrt(0.5f)}},
        {"Exp", 28, 1, {std::exp(4.0f), std::exp(-2.5f), 1, std::exp(0.5f)}}, {"Log", 29, 1, {std::log(4.0f), 0, 0, std::log(0.5f)}},
        {"Lerp", 30, 3, {-2, -0.25f, 0, 0.125f}}, {"Smoothstep", 31, 3, {0.5f, 0.740741f, 0, 0.074074f}},
        {"Saturate", 36, 1, {1, 0, 0, 0.5f}}, {"Greater Than", 42, 2, {1, 0, 0, 1}}, {"Less Than", 43, 2, {0, 1, 0, 0}},
    };
    for (const auto& item : cases)
    {
        auto program = ProgramBuilder{};
        const auto x = program.value(a[0], a[1], a[2], a[3]), y = program.value(b[0], b[1], b[2], b[3]), z = program.value(c[0], c[1], c[2], c[3]);
        program.step(item.operation, 0, x, item.inputs > 1 ? y : kLbNone, item.inputs > 2 ? z : kLbNone);
        expect(item.name, run(program), item.result, 1e-4f);
    }
}

void testCoordinates()
{
    struct Case final
    {
        const char* name;
        PixelOperation operation;
        std::vector<Row> values; // the inputs b, c and d
        Row result;
        std::uint32_t variant = 0;
        double time = 0;
    };
    const Case cases[] = {
        {"Transform UV", PixelOperation::TransformUv, {{2, 1, 0.1f, 0}, {90, 0.5f, 0.5f, 0}}, {0.35f, 0, 0, 1}},
        {"Move UV along an angle", PixelOperation::MoveUv, {{1, 9, 9, 9}, {0.4f, 90, 0.5f, 0}, {0.5f, 9, 9, 9}}, {0.25f, 0.85f, 0, 1}},
        {"Move UV by two lanes", PixelOperation::MoveUv, {{1, 0, 9, 9}, {0.4f, 90, 0.5f, 0}, {1, 9, 9, 9}}, {0.45f, 0.55f, 0, 1}, 1},
        {"Scroll UV", PixelOperation::ScrollUv, {{2, -1, 4, 0}}, {0.75f, 0.5f, 0, 1}, 0, 9},
        {"Scroll UV without seconds", PixelOperation::ScrollUv, {{2, -1, 0, 0}}, {0.25f, 0.75f, 0, 1}, 0, 9},
        {"Flipbook UV", PixelOperation::FlipbookUv, {{5.9f}, {2, 2, 1, 1}}, {0.125f, 0.875f, 0, 1}},
        {"Flipbook UV, last cell", PixelOperation::FlipbookUv, {{50}, {4, 2, 0, 0}}, {0.8125f, 0.875f, 0, 1}},
        {"Linear", PixelOperation::Linear, {{2, 1, 0.5f, 0}}, all(1.75f)},
        {"Radial", PixelOperation::Radial, {{0.25f, 0.5f, 2, 0}}, all(0.5f)},
        {"Ring", PixelOperation::Ring, {{0.25f, 0.25f, 0.5f, 0.1f}, {0.1f}}, all(1)},
        {"Ring's soft edge", PixelOperation::Ring, {{0.25f, 0.25f, 0.3f, 0.1f}, {0.2f}}, all(0.5f)},
        {"Stripes", PixelOperation::Stripes, {{1, 0, 0, 0}}, all(1)},
        {"Checker", PixelOperation::Checker, {{8, 4, 0, 0}}, all(1)},
        {"Distortion Ring", PixelOperation::DistortionRing, {{std::sqrt(0.5f), 0.2f, 1, 0}}, {-std::sqrt(0.5f), std::sqrt(0.5f), 0, 0}},
    };
    for (const auto& item : cases)
    {
        auto program = ProgramBuilder{};
        std::int32_t inputs[3]{kLbNone, kLbNone, kLbNone};
        for (auto n = std::size_t{}; n < item.values.size(); ++n)
            inputs[n] = program.value(item.values[n][0], item.values[n][1], item.values[n][2], item.values[n][3]);
        program.step(item.operation, 1, 0, inputs[0], inputs[1], inputs[2], 0, item.variant);
        auto at = Place{};
        at.time = item.time;
        expect(item.name, run(program, at), item.result);
        LIBERAFX_CHECK(usesTime(program) == (item.time != 0 && item.values[0][2] != 0));
    }
    auto program = ProgramBuilder{};
    program.header.resolution = 64;
    expect("Pixel Size", run(program.step(PixelOperation::PixelSize, 0)), {1.0f / 64, 1.0f / 64, 0, 0});
    auto at = Place{};
    at.time = 2.5;
    expect("Time", run(program.step(PixelOperation::Time, 0), at), all(2.5f));
    LIBERAFX_CHECK(usesTime(program));
}

// The noises have tests of their own (PixelNoiseTests.cpp): here only that every number arrives.
void testNoises()
{
    const auto noise = [](std::uint32_t variant, Row scale, Row shape, float u = 0.3f) {
        auto program = ProgramBuilder{};
        const auto b = program.value(scale[0], scale[1], scale[2], scale[3]), c = program.value(shape[0], shape[1], shape[2], shape[3]);
        program.step(PixelOperation::Noise, 1, 0, b, c, program.value(30, 4, 0), 0, variant);
        auto result = Row{}; // four places
        for (auto n = std::size_t{}; n < 4; ++n)
        {
            auto at = Place{};
            at.u = u + 0.17f * static_cast<float>(n);
            result[n] = run(program, at)[0];
        }
        return result;
    };
    const Row scale{4, 4, 7, 3}, shape{3, 0.5f, 0, 0};
    // Recorded once: what the sampler must give for each kind (0 White to 11 Ridged). PixelNoiseTests.cpp has the noises' own bits.
    constexpr Row wanted[12] = {
        Row{0.378073f, 0.378073f, 0.713639f, 0.190725f}, Row{0.397509f, 0.708834f, 0.393916f, 0.173115f},
        Row{0.597917f, 0.442768f, 0.513210f, 0.586487f}, Row{0.281478f, 0.705873f, 0.517348f, 0.111248f},
        Row{0.392603f, 0.609794f, 0.477258f, 0.219579f}, Row{0.321327f, 0.545870f, 0.608658f, 0.373344f},
        Row{0.035833f, 0.118032f, 0.334287f, 0.278214f}, Row{0.036273f, 0.223544f, 0.419857f, 0.349235f},
        Row{0.552074f, 0.612777f, 0.442673f, 0.129562f}, Row{0.537105f, 0.431201f, 0.401610f, 0.813276f},
        Row{0.288870f, 0.103182f, 0.186680f, 0.447536f}, Row{0.632954f, 0.869467f, 0.739862f, 0.405551f},
    };
    for (auto variant = 0u; variant < 12; ++variant)
    {
        const auto value = noise(variant, scale, shape);
        LIBERAFX_CHECK(near(value, wanted[variant], 1e-5f));
        for (const auto one : value) LIBERAFX_CHECK(one >= 0 && one <= 1);
        LIBERAFX_CHECK(noise(variant, {5, 4, 7, 3}, shape) != value && noise(variant, {4, 4, 8, 3}, shape) != value);
        LIBERAFX_CHECK(noise(variant, {4, 4, 7, 4}, shape) != value && noise(variant, scale, {3, 0.5f, 0, 0.25f}) != value);
        LIBERAFX_CHECK(noise(variant, {4.4f, 3.6f, 7, 3}, shape) == value); // a wired scale is rounded
        if (variant >= 9) LIBERAFX_CHECK(noise(variant, scale, {4, 0.5f, 0, 0}) != value && noise(variant, scale, {3, 0.6f, 0, 0}) != value);
        if (variant >= 4 && variant <= 6) LIBERAFX_CHECK(noise(variant, scale, {3, 0.5f, 1, 0}) != value);
        LIBERAFX_CHECK(near(noise(variant, scale, shape, 1.3f), value, 1e-4f));
    }
    // Curl is at right angles to the slope of fBm.
    auto program = ProgramBuilder{};
    program.step(PixelOperation::Curl, 0, 0, program.value(4, 4, 7, 3), program.value(3, 0.5f, 0, 0));
    const auto flow = run(program);
    LIBERAFX_CHECK(flow[2] == 0 && flow[3] == 1 && std::fabs(flow[0]) + std::fabs(flow[1]) > 0.01f);
}

// What the operations read; the numbers themselves are PixelTileTests.cpp's.
void testTiles()
{
    const auto tiles = [](std::uint32_t variant, Row repeat, Row more, float u = 0.27f, float v = 0.61f) {
        auto program = ProgramBuilder{};
        const auto b = program.value(repeat[0], repeat[1], repeat[2], repeat[3]);
        program.step(PixelOperation::Tiles, 1, 0, b, program.value(more[0], more[1], more[2], more[3]), kLbNone, 0, variant);
        program.header.output = 1;
        auto at = Place{};
        at.u = u;
        at.v = v;
        const auto result = run(program, at);
        // A line of these tiles is a number from 0 to 1 in all lanes.
        program.step(PixelOperation::Edge, 1, 1, b, program.value(0.3f, 0.2f), kLbNone, 0, variant);
        const auto line = run(program, at);
        LIBERAFX_CHECK(line[0] >= 0 && line[0] <= 1 && line == all(line[0]));
        return result;
    };
    for (auto variant = 0u; variant < 4; ++variant)
    {
        const auto value = tiles(variant, {5, 6, 7, 3}, {0.5f, 0, 0, 0});
        LIBERAFX_CHECK(tiles(variant, {5.4f, 5.6f, 7, 3}, {0.5f, 0, 0, 0}) == value); // a wired scale is rounded
        LIBERAFX_CHECK(tiles(variant, {6, 6, 7, 3}, {0.5f, 0, 0, 0}) != value && tiles(variant, {5, 6, 7, 3}, {0.5f, 1, 0, 0}) != value);
        for (const auto& other : {tiles(variant, {5, 6, 8, 3}, {0.5f, 0, 0, 0}), tiles(variant, {5, 6, 7, 4}, {0.5f, 0, 0, 0}), tiles(variant, {5, 6, 7, 3}, {0.5f, 0, 0, 0.25f})})
            LIBERAFX_CHECK(other[1] != value[1] && other[0] == value[0] && other[2] == value[2] && other[3] == value[3]); // a seed only changes the values
    }
    LIBERAFX_CHECK(tiles(1, {5, 6, 7, 3}, {0.25f, 0, 0, 0})[2] != tiles(1, {5, 6, 7, 3}, {0.5f, 0, 0, 0})[2]);

    const auto shape = [](std::uint32_t variant, Row form, std::uint32_t edge, float u, float v) {
        auto program = ProgramBuilder{};
        program.step(PixelOperation::Shape, 1, 0, program.value(0.5f, 0.5f, 0.4f, 0), program.value(form[0], form[1], form[2]), kLbNone, 0, variant);
        if (edge != 0) program.step(PixelOperation::Edge, 1, 1, program.value(1, 1), program.value(0.3f, 0), kLbNone, 0, edge);
        program.header.output = 1;
        auto at = Place{};
        at.u = u;
        at.v = v;
        return run(program, at);
    };
    const auto reach = 0.4f * std::sqrt(0.5f); // a square stands on its side
    expect("the middle of a square", shape(0, {4, 1, 0}, 0, 0.5f, 0.5f), {1, reach, 0, 0});
    expect("half way out", shape(0, {4, 1, 0}, 0, 0.5f + reach / 2, 0.5f), {0.5f, reach, 0, 0}, 1e-4f);
    expect("outside", shape(0, {4, 1, 0}, 0, 0.5f + reach * 1.5f, 0.5f), {-0.5f, reach, 0, 0}, 1e-4f);
    expect("filled", shape(0, {4, 1, 0}, 5, 0.6f, 0.5f), all(1));
    expect("not filled", shape(0, {4, 1, 0}, 5, 0.9f, 0.5f), all(0));
    expect("its outline", shape(0, {4, 1, 0}, 4, 0.5f + reach, 0.5f), all(1));
    LIBERAFX_CHECK(shape(1, {4, 0.3f, 0}, 0, 0.5f + 0.15f, 0.5f + 0.15f)[0] < 0); // a star's tips point up, down and to the sides

    auto polar = ProgramBuilder{};
    polar.step(PixelOperation::PolarUv, 0, 0, polar.value(0.25f, 0.25f), polar.value(4, 90));
    expect("Polar UV", run(polar), {0.25f, 2, 0, 1});

    // On a sphere: hexagons whose number across is wired and rounded to five times a whole number, and their lines; the distance along the surface.
    LIBERAFX_CHECK(tiles(4, {15, 1, 7, 3}, {0, 0, 0, 0}) == tiles(4, {16.4f, 9, 7, 3}, {0, 0, 0, 0}));
    LIBERAFX_CHECK(tiles(4, {15, 1, 7, 3}, {0, 0, 0, 0})[1] != tiles(4, {15, 1, 8, 3}, {0, 0, 0, 0})[1]);
    const auto ball = [](float scale, std::uint32_t variant) {
        auto program = ProgramBuilder{};
        program.step(PixelOperation::PolarUv, 0, 0, program.value(0.5f, 0.5f), program.value(scale, 0), kLbNone, 0, variant);
        program.header.output = 0;
        auto at = Place{};
        at.u = 0.75f;
        at.v = 0.5f;
        return run(program, at);
    };
    expect("a quarter around the ball", ball(1, 1), {0.25f, 0.5f, 0, 1}, 1e-4f);
    expect("and its place", ball(1, 2), {1, 0.5f, 0, 1}, 1e-4f);
}

void testColours()
{
    auto ramp = [](float position, std::uint32_t variant) {
        auto program = ProgramBuilder{};
        const auto table = program.table({{5, 0, 0, 0}, {0.1f, 0.3f, 0.5f, 0.5f}, {0.9f, 0, 0, 0}, {1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}, {0, 0, 0, 0}});
        program.step(PixelOperation::ColorRamp, 0, program.value(position), kLbNone, kLbNone, kLbNone, table, variant);
        return run(program);
    };
    expect("before the first key", ramp(-3, 0), {1, 0, 0, 1});
    expect("between two keys", ramp(0.15f, 0), {0.75f, 0.25f, 0, 1});
    expect("smooth", ramp(0.15f, 1), {0.84375f, 0.15625f, 0, 1});
    expect("step", ramp(0.29f, 2), {1, 0, 0, 1});
    expect("two keys at one place", ramp(0.5f, 0), {1, 1, 1, 1});
    expect("in the next row", ramp(0.7f, 0), all(0.5f));
    expect("after the last key", ramp(2, 1), all(0));

    // Five samples from 1 to 3, the fourth holding its value: 0, 0.25, 0.5, 0.75 (held), 1.
    auto curve = [](Row position, float repeat) {
        auto program = ProgramBuilder{};
        const auto table = program.table({{1, 512, 1.0f / (65535 * 256), 0.125f}, {5, 2, repeat, 0}, {0, 16384, 32768, 49152 + 65536}, {65535, 0, 0, 0}});
        program.step(PixelOperation::Curve, 0, program.value(position[0], position[1], position[2], position[3]), kLbNone, kLbNone, kLbNone, table);
        return run(program);
    };
    expect("a curve on four lanes", curve({1.25f, 2, 2.9f, 0}, 0), {0.25f, 0.625f, 0.875f, 0.125f}, 1e-4f);
    expect("a curve's end", curve({3, 9, 1, 1}, 0), {1.125f, 1.125f, 0.125f, 0.125f});
    expect("a repeating curve", curve({3, 3.25f, 0, 5.5f}, 1), {0.125f, 0.25f, 0.625f, 0.375f}, 1e-4f);

    auto program = ProgramBuilder{};
    const auto a = program.value(0.1f, 0.2f, 0.3f, 0.4f), b = program.value(0.5f, 0.6f, 0.7f, 0.8f);
    expect("Swizzle", run(program.step(PixelOperation::Swizzle, 0, a, program.value(3, 2, 1, 1))), {0.4f, 0.3f, 0.2f, 0.2f});
    expect("Compose", run(program.step(PixelOperation::Compose, 0, a, b)), {0.1f, 0.5f, 0, 0});
    expect("Compose of four", run(program.step(PixelOperation::Compose, 0, a, b, b, a)), {0.1f, 0.5f, 0.5f, 0.1f});
    expect("Alpha Mask", run(program.step(PixelOperation::AlphaMask, 0, a, b)), {0.1f, 0.2f, 0.3f, 0.2f});
    expect("Output Channels", run(program.step(PixelOperation::OutputChannels, 0, a, kLbNone, b, a, program.table({{2, -1, 0, 3}, {9, 8, 7, 6}}))),
        {0.3f, 8, 0.5f, 0.4f});
    const auto one = program.value(1), none = program.value(0);
    const auto s = 1 / std::sqrt(4 + 4 + 1.0f);
    expect("Normal From Heights", run(program.step(PixelOperation::NormalFromHeights, 0, none, one, one, none, program.table({{2, 0, 0, 0}}))),
        {-s + 0.5f, s + 0.5f, s * 0.5f + 0.5f, 1});
    expect("Normal From Heights, flipped", run(program.step(PixelOperation::NormalFromHeights, 0, none, one, one, none, program.table({{2, 1, 0, 0}}))),
        {-s + 0.5f, -s + 0.5f, s * 0.5f + 0.5f, 1});
}

void testParticle()
{
    auto particle = LiberaParticleMaterialValues{};
    for (auto n = 0; n < 4; ++n)
    {
        particle.standard[n] = 1.0f + static_cast<float>(n);
        particle.color[n] = 11.0f + static_cast<float>(n);
    }
    for (auto n = 0; n < 16; ++n) particle.custom[n] = 100.0f + static_cast<float>(n);
    auto at = Place{};
    at.particle = &particle;
    auto program = ProgramBuilder{};
    const auto read = [&](std::uint32_t variant) { return run(program.step(PixelOperation::Particle, 0, kLbNone, kLbNone, kLbNone, kLbNone, 0, variant), at); };
    expect("Particle", read(0), {1, 2, 3, 4});
    expect("Particle's colour", read(1), {11, 12, 13, 14});
    expect("LOD fade", read(2), {1, 1, 0, 0});
    LIBERAFX_CHECK(!usesTime(program));

    const auto param = [&](Row how, Row sources, Row kinds, std::uint32_t rowsNeeded) {
        auto own = ProgramBuilder{};
        own.step(PixelOperation::ParticleParam, 0, kLbNone, kLbNone, kLbNone, kLbNone, own.table({how, sources, kinds}));
        const auto rows = own.rows();
        LIBERAFX_CHECK(libera_procedural_pixel_particle_rows(&own.header, rows.data(), static_cast<std::uint32_t>(rows.size() / 4)) == rowsNeeded);
        return run(own, at);
    };
    expect("a Custom block", param({1, 1, 3, 0}, {}, {}, 2), {105, 106, 107, 0});
    expect("one number of a block", param({2, 3, 1, 0}, {}, {}, 2), all(111));
    expect("nothing", param({0, 0, 4, 2}, {}, {}, 0), all(0));
    expect("linked standard values", param({0, 0, 2, 1}, {1, 3, 9, 9}, {}, 1), {2, 4, 0, 0});
    expect("a linked colour", param({0, 0, 1, 1}, {5, 9, 9, 9}, {}, 0), all(12));
    expect("linked Custom values", param({0, 0, 2, 1}, {15, 8, 0, 0}, {}, 2), {107, 100, 0, 0});
    // Values past the sixteen: floats, and whole numbers as their bits.
    const auto minusSeven = std::int32_t{-7};
    at.extra = {0.75f, 0.0f};
    std::memcpy(&at.extra[1], &minusSeven, sizeof(minusSeven));
    expect("extra values", param({0, 0, 3, 1}, {24, 25, 26, 0}, {0, 1, 0, 0}, 2), {0.75f, -7, 0, 0});
    at.extra.clear();
    at.particle = nullptr;
    expect("no particle", param({1, 1, 3, 0}, {}, {}, 2), all(0));

    // Without an engine nothing fades.
    program = ProgramBuilder{};
    expect("Depth Fade", run(program.step(PixelOperation::DepthFade, 0, kLbNone, program.value(0.5f))), all(1));
    expect("Camera Fade", run(program.step(PixelOperation::CameraFade, 0, kLbNone, program.value(0.2f, 0.5f))), all(1));
    // The ball of the preview: its middle faces the camera, and at 0.8 of its radius the height is 0.6.
    const auto fresnel = [&](float x, float y, float exponent, std::uint32_t variant) {
        program = ProgramBuilder{};
        auto place = Place{};
        place.u = x;
        place.v = y;
        return run(program.step(PixelOperation::Fresnel, 0, kLbNone, program.value(exponent), kLbNone, kLbNone, 0, variant), place);
    };
    expect("Fresnel in the middle", fresnel(0.5f, 0.5f, 3, 0), all(0));
    expect("Fresnel, exponent 1", fresnel(0.9f, 0.5f, 1, 0), all(0.4f));
    expect("Fresnel, exponent 2", fresnel(0.5f, 0.1f, 2, 0), all(0.16f));
    expect("Fresnel, inverted", fresnel(0.9f, 0.5f, 2, 1), all(0.84f));
    expect("Fresnel beside the ball", fresnel(0.01f, 0.01f, 2, 0), all(0));
    // The same ball in LIBERA's axes: X right, Y up, Z away from the one who looks (#490).
    const auto surfaceNormal = [&](float x, float y, std::uint32_t space = 0) {
        program = ProgramBuilder{};
        auto place = Place{};
        place.u = x;
        place.v = y;
        return run(program.step(PixelOperation::SurfaceNormal, 0, kLbNone, kLbNone, kLbNone, kLbNone, 0, space), place);
    };
    expect("Surface Normal in the middle", surfaceNormal(0.5f, 0.5f), {0, 0, -1, 1});
    expect("Surface Normal on the right", surfaceNormal(0.9f, 0.5f), {0.8f, 0, -0.6f, 1});
    expect("Surface Normal at the top", surfaceNormal(0.5f, 0.1f), {0, 0.8f, -0.6f, 1});
    expect("Surface Normal of the camera in the middle", surfaceNormal(0.5f, 0.5f, 1), {0, 0, 1, 1});
    expect("Surface Normal of the camera on the right", surfaceNormal(0.9f, 0.5f, 1), {0.8f, 0, 0.6f, 1});
    expect("Surface Normal beside the ball", surfaceNormal(0.01f, 0.01f), {0, 0, 0, 1});
    // What the Normal slot says (#490): a picture along U and V, or a direction in the world.
    const auto bend = [&](float x, float y, const Row& slot, std::uint32_t kind, PixelOperation reader = PixelOperation::BendNormal, std::uint32_t variant = 0) {
        program = ProgramBuilder{};
        auto place = Place{};
        place.u = x;
        place.v = y;
        program.step(PixelOperation::BendNormal, 1, program.value(slot[0], slot[1], slot[2], slot[3]), kLbNone, kLbNone, kLbNone, 0, kind);
        if (reader == PixelOperation::BendNormal) return run(program, place);
        const auto second = reader == PixelOperation::Fresnel ? program.value(1) : kLbNone;
        return run(program.step(reader, 0, 1, second, kLbNone, kLbNone, 0, variant), place);
    };
    expect("A flat picture", bend(0.9f, 0.5f, {0.5f, 0.5f, 1, 1}, 0), {0.8f, 0, -0.6f, 1});
    expect("Red leans along U", bend(0.5f, 0.5f, {1, 0.5f, 0.5f, 1}, 0), {1, 0, 0, 1});
    expect("Green leans along V, down in the picture", bend(0.5f, 0.5f, {0.5f, 1, 0.5f, 1}, 0), {0, -1, 0, 1});
    expect("Red on a slope", bend(0.9f, 0.5f, {0.8f, 0.5f, 0.9f, 1}, 0), {1, 0, 0, 1});
    expect("Past the rim it stops at the rim", bend(0.9f, 0.5f, {1, 0.5f, 0.5f, 1}, 0), {1, 0, 0, 1});
    expect("A direction in the world", bend(0.5f, 0.5f, {0, 3, 0, 1}, 1), {0, 1, 0, 1});
    expect("A direction straight away from the camera", bend(0.5f, 0.5f, {0, 0, 1, 1}, 1), {0, 0, -1, 1});
    expect("No direction", bend(0.9f, 0.5f, {0, 0, 0, 1}, 1), {0.8f, 0, -0.6f, 1});
    expect("A bump beside the ball", bend(0.01f, 0.01f, {1, 0.5f, 0.5f, 1}, 0), {0, 0, 0, 1});
    expect("Fresnel sees the bend", bend(0.5f, 0.5f, {0.8f, 0, -0.6f, 1}, 1, PixelOperation::Fresnel), all(0.4f));
    expect("Fresnel beside the ball, bent", bend(0.01f, 0.01f, {1, 0.5f, 0.5f, 1}, 0, PixelOperation::Fresnel), all(0));
    expect("Surface Normal sees the bend", bend(0.5f, 0.5f, {0.8f, 0, -0.6f, 1}, 1, PixelOperation::SurfaceNormal), {0.8f, 0, -0.6f, 1});
    expect("Surface Normal sees the bend, camera", bend(0.5f, 0.5f, {0.8f, 0, -0.6f, 1}, 1, PixelOperation::SurfaceNormal, 1), {0.8f, 0, 0.6f, 1});
    program = ProgramBuilder{};
    expect("Sprite Time", run(program.step(PixelOperation::SpriteTime, 0)), all(0));
}

// #284: light x lerp(1, 1 / exposure, strength), the strength within 0 and 1; the opacity stays. Core has no exposure.
void testExposure()
{
    const struct { float strength; Row dark; } cases[] = {
        {0, {1, 2, 3, 0.5f}}, {1, {4, 8, 12, 0.5f}}, {0.5f, {2.5f, 5, 7.5f, 0.5f}}, {7, {4, 8, 12, 0.5f}}, {-1, {1, 2, 3, 0.5f}}};
    for (const auto& item : cases)
    {
        auto program = ProgramBuilder{};
        program.step(PixelOperation::ExposureCompensation, 0, program.value(1, 2, 3, 0.5f), program.value(item.strength));
        expect("Exposure Compensation without an exposure", run(program), {1, 2, 3, 0.5f});
        const auto rows = program.rows();
        auto rgba = Row{};
        LIBERAFX_CHECK(liberafx::pixel_dark_view::run(program.header, rows.data(), static_cast<std::uint32_t>(rows.size() / 4), 0, 0, 0,
            nullptr, nullptr, nullptr, nullptr, 0, rgba.data()) == LIBERA_OK);
        expect("Exposure Compensation in a dark view", rgba, item.dark);
    }
}

struct Seen final
{
    unsigned slot = 99, calls = 0;
    float u = -1, v = -1;
    LiberaResult result = LIBERA_OK;
    float texel[4]{0.5f, 1.5f, 2.5f, 3.5f};
};
auto LIBERA_INTEROP_CALL picture(void* context, std::uint32_t slot, float u, float v, float rgba[4]) -> LiberaResult
{
    auto& seen = *static_cast<Seen*>(context);
    seen.slot = slot;
    ++seen.calls;
    seen.u = u;
    seen.v = v;
    std::copy_n(seen.texel, 4, rgba);
    return seen.result;
}
void testPictures()
{
    auto seen = Seen{};
    auto at = Place{1.25f, 0.5f};
    at.sampler = picture;
    at.context = &seen;
    auto program = ProgramBuilder{};
    const auto slot = program.value(3);
    expect("Texture Sample", run(program.step(PixelOperation::TextureSample, 1, 0, slot), at), {0.5f, 1.5f, 2.5f, 3.5f});
    LIBERAFX_CHECK(seen.slot == 3 && seen.u == 1.25f && seen.v == 0.5f && seen.calls == 3);
    // #423: beside the slot is how it is read. 1: a place outside stops at the edge. 2: a normal map, whose green points down; 4: up.
    const auto reads = [&](float how, float x, float y) {
        auto one = ProgramBuilder{};
        seen.texel[0] = x;
        seen.texel[1] = y;
        return run(one.step(PixelOperation::TextureSample, 1, 0, one.value(3, how)), at);
    };
    reads(1, 0, 0);
    LIBERAFX_CHECK(seen.u == 1 && seen.v == 0.5f);
    expect("Normal map", reads(2, 0.8f, 0.5f), {0.8f, 0.5f, 0.9f, 1});
    expect("Normal map, green down", reads(2, 0.5f, 0.9f), {0.5f, 0.9f, 0.8f, 1});
    expect("Normal map, green up", reads(6, 0.5f, 0.9f), {0.5f, 0.1f, 0.8f, 1});
    expect("A white picture is no direction", reads(6, 1, 1), {0.5f, 0.5f, 1, 1});
    seen.result = LIBERA_NON_FINITE;
    auto rgba = Row{};
    LIBERAFX_CHECK(trySample(program, at, rgba) == LIBERA_NON_FINITE);
    at.sampler = nullptr;
    LIBERAFX_CHECK(trySample(program, at, rgba) == LIBERA_INVALID_ARGUMENT);
    // Without sprite data a cell is the whole texture.
    seen = {};
    at.sampler = picture;
    auto sprite = ProgramBuilder{};
    run(sprite.step(PixelOperation::SpriteFlipbook, 1, 0, sprite.value(2)), at);
    LIBERAFX_CHECK(seen.slot == 2 && seen.u == 1 && seen.v == 0.5f && seen.calls == 3);
    expect("Sprite Flipbook UV", run(sprite.step(PixelOperation::SpriteFlipbookUv, 1, 0, kLbNone, kLbNone, kLbNone, 0, 1), at), {1, 0.5f, 0, 1});
}

// A result is finite and fits half floats; the program's result may be a constant row, or the UV of a program without steps.
void testResults()
{
    auto program = ProgramBuilder{};
    const auto large = program.value(1e30f, -1e30f, 1, 0);
    expect("limited", run(program.step(3, 0, large, large)), {65504, -65504, 2, 0});
    expect("not finite", run(program.step(5, 0, large, large)), all(0));
    program.header.output = large;
    LIBERAFX_CHECK(run(program)[0] == 1e30f);
    auto empty = ProgramBuilder{};
    expect("the UV", run(empty), {0.25f, 0.75f, 0, 1});
    auto rgba = Row{};
    for (const auto bad : {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
        LIBERAFX_CHECK(trySample(empty, {bad, 0}, rgba) == LIBERA_INVALID_ARGUMENT);
    // 500 steps in two registers.
    auto sum = ProgramBuilder{};
    const auto one = sum.value(1, 2, 3, 4);
    sum.step(3, 1, one, one);
    for (auto n = 0; n < 498; ++n) sum.step(3, 1, 1, one);
    expect("500 steps", run(sum), {500, 1000, 1500, 2000});
}

// The interpreter bounds its own loop: a shader has no check before it, and a constant that nobody set must not cost the device.
void testStepBound()
{
    auto program = ProgramBuilder{};
    for (auto n = 0u; n < kPixelMaximumSteps; ++n) program.step(3, 1, 0, 0);
    const auto rows = program.rows();
    const auto count = static_cast<std::uint32_t>(rows.size() / 4);
    const auto unchecked = [&](std::uint32_t steps, std::int32_t output) {
        auto header = program.header;
        header.stepCount = steps;
        header.output = output;
        auto rgba = Row{9, 9, 9, 9};
        LIBERAFX_CHECK(liberafx::procedural_pixel_detail::interpret(header, rows.data(), count, 0.25f, 0.75f, 0, nullptr, nullptr, nullptr, nullptr, 0,
            rgba.data()) == LIBERA_OK);
        return rgba;
    };
    expect("no step", unchecked(0, 0), {0.25f, 0.75f, 0, 1});
    expect("the most steps", unchecked(kPixelMaximumSteps, 1), {0.5f, 1.5f, 0, 2});
    for (const auto steps : {kPixelMaximumSteps + 1, 0x7fffffffu, 0xffffffffu}) // the last one: an unset count less one
    {
        expect("too many steps", unchecked(steps, 1), all(0));
        auto header = program.header;
        header.stepCount = steps;
        LIBERAFX_CHECK(libera_procedural_pixel_validate(&header, rows.data(), count, nullptr) != LIBERA_OK);
    }
}

// What an engine asks once about a program: its operations, and how many lines of a texture it draws at once.
void testQuestions()
{
    auto program = ProgramBuilder{};
    program.step(PixelOperation::Particle, 0, kLbNone, kLbNone, kLbNone, kLbNone, 0, 2);
    auto rows = program.rows();
    const auto has = [&](PixelOperation operation, std::uint32_t variant) {
        return libera_procedural_pixel_has_operation(&program.header, rows.data(), static_cast<std::uint32_t>(rows.size() / 4),
            static_cast<std::uint32_t>(operation), variant) != 0;
    };
    LIBERAFX_CHECK(has(PixelOperation::Particle, 2) && has(PixelOperation::Particle, 0xffffffffu));
    LIBERAFX_CHECK(!has(PixelOperation::Particle, 0) && !has(PixelOperation::DepthFade, 0xffffffffu));

    const auto lines = [](ProgramBuilder& bake, std::uint32_t resolution) {
        bake.header.resolution = resolution;
        const auto all = bake.rows();
        return libera_procedural_pixel_bake_lines(&bake.header, all.data(), static_cast<std::uint32_t>(all.size() / 4));
    };
    auto small = ProgramBuilder{};
    small.step(3, 0, 0, 0);
    LIBERAFX_CHECK(lines(small, 16) == 16 && lines(small, 1024) == 1024);
    auto large = ProgramBuilder{};
    const auto one = large.value(1);
    for (auto n = 0; n < 999; ++n) large.step(3, 0, 0, one);
    LIBERAFX_CHECK(lines(large, 1024) == 128 && lines(large, 8192) == 16);
    // Octaves cost, and a number of octaves that is computed counts as the largest.
    const auto noise = [&](bool wired) {
        auto fbm = ProgramBuilder{};
        const auto scale = fbm.value(8, 8), shape = fbm.value(1, 0.5f);
        for (auto n = 0; n < 100; ++n) fbm.step(PixelOperation::Noise, 1, 0, scale, wired ? 0 : shape, kLbNone, 0, 9);
        return lines(fbm, 8192);
    };
    LIBERAFX_CHECK(noise(false) == 80 && noise(true) == 8);
    LIBERAFX_CHECK(libera_procedural_pixel_bake_lines(&large.header, nullptr, 0) == 0);
}

// The distance to lines (#405), with tables written by hand: one piece from (0.25, 0.5) to (0.75, 0.5), in one cell.
void testLines()
{
    const auto picture = [](Row left, Row right, Row how, std::uint32_t variant, Row head = {1, 0.25f, 1, 1}, Row cell = {0, 1, 0, 0}, float entry = 1) {
        auto program = ProgramBuilder{};
        program.header.kind = LIBERA_PROCEDURAL_KIND_TEXTURE;
        program.step(PixelOperation::Lines, 1, 0, kLbNone, kLbNone, kLbNone, program.table({head, cell, {entry, 0, 0, 0}, left, right, how}), variant);
        return program;
    };
    // Sharp: a bar 0.2 wide, open at both ends, in set 1; outside, the distance grows twice as fast at its end as at its start.
    auto bar = picture({0.25f, 0.4f, 0.75f, 0.4f}, {0.25f, 0.6f, 0.75f, 0.6f}, {1, 2, 3, 1}, 0);
    expect("inside", run(bar, {0.5f, 0.45f}), {-0.25f, 0.05f, -0.25f, -0.25f});
    expect("near an open end", run(bar, {0.27f, 0.5f}), {-0.25f, 0.02f, -0.25f, -0.25f});
    expect("on the edge", run(bar, {0.5f, 0.4f}), {-0.25f, 0, -0.25f, -0.25f});
    expect("above the middle", run(bar, {0.5f, 0.3f}), {-0.25f, -0.15f, -0.25f, -0.25f});
    expect("beyond the end", run(bar, {0.85f, 0.5f}), {-0.25f, -0.2f, -0.25f, -0.25f});
    expect("beyond the reach", run(bar, {0.5f, 0.95f}), all(-0.25f));
    expect("beside the picture", run(bar, {1.25f, 0.5f}), all(-0.25f));
    // Its ends belong to neighbours: they are no edge.
    auto part = picture({0.25f, 0.4f, 0.75f, 0.4f}, {0.25f, 0.6f, 0.75f, 0.6f}, {1, 1, 0, 0}, 0);
    expect("near an end inside a strip", run(part, {0.27f, 0.5f}), {0.1f, -0.25f, -0.25f, -0.25f});
    // A tight corner (#535): a piece that only says what is inside, and one that is only an edge.
    auto body = picture({0.25f, 0.4f, 0.75f, 0.4f}, {0.25f, 0.6f, 0.75f, 0.6f}, {1, 1, 4, 0}, 0);
    expect("inside a piece without edges", run(body, {0.5f, 0.41f}), {0.25f, -0.25f, -0.25f, -0.25f});
    auto edge = picture({0.25f, 0.4f, 0.75f, 0.4f}, {0.25f, 0.4f, 0.75f, 0.4f}, {1, 1, 0, 0}, 0);
    expect("below an edge alone", run(edge, {0.5f, 0.45f}), {-0.05f, -0.25f, -0.25f, -0.25f});
    // Round: a middle line with radii 0.1 and 0; its edge is the line that touches both circles.
    auto drop = picture({0.25f, 0.5f, 0.75f, 0.5f}, {0.1f, 0, 0, 0}, {1, 1, 3, 3}, 1);
    expect("before the thick end", run(drop, {0.1f, 0.5f}), {-0.25f, -0.25f, -0.25f, -0.05f});
    expect("beyond the thin end", run(drop, {0.85f, 0.5f}), {-0.25f, -0.25f, -0.25f, -0.1f});
    expect("in the middle", run(drop, {0.5f, 0.5f}), {-0.25f, -0.25f, -0.25f, 0.05f});
    // One end lies in the other: a disc.
    auto disc = picture({0.5f, 0.5f, 0.55f, 0.5f}, {0.1f, 0.01f, 0, 0}, {1, 1, 3, 0}, 1);
    expect("a disc", run(disc, {0.5f, 0.35f}), {-0.05f, -0.25f, -0.25f, -0.25f});

    // What the shader takes as it is, Core checks before.
    auto rgba = Row{};
    const Row left{0.25f, 0.4f, 0.75f, 0.4f}, right{0.25f, 0.6f, 0.75f, 0.6f}, how{1, 1, 3, 0};
    const auto refused = [&](ProgramBuilder program) { return trySample(program, {}, rgba) == LIBERA_INVALID_ARGUMENT; };
    for (const auto head : {Row{0, 0.25f, 1, 1}, Row{65, 0.25f, 1, 1}, Row{1.5f, 0.25f, 1, 1}, Row{2, 0.25f, 1, 1}, Row{1, 0, 1, 1}, Row{1, 3, 1, 1},
             Row{1, 0.25f, 0, 1}, Row{1, 0.25f, 2, 1}, Row{1, 0.25f, 20000, 1}, Row{1, 0.25f, 1, 5}, Row{1, 0.25f, 1, -1}})
        LIBERAFX_CHECK(refused(picture(left, right, how, 0, head)));
    LIBERAFX_CHECK(refused(picture(left, right, how, 0, {1, 0.25f, 1, 1}, {0, 2, 0, 0})) && refused(picture(left, right, how, 0, {1, 0.25f, 1, 1}, {1, 1, 0, 0})));
    LIBERAFX_CHECK(refused(picture(left, right, how, 0, {1, 0.25f, 1, 1}, {0, 1, 0, 0}, 2)) && refused(picture(left, right, how, 0, {1, 0.25f, 1, 1}, {0, 1, 0, 0}, 0.5f)));
    LIBERAFX_CHECK(refused(picture(left, right, {-1, 1, 3, 0}, 0)) && refused(picture(left, right, {1, 1, 5, 0}, 0)) && refused(picture(left, right, {1, 1, 3, 4}, 0)));
    LIBERAFX_CHECK(refused(picture(left, {-0.1f, 0, 0, 0}, how, 1)) && refused(picture(left, right, how, 2)));
    auto material = picture(left, right, how, 0);
    material.header.kind = LIBERA_PROCEDURAL_KIND_MATERIAL;
    LIBERAFX_CHECK(refused(material));
    // No wire may write the table, and many pieces in a cell make the bands of a bake narrower.
    const auto rows = bar.rows();
    for (auto row = 0u; row < bar.header.constantRows; ++row)
        LIBERAFX_CHECK(libera_procedural_pixel_row_can_change(&bar.header, rows.data(), static_cast<std::uint32_t>(rows.size() / 4), row) == 0);
    auto full = ProgramBuilder{};
    full.header.kind = LIBERA_PROCEDURAL_KIND_TEXTURE;
    full.header.resolution = 1024;
    auto table = std::vector<Row>{{1, 0.25f, 1, 1000}, {0, 1000, 0, 0}};
    table.insert(table.end(), 250, all(0));
    table.insert(table.end(), {left, right, how});
    full.step(PixelOperation::Lines, 1, 0, kLbNone, kLbNone, kLbNone, full.table(table));
    const auto many = full.rows();
    LIBERAFX_CHECK(libera_procedural_pixel_bake_lines(&full.header, many.data(), static_cast<std::uint32_t>(many.size() / 4)) == 128);
}

// The rows a wire may write: values, but not what gives a table its form.
void testWiredRows()
{
    auto program = ProgramBuilder{};
    const auto position = program.value(0.5f);
    program.step(PixelOperation::ColorRamp, 0, position, kLbNone, kLbNone, kLbNone, program.table({{2, 0, 0, 0}, {0, 1, 0, 0}, all(0), all(1)}));
    program.step(PixelOperation::Curve, 0, 0, kLbNone, kLbNone, kLbNone, program.table({{0, 256, 1.0f / 16776960, 0}, {2, 7, 0, 0}, {0, 65535, 0, 0}}));
    program.step(PixelOperation::OutputChannels, 0, kLbNone, kLbNone, kLbNone, kLbNone, program.table({all(-1), all(1)}));
    program.step(PixelOperation::ParticleParam, 0, kLbNone, kLbNone, kLbNone, kLbNone, program.table({{0, 0, 4, 0}, {}, {}}));
    const auto rows = program.rows();
    const auto wanted = std::vector<std::uint32_t>{1, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0};
    for (auto row = 0u; row < wanted.size(); ++row)
        LIBERAFX_CHECK(libera_procedural_pixel_row_can_change(&program.header, rows.data(), static_cast<std::uint32_t>(rows.size() / 4), row) == wanted[row]);
}
// Every register is written and read, in both forms.
void testRegisters()
{
    // Core lets only a texture have more than eight; the forms do not ask what they draw.
    for (const auto used : {8u, 9u, 32u, 128u})
    {
        auto program = ProgramBuilder{};
        if (used > 8) program.header.kind = LIBERA_PROCEDURAL_KIND_TEXTURE;
        const auto number = [&](float value) { return program.value(value, value, value, value); };
        for (auto n = 0u; n < used; ++n) program.step(3, n, number(static_cast<float>(1 + n)), number(0.5f));
        for (auto n = 1u; n < used; ++n) program.step(30, 0, 0, static_cast<std::int32_t>(n), number(0.25f));
        auto wanted = 1.5f;
        for (auto n = 1u; n < used; ++n) wanted += (static_cast<float>(n) + 1.5f - wanted) * 0.25f;
        program.header.registerCount = used;
        expect("every register", run(program), all(wanted), 1e-4f);
        for (auto n = 0u; n < used; ++n)
        {
            program.header.output = static_cast<std::int32_t>(n);
            if (n > 0) expect("a register as the result", run(program), all(static_cast<float>(n) + 1.5f));
        }
    }
    // An input that is not there is 0, also when every register of the small form is in use.
    for (const auto destination : {7u, 31u})
    {
        auto program = ProgramBuilder{};
        if (destination > 7) program.header.kind = LIBERA_PROCEDURAL_KIND_TEXTURE;
        program.step(3, destination, program.value(3, 3, 3, 3), program.value(4, 4, 4, 4));
        program.step(1042, 1, kPixelNoInput, static_cast<std::int32_t>(destination), kPixelNoInput, kPixelNoInput);
        program.header.registerCount = destination + 1;
        expect("inputs that are not there", run(program), {0, 7, 0, 0});
    }
}

// A step for several operations gives the same bits as the operations one after the other, also far out of range: the compiler
// may use either. So does the saturate bit and a Saturate step.
void testFusedSteps()
{
    using liberafx::procedural::FusedPixelOperation;
    using liberafx::procedural::kPixelSaturate;
    // Register 1 to 4 hold a, b, c and d. An operation of the list reads two registers and writes the third number.
    struct Plain final { std::uint32_t operation; std::int32_t a, b; std::uint32_t to; };
    struct Case final { FusedPixelOperation operation; std::int32_t inputs[4]; std::vector<Plain> steps; };
    const auto cases = std::vector<Case>{
        {FusedPixelOperation::MultiplyAdd, {1, 2, 3, kPixelNoInput}, {{5, 1, 2, 5}, {3, 5, 3, 5}}},
        {FusedPixelOperation::MultiplyDifference, {1, 2, 3, kPixelNoInput}, {{4, 2, 3, 5}, {5, 1, 5, 5}}},
        {FusedPixelOperation::Product3, {1, 2, 3, kPixelNoInput}, {{5, 1, 2, 5}, {5, 5, 3, 5}}},
        {FusedPixelOperation::Product4, {1, 2, 3, 4}, {{5, 1, 2, 5}, {5, 5, 3, 5}, {5, 5, 4, 5}}},
        {FusedPixelOperation::Sum, {1, 2, 3, kPixelNoInput}, {{3, 1, 2, 5}, {3, 5, 3, 5}}},
        {FusedPixelOperation::Sum, {1, 2, 3, 4}, {{3, 1, 2, 5}, {3, 5, 3, 5}, {3, 5, 4, 5}}},
        {FusedPixelOperation::Maximum, {1, 2, 3, 3}, {{11, 1, 2, 5}, {11, 5, 3, 5}}},
        {FusedPixelOperation::Maximum, {1, 2, 3, 4}, {{11, 1, 2, 5}, {11, 5, 3, 5}, {11, 5, 4, 5}}},
        {FusedPixelOperation::PowerPositive, {1, 2, kPixelNoInput, kPixelNoInput}, {{11, 1, 6, 5}, {26, 5, 2, 5}}}};
    const float values[] = {0.3f, 0.7f, -1.9f, 60000.0f, 100.0f, -65504.0f, 0.0f, 1e-7f, 3.1f, -300.0f, 65504.0f, 1.0f, 0.1f};
    constexpr auto kLbCount = static_cast<int>(std::size(values));
    for (const auto& test : cases)
        for (auto round = 0; round < kLbCount * kLbCount; ++round)
            for (const auto saturate : {false, true})
            {
                const auto start = [&] {
                    auto program = ProgramBuilder{};
                    const auto pick = [&](int n) { return values[(round * (n / 4 + 1) + round / kLbCount * (n + 1) + n * 5) % kLbCount]; };
                    for (auto n = 0; n < 4; ++n)
                        program.step(3, static_cast<std::uint32_t>(n + 1), program.value(pick(n * 4), pick(n * 4 + 1), pick(n * 4 + 2), pick(n * 4 + 3)), program.value(0));
                    program.step(3, 6, program.value(0.000001f, 0.000001f, 0.000001f, 0.000001f), program.value(0));
                    program.header.registerCount = 7;
                    return program;
                };
                auto apart = start();
                for (const auto& one : test.steps) apart.step(one.operation, one.to, one.a, one.b);
                if (saturate) apart.step(36, 5, 5);
                auto fused = start();
                fused.step(static_cast<std::uint32_t>(test.operation), 5 + (saturate ? kPixelSaturate : 0), test.inputs[0], test.inputs[1], test.inputs[2], test.inputs[3]);
                fused.header.output = 5;
                const auto wanted = run(apart), got = run(fused);
                LIBERAFX_CHECK(std::memcmp(wanted.data(), got.data(), sizeof(got)) == 0);
            }
}

// Whoever adds an operation adds it to a test above, and so to the comparison of the two forms.
void testEveryOperationRan()
{
    auto missing = 0;
    const auto need = [&](std::uint32_t operation) {
        if (operationsRun.count(operation)) return;
        std::printf("No test runs operation %u.\n", operation);
        ++missing;
    };
    // Last Picture is only in the steps of a repeated picture (PixelRepeatTests.cpp).
    for (auto operation = 1024u; operation < static_cast<std::uint32_t>(PixelOperation::End); ++operation)
        if (operation != static_cast<std::uint32_t>(PixelOperation::LastPicture)) need(operation);
    for (auto operation = 0u; operation < 3000u; ++operation)
    {
        for (auto inputs = 1; inputs <= 3 && (operation < 1024 || operation >= 2000); ++inputs)
        {
            auto program = ProgramBuilder{};
            const auto one = program.value(1);
            program.step(operation, 0, one, inputs > 1 ? one : kLbNone, inputs > 2 ? one : kLbNone);
            const auto rows = program.rows();
            if (libera_procedural_pixel_validate(&program.header, rows.data(), static_cast<std::uint32_t>(rows.size() / 4), nullptr) == LIBERA_OK) need(operation);
        }
    }
    LIBERAFX_CHECK(missing == 0);
}
} // namespace

int main()
{
    testMaths();
    testCoordinates();
    testNoises();
    testTiles();
    testColours();
    testParticle();
    testExposure();
    testPictures();
    testResults();
    testStepBound();
    testQuestions();
    testWiredRows();
    testLines();
    testRegisters();
    testFusedSteps();
    testEveryOperationRan();
    std::puts("Pixel program operation tests passed.");
    return 0;
}
