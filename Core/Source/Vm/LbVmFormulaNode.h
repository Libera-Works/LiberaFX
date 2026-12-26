#pragma once

// #395: the CPU VM's side of an operation from Core/Shared/Vm/Formulas.lsl, written once for all of them. The formula
// itself is in LbVmFormulas.generated.h. The rule for errors is the GPU's (#581): 0 in the lane whose
// input is not finite or not allowed, or whose result is not finite. The node then tells it (ValueReplaced); an input that is not
// finite was told where it comes from.
#include "LbVmFormulas.generated.h"
#include "LbValueNoteTexts.h"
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

template <typename Formula>
inline constexpr const ValueNoteText* notAllowed = Formula::kError == Result::DivideByZero ? &value_notes::kLbDivide : &value_notes::kLbNotAllowed;

template <typename Formula, unsigned width, std::size_t... Input>
auto evaluateLanes(CustomNodeInvocation& call, std::index_sequence<Input...>) noexcept -> Result
{
    auto status = Result::Ok;
    const auto replace = [&](unsigned lane, const ValueNoteText* note) noexcept {
        call.outputs[lane] = 0.0f;
        if (status == Result::Ok || call.note == nullptr) call.note = note;
        status = Result::ValueReplaced;
    };
    for (auto lane = 0u; lane < width; ++lane)
    {
        if (!(LiberaFinite(call.inputs[Input * 4 + laneOf<Formula>(Input, lane)]) && ...))
        {
            replace(lane, nullptr);
            continue;
        }
        if (!Formula::allowed(call.inputs[Input * 4 + laneOf<Formula>(Input, lane)]...))
        {
            replace(lane, notAllowed<Formula>);
            continue;
        }
        const auto value = Formula::value(call.inputs[Input * 4 + laneOf<Formula>(Input, lane)]...);
        if (LiberaFinite(value)) call.outputs[lane] = value;
        else replace(lane, &value_notes::kLbNotFinite);
    }
    return status;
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
    // Particle by particle: only the wrong ones get 0.
    auto worst = Result::Ok;
    call.note = nullptr;
    float inputs[Formula::kInputs * 4]{};
    float outputs[4]{};
    auto scalar = call;
    scalar.inputs = inputs;
    scalar.outputs = outputs;
    for (auto particle = std::size_t{}; particle < count; ++particle)
    {
        for (auto lane = 0u; lane < width; ++lane) ((inputs[Input * 4 + lane] = inputColumns[Input * width + laneOf<Formula>(Input, lane)][particle]), ...);
        if (evaluateLanes<Formula, width>(scalar, order) != Result::Ok)
        {
            worst = Result::ValueReplaced;
            if (call.note == nullptr) call.note = scalar.note;
        }
        for (auto lane = 0u; lane < width; ++lane) outputColumns[lane][particle] = outputs[lane];
    }
    return worst;
}

template <typename Formula, unsigned width>
auto evaluateColumns(CustomNodeInvocation& call, std::size_t count, const float* const* inputColumns,
    float* const* outputColumns) noexcept -> Result
{
    return evaluateBatch<Formula, width>(call, count, inputColumns, outputColumns, std::make_index_sequence<Formula::kInputs>{});
}

// The same for a formula of whole vectors. lanes: of the node's inputs; the formula gets 0 for the others.
template <typename Formula, unsigned lanes>
inline constexpr auto resultLanes = Formula::kResultLanes == 1 ? 1u : lanes;

template <unsigned lanes, typename Number> auto vectorOf(Number number) noexcept -> float4
{
    if constexpr (lanes == 2) return {number(0u), number(1u), 0.0f, 0.0f};
    else if constexpr (lanes == 3) return {number(0u), number(1u), number(2u), 0.0f};
    else return {number(0u), number(1u), number(2u), number(3u)};
}

template <typename Formula, unsigned lanes, std::size_t... Input>
auto evaluateVector(CustomNodeInvocation& call, std::index_sequence<Input...>) noexcept -> Result
{
    const auto replaced = [&](const ValueNoteText* note) noexcept {
        for (auto lane = 0u; lane < resultLanes<Formula, lanes>; ++lane) call.outputs[lane] = 0.0f;
        call.note = note;
        return Result::ValueReplaced;
    };
    for (auto input = 0u; input < Formula::kInputs; ++input)
        for (auto lane = 0u; lane < lanes; ++lane)
            if (!LiberaFinite(call.inputs[input * 4 + lane])) return replaced(nullptr);
    const auto value = Formula::value(vectorOf<lanes>([&](unsigned lane) noexcept { return call.inputs[Input * 4 + lane]; })...);
    const float numbers[] = {value.x, value.y, value.z, value.w};
    for (auto lane = 0u; lane < resultLanes<Formula, lanes>; ++lane)
    {
        if (!LiberaFinite(numbers[lane])) return replaced(&value_notes::kLbNotFinite);
        call.outputs[lane] = numbers[lane];
    }
    return Result::Ok;
}

