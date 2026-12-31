// #356: the fixture packet of the pixel program (LbPixelProgram.h) through Core's reader, the operation numbers that other
// languages repeat, and broken packets. With "--picture file.ppm [size]" it writes the fixture's picture, the dark flame.
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "PixelProgramBuilder.h"
#include "PixelProgramPacketFixture.h"
#include "../TestCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <string_view>

namespace
{
using namespace liberafx::procedural;
using namespace liberafx::pixel_program_test;
using liberafx::procedural_adapter::Definition;

static_assert(static_cast<int>(PixelOperation::PixelSize) == 1024 && static_cast<int>(PixelOperation::MoveUv) == 1027 &&
    static_cast<int>(PixelOperation::Noise) == 1035 && static_cast<int>(PixelOperation::ColorRamp) == 1039 &&
    static_cast<int>(PixelOperation::Curve) == 1040 && static_cast<int>(PixelOperation::OutputChannels) == 1045 &&
    static_cast<int>(PixelOperation::ExposureCompensation) == 1057 &&
    static_cast<int>(PixelOperation::Lines) == 1058 && static_cast<int>(PixelOperation::Fresnel) == 1059 && static_cast<int>(PixelOperation::SurfaceNormal) == 1060 &&
    static_cast<int>(PixelOperation::BendNormal) == 1061 && static_cast<int>(PixelOperation::LastPicture) == 1062 && static_cast<int>(PixelOperation::End) == 1063);
static_assert(static_cast<int>(FusedPixelOperation::MultiplyAdd) == 1000 && static_cast<int>(FusedPixelOperation::PowerPositive) == 1006 && kPixelSaturate == 256);

auto fixtureBytes() -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(sizeof(kLbPixelProgramFixture));
    std::memcpy(bytes.data(), kLbPixelProgramFixture, bytes.size());
    return bytes;
}
auto decode(const std::vector<std::uint8_t>& bytes, Definition& out) -> LiberaResult
{ return liberafx::procedural_adapter::decode(bytes.data(), bytes.size(), out); }
auto pixel(const Definition& program, float u, float v) -> Row
{
    auto result = Row{};
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program.pixel, program.rows.data(), liberafx::procedural_adapter::rowCount(program),
        u, v, 0, nullptr, nullptr, result.data()) == LIBERA_OK);
    return result;
}

// The lines of a picture are the samples at the texel centres, whichever lines are asked for.
void testLines()
{
    auto program = Definition{};
    LIBERAFX_CHECK(decode(fixtureBytes(), program) == LIBERA_OK);
    const auto size = program.pixel.resolution, rowCount = liberafx::procedural_adapter::rowCount(program);
    const auto draw = [&](std::uint32_t first, std::uint32_t count, float* out) {
        return libera_procedural_pixel_draw_lines(&program.pixel, program.rows.data(), rowCount, 0, first, count, nullptr, nullptr, out);
    };
    auto lines = std::vector<float>(std::size_t{size} * 3 * 4);
    LIBERAFX_CHECK(draw(size - 3, 3, lines.data()) == LIBERA_OK);
    for (auto x = 0u; x < size; ++x)
    {
        const auto wanted = pixel(program, (static_cast<float>(x) + .5f) / static_cast<float>(size), (static_cast<float>(size) - .5f) / static_cast<float>(size));
        LIBERAFX_CHECK(std::memcmp(wanted.data(), lines.data() + (std::size_t{size} * 2 + x) * 4, sizeof(float) * 4) == 0);
    }
    LIBERAFX_CHECK(draw(size - 2, 3, lines.data()) == LIBERA_INVALID_ARGUMENT && draw(size + 1, 0, lines.data()) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(draw(0, 1, nullptr) == LIBERA_INVALID_ARGUMENT);
    // A picture of another size.
    auto few = std::vector<float>(24 * 2 * 4);
    const auto sized = [&](std::uint32_t first) {
        return libera_procedural_pixel_draw_sized_lines(&program.pixel, program.rows.data(), rowCount, 0, 24, 24, first, 2, nullptr, nullptr, nullptr, few.data());
    };
    LIBERAFX_CHECK(sized(6) == LIBERA_OK && sized(23) == LIBERA_INVALID_ARGUMENT);
    const auto wanted = pixel(program, 5.5f / 24.0f, 7.5f / 24.0f);
    LIBERAFX_CHECK(std::memcmp(wanted.data(), few.data() + (24 + 5) * 4, sizeof(float) * 4) == 0);
    // #450: a picture that is not square.
    LIBERAFX_CHECK(libera_procedural_pixel_draw_sized_lines(&program.pixel, program.rows.data(), rowCount, 0, 24, 10, 8, 2, nullptr, nullptr, nullptr,
        few.data()) == LIBERA_OK);
    const auto wide = pixel(program, 5.5f / 24.0f, 9.5f / 10.0f);
    LIBERAFX_CHECK(std::memcmp(wide.data(), few.data() + (24 + 5) * 4, sizeof(float) * 4) == 0);
}

void testFixture()
{
    auto program = Definition{};
    LIBERAFX_CHECK(decode(fixtureBytes(), program) == LIBERA_OK);
    LIBERAFX_CHECK(program.kind == 2 && program.resolution == 256 && program.emission == 1.5f && program.pixel.stepCount == 9 &&
        program.pixel.registerCount == 3 && program.rows.size() == (9 * 2 + 23) * 4);
    auto usesTime = 1u;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program.pixel, program.rows.data(), 41, &usesTime) == LIBERA_OK && usesTime == 0);
    LIBERAFX_CHECK(liberafx::procedural_adapter::particleRows(program) == 0);
    // The picture has all of the ramp: nothing, the dark core and the bright rim.
    auto least = 2.0f, most = -1.0f, brightest = 0.0f;
    for (auto y = 0; y < 32; ++y)
        for (auto x = 0; x < 32; ++x)
        {
            const auto rgba = pixel(program, (static_cast<float>(x) + 0.5f) / 32, (static_cast<float>(y) + 0.5f) / 32);
            least = std::min(least, rgba[3]);
            most = std::max(most, rgba[3]);
            brightest = std::max(brightest, rgba[0]);
        }
    LIBERAFX_CHECK(least < 0.1f && most > 0.9f && brightest > 0.8f);
}

