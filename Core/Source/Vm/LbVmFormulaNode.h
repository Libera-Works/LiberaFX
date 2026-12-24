#pragma once

// #395: the CPU VM's side of an operation from Core/Shared/Vm/Formulas.lsl, written once for all of them. The formula
// itself is in LbVmFormulas.generated.h. The CPU's rule for errors: a number that is not finite, on either side, is
// NonFinite; an input that the operation does not allow has the error that the formula names. (The GPU gives 0 for both.)
#include "LbVmFormulas.generated.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace liberafx::vm_formula
{
// Where a lane of an input stands among the numbers of a particle; a shared input has one number for all lanes.
template <typename Formula> constexpr auto laneOf(std::size_t input, unsigned lane) noexcept -> unsigned
{
    return Formula::kShared && input + 1 == Formula::kInputs ? 0u : lane;
}

template <typename Formula, unsigned width>
inline constexpr auto inputColumnCount = std::size_t{Formula::kShared ? (Formula::kInputs - 1) * width + 1 : Formula::kInputs * width};

template <typename Formula, unsigned width, std::size_t... Input>
auto evaluateLanes(CustomNodeInvocation& call, std::index_sequence<Input...>) noexcept -> Result
{
    for (auto lane = 0u; lane < width; ++lane)
    {
        if (!(LiberaFinite(call.inputs[Input * 4 + laneOf<Formula>(Input, lane)]) && ...)) return Result::NonFinite;
        if (!Formula::allowed(call.inputs[Input * 4 + laneOf<Formula>(Input, lane)]...)) return Formula::kError;
        const auto value = Formula::value(call.inputs[Input * 4 + laneOf<Formula>(Input, lane)]...);
        if (!LiberaFinite(value)) return Result::NonFinite;
        call.outputs[lane] = value;
    }
    return Result::Ok;
}

template <typename Formula, unsigned width> auto evaluate(CustomNodeInvocation& call) noexcept -> Result
{
    return evaluateLanes<Formula, width>(call, std::make_index_sequence<Formula::kInputs>{});
}

// Every loop over a column does one thing, because then all compilers vectorise it.
inline auto finiteColumn(std::size_t count, const float* column) noexcept -> bool
{
    auto bad = 0u;
    for (auto particle = std::size_t{}; particle < count; ++particle)
    {
        auto bits = std::uint32_t{};
        std::memcpy(&bits, column + particle, sizeof bits);
        bad |= (bits & 0x7f800000u) == 0x7f800000u ? 1u : 0u;
    }
    return bad == 0;
}

// One lane of every particle, whose inputs are finite; false when any particle has an error.
template <typename Formula, typename... Column>
auto evaluateColumn(std::size_t count, float* output, const Column*... input) noexcept -> bool
{
    if constexpr (Formula::kLimited)
    {
        auto bad = 0u;
        for (auto particle = std::size_t{}; particle < count; ++particle) bad |= Formula::allowed(input[particle]...) ? 0u : 1u;
        if (bad != 0) return false;
    }
    for (auto particle = std::size_t{}; particle < count; ++particle) output[particle] = Formula::value(input[particle]...);
    // The scalar call always looks at its result, so a wrong `result: finite` is a difference that the formula tests find.
    if constexpr (Formula::kFinite) return true;
    else return finiteColumn(count, output);
}

template <typename Formula, unsigned width, std::size_t... Input>
auto evaluateBatch(CustomNodeInvocation& call, std::size_t count, const float* const* inputColumns,
    float* const* outputColumns, std::index_sequence<Input...> order) noexcept -> Result
{
    auto valid = true;
    // The batch plan may know that the inputs are finite (#270).
    if (!call.inputsFinite)
        for (auto column = std::size_t{}; column < inputColumnCount<Formula, width> && valid; ++column) valid = finiteColumn(count, inputColumns[column]);
    for (auto lane = 0u; lane < width && valid; ++lane)
        valid = evaluateColumn<Formula>(count, outputColumns[lane], inputColumns[Input * width + laneOf<Formula>(Input, lane)]...);
    if (valid) return Result::Ok;
    // Particle by particle, so the first error and its code are those of the scalar order.
    float inputs[Formula::kInputs * 4]{};
    float outputs[4]{};
    auto scalar = call;
    scalar.inputs = inputs;
    scalar.outputs = outputs;
    for (auto particle = std::size_t{}; particle < count; ++particle)
    {
        for (auto lane = 0u; lane < width; ++lane) ((inputs[Input * 4 + lane] = inputColumns[Input * width + laneOf<Formula>(Input, lane)][particle]), ...);
        const auto status = evaluateLanes<Formula, width>(scalar, order);
        if (status != Result::Ok) return status;
        for (auto lane = 0u; lane < width; ++lane) outputColumns[lane][particle] = outputs[lane];
    }
    return Result::Ok;
}

template <typename Formula, unsigned width>
auto evaluateColumns(CustomNodeInvocation& call, std::size_t count, const float* const* inputColumns,
    float* const* outputColumns) noexcept -> Result
{
    return evaluateBatch<Formula, width>(call, count, inputColumns, outputColumns, std::make_index_sequence<Formula::kInputs>{});
}

// The built-in node with the number `id`; width: the lanes of its inputs and its output.
template <typename Formula, unsigned width = 1> auto descriptor(std::uint8_t id) noexcept -> CustomNodeDescriptor
{
    auto result = CustomNodeDescriptor{};
    const std::uint8_t prefix[] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44};
    for (auto index = 0u; index < 10; ++index) result.typeId[index] = prefix[index];
    result.typeId[15] = id;
    result.abiVersion = 1;
    result.inputCount = static_cast<std::uint8_t>(Formula::kInputs);
    for (auto input = 0u; input < Formula::kInputs; ++input)
        result.inputTypes[input] = static_cast<std::uint8_t>(Formula::kShared && input + 1 == Formula::kInputs ? 1u : width);
    result.outputCount = 1;
    result.outputTypes[0] = static_cast<std::uint8_t>(width);
    result.function = evaluate<Formula, width>;
    result.functionBatch = evaluateColumns<Formula, width>;
    return result;
}
} // namespace liberafx::vm_formula
