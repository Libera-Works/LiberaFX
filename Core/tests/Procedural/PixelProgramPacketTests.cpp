// #356: the row form of a pixel program (LbPixelProgram.h) and its fixture. Until Core's reader exists this checks that the
// packet keeps the form's own rules, and that the operation numbers other languages repeat do not move.
#include "liberafx/engine/Procedural/LbPixelProgram.h"
#include "PixelProgramPacketFixture.h"
#include "../TestCheck.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
using namespace liberafx::procedural;

using Row = std::array<float, 4>;

static_assert(static_cast<int>(PixelOperation::PixelSize) == 1024 && static_cast<int>(PixelOperation::MoveUv) == 1027 &&
    static_cast<int>(PixelOperation::Noise) == 1035 && static_cast<int>(PixelOperation::ColorRamp) == 1039 &&
    static_cast<int>(PixelOperation::Curve) == 1040 && static_cast<int>(PixelOperation::OutputChannels) == 1045 &&
    static_cast<int>(PixelOperation::End) == 1053);
static_assert(static_cast<int>(OldPixelNoise::Value) == 2009 && static_cast<int>(OldPixelNoise::Curl) == 2015);

auto whole(float value) -> bool { return value == std::floor(value) && std::fabs(value) < 16777216.0f; }

void testFixture()
{
    auto header = PixelProgramHeader{};
    std::memcpy(&header, kLbPixelProgramFixture, sizeof(header));
    LIBERAFX_CHECK(header.magic == kPixelProgramMagic && header.version == kPixelProgramVersion && header.kind == 2);
    LIBERAFX_CHECK(header.stepCount == 9 && header.registerCount == 3 && header.registerCount <= kPixelRegisters);
    const auto stepRows = header.stepCount * kPixelStepRows, rows = stepRows + header.constantRows;
    LIBERAFX_CHECK(rows <= kPixelMaximumRows && sizeof(kLbPixelProgramFixture) == sizeof(header) + rows * sizeof(Row));
    auto row = [&](std::uint32_t index)
    {
        auto result = Row{};
        std::memcpy(result.data(), kLbPixelProgramFixture + 12 + index * 4, sizeof(result));
        return result;
    };
    auto written = std::array<bool, kPixelRegisters>{true}; // the UV
    auto readable = [&](float input)
    {
        LIBERAFX_CHECK(whole(input));
        if (input == static_cast<float>(kPixelNoInput)) return true;
        const auto index = static_cast<std::int32_t>(input);
        return index < 0 ? static_cast<std::uint32_t>(-1 - index) < header.constantRows
                         : static_cast<std::uint32_t>(index) < header.registerCount && written[static_cast<std::size_t>(index)];
    };
    for (auto step = 0u; step < header.stepCount; ++step)
    {
        const auto first = row(step * 2), second = row(step * 2 + 1);
        for (const auto value : first) LIBERAFX_CHECK(whole(value));
        for (const auto value : second) LIBERAFX_CHECK(whole(value));
        LIBERAFX_CHECK(first[0] > 0 && first[0] < static_cast<float>(PixelOperation::End));
        LIBERAFX_CHECK(readable(first[2]) && readable(first[3]) && readable(second[0]) && readable(second[1]));
        LIBERAFX_CHECK(first[1] >= 0 && first[1] < static_cast<float>(header.registerCount));
        LIBERAFX_CHECK(second[2] >= 0 && second[2] < static_cast<float>(header.constantRows));
        written[static_cast<std::size_t>(first[1])] = true;
        const auto table = stepRows + static_cast<std::uint32_t>(second[2]);
        if (first[0] == static_cast<float>(PixelOperation::Curve))
        {
            const auto range = row(table), levels = row(table + 1);
            LIBERAFX_CHECK(levels[0] >= 2 && range[1] == (levels[0] - 1) * 256);
            for (auto sample = 0u; sample < static_cast<std::uint32_t>(levels[0]); ++sample)
            {
                const auto level = row(stepRows + static_cast<std::uint32_t>(levels[1]) + sample / 4)[sample % 4];
                LIBERAFX_CHECK(whole(level) && level >= 0 && level < static_cast<float>(kPixelCurveHolds * 2));
            }
        }
        if (first[0] == static_cast<float>(PixelOperation::ColorRamp))
        {
            const auto keys = static_cast<std::uint32_t>(row(table)[0]);
            LIBERAFX_CHECK(keys == 5 && static_cast<std::uint32_t>(second[2]) + 1 + (keys + 3) / 4 + keys == header.constantRows);
            for (auto key = 1u; key < keys; ++key)
                LIBERAFX_CHECK(row(table + 1 + key / 4)[key % 4] >= row(table + 1 + (key - 1) / 4)[(key - 1) % 4]);
        }
    }
    LIBERAFX_CHECK(readable(static_cast<float>(header.output)));
}
} // namespace

int main()
{
    testFixture();
    std::puts("Pixel program packet tests passed.");
    return 0;
}