// Every change makes a file that no converter writes.
void testBrokenPackets()
{
    struct Broken final
    {
        const char* what;
        std::function<void(ProgramBuilder&)> change;
    };
    const auto start = [] {
        auto program = ProgramBuilder{};
        const auto direction = program.value(1, 0, 0);
        program.step(PixelOperation::Linear, 1, 0, direction);
        program.step(PixelOperation::ColorRamp, 2, 1, kLbNone, kLbNone, kLbNone, program.table({{2, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 0}, {1, 1, 1, 1}}));
        program.step(PixelOperation::Curve, 1, 2, kLbNone, kLbNone, kLbNone, program.table({{0, 256, 1.0f / 16776960, 0}, {2, 7, 0, 0}, {0, 65535, 0, 0}}));
        return program;
    };
    auto out = Definition{};
    LIBERAFX_CHECK(decode(start().packet(), out) == LIBERA_OK);
    auto limited = start();
    limited.steps[2][1] += static_cast<float>(kPixelSaturate); // the ramp
    LIBERAFX_CHECK(decode(limited.packet(), out) == LIBERA_OK);
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    const Broken cases[] = {
        {"magic", [](auto& p) { p.header.magic ^= 1; }},
        {"version", [](auto& p) { p.header.version = 2; }},
        {"kind", [](auto& p) { p.header.kind = 3; }},
        {"resolution", [](auto& p) { p.header.resolution = 100; }},
        {"resolution too large", [](auto& p) { p.header.resolution = 16384; }},
        {"emission", [nan](auto& p) { p.header.emission = nan; }},
        {"cutoff without masked", [](auto& p) { p.header.cutoff = 0.5f; }},
        {"no registers", [](auto& p) { p.header.registerCount = 0; }},
        {"registers of a material", [](auto& p) { p.header.registerCount = 9; }},
        {"output not written", [](auto& p) { p.header.output = 3; }},
        {"output row", [](auto& p) { p.header.output = -100; }},
        {"output nothing", [](auto& p) { p.header.output = kPixelNoInput; }},
        {"unknown operation", [](auto& p) { p.steps[0][0] = 1061; }},
        {"operation of the old noises", [](auto& p) { p.steps[0][0] = 2009; }},
        {"shared operation without a pixel form", [](auto& p) { p.steps[0][0] = 41; }},
        {"half an operation", [](auto& p) { p.steps[0][0] = 1030.5f; }},
        {"operation nan", [nan](auto& p) { p.steps[0][0] = nan; }},
        {"destination", [](auto& p) { p.steps[0][1] = 4; }},
        {"destination with saturate", [](auto& p) { p.steps[0][1] = 4 + 256; }},
        {"destination with an unknown bit", [](auto& p) { p.steps[0][1] = 1 + 512; }},
        {"fused operation without its third input", [](auto& p) { p.steps[0][0] = 1000; }},
        {"fused operation that does not exist", [](auto& p) { p.steps[0][0] = 1007; }},
        {"register not written yet", [](auto& p) { p.steps[0][2] = 2; }},
        {"register out of range", [](auto& p) { p.steps[0][2] = 40; }},
        {"constant row out of range", [](auto& p) { p.steps[0][3] = -100; }},
        {"input missing", [](auto& p) { p.steps[0][3] = static_cast<float>(kPixelNoInput); }},
        {"input too many", [](auto& p) { p.steps[1][0] = 0; }},
        {"table of none", [](auto& p) { p.steps[1][2] = 1; }},
        {"variant", [](auto& p) { p.steps[3][3] = 3; }},
        {"constant nan", [nan](auto& p) { p.constants[0][0] = nan; }},
        {"no keys", [](auto& p) { p.constants[1][0] = 0; }},
        {"more keys than rows", [](auto& p) { p.constants[1][0] = 9; }},
        {"keys out of order", [](auto& p) { p.constants[2] = {1, 0, 0, 0}; }},
        {"one sample", [](auto& p) { p.constants[6][0] = 1; }},
        {"more samples than rows", [](auto& p) { p.constants[6][0] = 5; }},
        {"levels out of range", [](auto& p) { p.constants[6][1] = 99; }},
        {"level", [](auto& p) { p.constants[7][1] = 131072; }},
        {"table out of range", [](auto& p) { p.steps[3][2] = 8; }},
    };
    for (const auto& item : cases)
    {
        auto program = start();
        program.rows();
        item.change(program);
        const auto good = decode(program.packet(), out) == LIBERA_OK;
        if (good) std::printf("accepted: %s\n", item.what);
        LIBERAFX_CHECK(!good);
    }
    // Counts that do not fit the bytes, and every shorter packet.
    const auto whole = start().packet();
    for (auto size = std::size_t{}; size < whole.size(); ++size)
        LIBERAFX_CHECK(liberafx::procedural_adapter::decode(whole.data(), size, out) != LIBERA_OK);
    for (const auto at : {32u, 36u})
        for (const auto count : {0u, 1u, 0x7fffffffu, 0xffffffffu})
        {
            auto bytes = whole;
            std::memcpy(bytes.data() + at, &count, sizeof(count));
            LIBERAFX_CHECK(decode(bytes, out) != LIBERA_OK);
        }
    // A texture has more registers and no particle; more rows than the guard are refused.
    auto texture = ProgramBuilder{};
    texture.header.kind = LIBERA_PROCEDURAL_KIND_TEXTURE;
    texture.header.registerCount = 128;
    texture.step(PixelOperation::Time, 127);
    LIBERAFX_CHECK(decode(texture.packet(), out) == LIBERA_OK);
    texture.header.registerCount = 129;
    LIBERAFX_CHECK(decode(texture.packet(), out) != LIBERA_OK);
    texture.header.registerCount = 128;
    texture.step(PixelOperation::Particle, 0);
    LIBERAFX_CHECK(decode(texture.packet(), out) != LIBERA_OK);
    auto large = ProgramBuilder{};
    large.step(PixelOperation::Time, 0);
    large.constants.resize(kPixelMaximumRows - 2);
    LIBERAFX_CHECK(decode(large.packet(), out) == LIBERA_OK);
    large.constants.emplace_back();
    LIBERAFX_CHECK(decode(large.packet(), out) != LIBERA_OK);
}