template <typename Formula, unsigned lanes> auto evaluateVectorNode(CustomNodeInvocation& call) noexcept -> Result
{
    return evaluateVector<Formula, lanes>(call, std::make_index_sequence<Formula::kInputs>{});
}

template <typename Formula, unsigned lanes, std::size_t... Input>
auto evaluateVectorBatch(CustomNodeInvocation& call, std::size_t count, const float* const* inputColumns,
    float* const* outputColumns, std::index_sequence<Input...> order) noexcept -> Result
{
    constexpr auto results = resultLanes<Formula, lanes>;
    auto valid = true;
    if (!call.inputsFinite)
        for (auto column = std::size_t{}; column < Formula::kInputs * lanes && valid; ++column) valid = finiteColumn(count, inputColumns[column]);
    if (valid)
    {
        const float* in[Formula::kInputs * lanes];
        float* out[results];
        for (auto column = std::size_t{}; column < Formula::kInputs * lanes; ++column) in[column] = inputColumns[column];
        for (auto lane = 0u; lane < results; ++lane) out[lane] = outputColumns[lane];
        for (auto particle = std::size_t{}; particle < count; ++particle)
        {
            const auto value = Formula::value(vectorOf<lanes>([&](unsigned lane) noexcept { return in[Input * lanes + lane][particle]; })...);
            out[0][particle] = value.x;
            if constexpr (results > 1) out[1][particle] = value.y;
            if constexpr (results > 2) out[2][particle] = value.z;
            if constexpr (results > 3) out[3][particle] = value.w;
        }
        if constexpr (!Formula::kFinite)
            for (auto lane = 0u; lane < results && valid; ++lane) valid = finiteColumn(count, out[lane]);
        if (valid) return Result::Ok;
    }
    auto worst = Result::Ok;
    call.note = nullptr;
    float inputs[Formula::kInputs * 4]{};
    float outputs[4]{};
    auto scalar = call;
    scalar.inputs = inputs;
    scalar.outputs = outputs;
    for (auto particle = std::size_t{}; particle < count; ++particle)
    {
        for (auto lane = 0u; lane < lanes; ++lane) ((inputs[Input * 4 + lane] = inputColumns[Input * lanes + lane][particle]), ...);
        if (evaluateVector<Formula, lanes>(scalar, order) != Result::Ok)
        {
            worst = Result::ValueReplaced;
            if (call.note == nullptr) call.note = scalar.note;
        }
        for (auto lane = 0u; lane < results; ++lane) outputColumns[lane][particle] = outputs[lane];
    }
    return worst;
}

template <typename Formula, unsigned lanes>
auto evaluateVectorColumns(CustomNodeInvocation& call, std::size_t count, const float* const* inputColumns,
    float* const* outputColumns) noexcept -> Result
{
    return evaluateVectorBatch<Formula, lanes>(call, count, inputColumns, outputColumns, std::make_index_sequence<Formula::kInputs>{});
}

// The built-in node with the number `id`; width: the lanes of its inputs and, unless the formula gives one number, its output.
template <typename Formula, unsigned width = 1> auto descriptor(std::uint8_t id) noexcept -> CustomNodeDescriptor
{
    auto result = CustomNodeDescriptor{};
    const std::uint8_t prefix[] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44};
    for (auto index = 0u; index < 10; ++index) result.typeId[index] = prefix[index];
    result.typeId[15] = id;
    result.abiVersion = 1;
    result.reads = CustomNodeReads::Inputs;
    result.inputCount = static_cast<std::uint8_t>(Formula::kInputs);
    for (auto input = 0u; input < Formula::kInputs; ++input)
        result.inputTypes[input] = static_cast<std::uint8_t>(Formula::kShared && input + 1 == Formula::kInputs ? 1u : width);
    result.outputCount = 1;
    if constexpr (Formula::kVector)
    {
        result.outputTypes[0] = static_cast<std::uint8_t>(resultLanes<Formula, width>);
        result.function = evaluateVectorNode<Formula, width>;
        result.functionBatch = evaluateVectorColumns<Formula, width>;
    }
    else
    {
        result.outputTypes[0] = static_cast<std::uint8_t>(width);
        result.function = evaluate<Formula, width>;
        result.functionBatch = evaluateColumns<Formula, width>;
    }
    return result;
}
} // namespace liberafx::vm_formula
