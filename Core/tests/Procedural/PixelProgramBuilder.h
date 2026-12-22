#pragma once
#include "liberafx/engine/Procedural/LbPixelProgram.h"

#include <array>
#include <cstring>
#include <vector>

// Pixel programs of the tests, written by hand (LbPixelProgram.h).
namespace liberafx::pixel_program_test
{
using procedural::kPixelNoInput;
using procedural::PixelOperation;
using Row = std::array<float, 4>;
inline constexpr auto kLbNone = kPixelNoInput;

struct ProgramBuilder final
{
    LiberaProceduralPixelProgram header{procedural::kPixelProgramMagic, procedural::kPixelProgramVersion,
        LIBERA_PROCEDURAL_KIND_MATERIAL, 16, 0, 1, 1.0f, 0.0f, 0, 0, 0, 4};
    std::vector<Row> steps, constants;

    // An input that names a new constant row.
    auto value(float x, float y = 0, float z = 0, float w = 0) -> std::int32_t
    {
        constants.push_back({x, y, z, w});
        return -static_cast<std::int32_t>(constants.size());
    }
    // A table of rows; the first one's number.
    auto table(const std::vector<Row>& rows) -> std::uint32_t
    {
        const auto first = static_cast<std::uint32_t>(constants.size());
        constants.insert(constants.end(), rows.begin(), rows.end());
        return first;
    }
    auto step(std::uint32_t operation, std::uint32_t destination, std::int32_t a = kLbNone, std::int32_t b = kLbNone,
        std::int32_t c = kLbNone, std::int32_t d = kLbNone, std::uint32_t firstRow = 0, std::uint32_t variant = 0) -> ProgramBuilder&
    {
        steps.push_back({static_cast<float>(operation), static_cast<float>(destination), static_cast<float>(a), static_cast<float>(b)});
        steps.push_back({static_cast<float>(c), static_cast<float>(d), static_cast<float>(firstRow), static_cast<float>(variant)});
        header.output = static_cast<std::int32_t>(destination);
        return *this;
    }
    auto step(PixelOperation operation, std::uint32_t destination, std::int32_t a = kLbNone, std::int32_t b = kLbNone,
        std::int32_t c = kLbNone, std::int32_t d = kLbNone, std::uint32_t firstRow = 0, std::uint32_t variant = 0) -> ProgramBuilder&
    { return step(static_cast<std::uint32_t>(operation), destination, a, b, c, d, firstRow, variant); }

    // Sets the counts of the header.
    auto rows() -> std::vector<float>
    {
        header.stepCount = static_cast<std::uint32_t>(steps.size() / 2);
        header.constantRows = static_cast<std::uint32_t>(constants.size());
        auto result = std::vector<float>{};
        for (const auto* list : {&steps, &constants})
            for (const auto& row : *list) result.insert(result.end(), row.begin(), row.end());
        return result;
    }
    auto packet() -> std::vector<std::uint8_t>
    {
        const auto all = rows();
        auto bytes = std::vector<std::uint8_t>(sizeof(header) + all.size() * sizeof(float));
        std::memcpy(bytes.data(), &header, sizeof(header));
        if (!all.empty()) std::memcpy(bytes.data() + sizeof(header), all.data(), all.size() * sizeof(float));
        return bytes;
    }
};
} // namespace liberafx::pixel_program_test