// As a material looks over a grey chequer: the alpha is over it, the emission is not applied.
auto writePicture(const char* path, int size) -> int
{
    auto program = Definition{};
    LIBERAFX_CHECK(decode(fixtureBytes(), program) == LIBERA_OK);
    auto* file = std::fopen(path, "wb");
    if (!file) return 1;
    std::fprintf(file, "P6 %d %d 255\n", size, size);
    for (auto y = 0; y < size; ++y)
        for (auto x = 0; x < size; ++x)
        {
            const auto rgba = pixel(program, (static_cast<float>(x) + 0.5f) / static_cast<float>(size), (static_cast<float>(y) + 0.5f) / static_cast<float>(size));
            const auto alpha = std::clamp(rgba[3], 0.0f, 1.0f);
            const auto ground = ((x * 16 / size + y * 16 / size) & 1) != 0 ? 0.42f : 0.35f;
            for (auto lane = 0; lane < 3; ++lane)
                std::fputc(static_cast<int>(std::clamp(rgba[static_cast<std::size_t>(lane)] * alpha + ground * (1 - alpha), 0.0f, 1.0f) * 255 + 0.5f), file);
        }
    std::fclose(file);
    return 0;
}
} // namespace

int main(int count, char** arguments)
{
    if (count > 2 && std::string_view{arguments[1]} == "--picture")
        return writePicture(arguments[2], count > 3 ? std::max(16, std::atoi(arguments[3])) : 512);
    testFixture();
    testLines();
    testBrokenPackets();
    std::puts("Pixel program packet tests passed.");
    return 0;
}
