#pragma once

#include "LbVfxProgramAccess.h"
#include "LbVfxRuntimeInternal.h"

#include <cstdint>
#include <vector>

namespace liberafx::vfx_runtime_detail
{
// #384: the inputs an instance has for itself (Program::giveInputs), by where their words lie among the constants.
struct OwnInputs final
{
    struct Run final
    {
        std::uint32_t at = 0;    // the first constant word
        std::uint32_t words = 0;
        std::uint32_t value = 0; // where they lie in an instance's work, in words
    };
    std::vector<Run> runs; // sorted, none touches another's words
    std::uint32_t first = 0; // of all of them in an instance's work
    std::uint32_t words = 0;

    auto valueOf(std::uint32_t constant) const noexcept -> std::uint32_t
    {
        for (const auto& run : runs)
            if (constant - run.at < run.words) return run.value + (constant - run.at);
        return kLbNoInput;
    }
    // An operand as the program's bytes have it: the debugger tells an input that is not connected by it.
    auto written(std::uint32_t operand) const noexcept -> std::uint32_t
    {
        for (const auto& run : runs)
            if (operand - run.value < run.words) return (run.at + (operand - run.value)) | kLbConstantBit;
        return operand;
    }
};
} // namespace liberafx::vfx_runtime_detail
