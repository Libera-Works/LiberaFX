// #395: the operations of Core/Shared/Vm/Formulas.lsl against their recorded results (FormulaReference.txt): the CPU VM's
// nodes, one by one and as a batch, give the recorded bits or the recorded error; the shader's text gives the same values
// within the operation's tolerance, and 0 for an error.
//   liberafx_formula_tests FILE            compares
//   liberafx_formula_tests FILE --write    records. Only together with a decision that a result may change
//   liberafx_formula_tests FILE --write-shader    writes what the shader's text gives, to compare two versions of it
//   liberafx_formula_tests FILE --time     nanoseconds for each particle of a batch, for work on the kernels
#include "../../Source/Vm/LbVmFormulaNode.h"
#include "../TestCheck.h"
#include "CustomInvocationFixture.h"
#ifdef LIBERAFX_FORMULA_TESTS_GPU
#include "liberafx/LiberaFX.h"
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace liberafx::formula_tests
{
using vm_formula::kLbVmFormulas;
using vm_formula::LbVmFormulaInfo;

// The numbers of all inputs one after the other, and the lanes of the result.
// status: Ok, or what is wrong with the inputs or the result; the values are the ones that take its place then (#581).
struct Case final
{
    float inputs[8]{};
    Result status = Result::Ok;
    float values[4]{};
};

auto numbersOf(const LbVmFormulaInfo& formula) -> unsigned { return unsigned{formula.inputCount} * formula.lanes; }

auto bitsOf(float value) -> std::uint32_t
{
    auto bits = std::uint32_t{};
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

auto fromBits(std::uint32_t bits) -> float
{
    auto value = 0.0f;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

auto sameBits(const float* left, const float* right, unsigned count) -> bool { return std::memcmp(left, right, count * sizeof(float)) == 0; }

// id: of a node that takes the formula's inputs, or fewer lanes of them.
auto nodeOf(const LbVmFormulaInfo& formula, unsigned id) -> const CustomNodeDescriptor&
{
    // An operation that only the GPU has as one: as a node of its own here, so the same tests run.
    // So are the operations of the CPU's table, which have no node; the table itself is tested by liberafx_runtime_tests.
    static const std::pair<std::string, CustomNodeDescriptor> others[] = {{"Remap", vm_formula::descriptor<vm_formula::Remap>(0)},
        {"Add", vm_formula::descriptor<vm_formula::Add>(0)}, {"Sub", vm_formula::descriptor<vm_formula::Sub>(0)},
        {"Mul", vm_formula::descriptor<vm_formula::Mul>(0)}, {"Div", vm_formula::descriptor<vm_formula::Div>(0)}};
    if (id == 0)
    {
        const auto* other = std::find_if(std::begin(others), std::end(others), [&](const auto& entry) { return entry.first == formula.name; });
        LIBERAFX_CHECK(other != std::end(others));
        return other->second;
    }
    const std::uint8_t prefix[] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44, 0, 0, 0, 0, 0};
    auto count = std::size_t{};
    const auto* nodes = builtinNodes(count);
    const auto* found = std::find_if(nodes, nodes + count, [&](const CustomNodeDescriptor& node)
        { return std::memcmp(node.typeId, prefix, sizeof prefix) == 0 && node.typeId[15] == id; });
    LIBERAFX_CHECK(found != nodes + count && found->inputCount == formula.inputCount);
    return *found;
}

// Vectors: 0, the axes, all sizes of numbers, a large lane beside a small one, sums that cancel, and what is not finite in any lane.
auto vectorInputsOf(const LbVmFormulaInfo& formula) -> std::vector<Case>
{
    const auto infinite = fromBits(0x7f800000), notANumber = fromBits(0x7fc00000), largest = fromBits(0x7f7fffff), smallest = fromBits(1);
    const float vectors[][4] = {{0, 0, 0, 0}, {-0.0f, 0, -0.0f, 0}, {1, 0, 0, 0}, {0, -1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, -1}, {1, 1, 1, 1}, {3, -4, 0, 12},
        {-1, 2, -3, 4}, {1e20f, 1e20f, -1e20f, 1e20f}, {1e-20f, -1e-20f, 1e-20f, 1e-20f}, {1e30f, 1, 1e-30f, 0}, {1e-30f, 1e4f, 0, 1e-4f},
        {1.00000012f, -1, 0.99999994f, 1}, {largest, 0, 0, 0}, {largest, -largest, largest, largest}, {smallest, 0, 0, smallest},
        {fromBits(0x00800000), fromBits(0x007fffff), 0, 0}, {infinite, 0, 0, 0}, {0, -infinite, 0, 0}, {0, 0, notANumber, 0}, {0, 1, notANumber, infinite}};
    auto cases = std::vector<Case>{};
    const auto lanes = std::size_t{formula.lanes};
    for (const auto& first : vectors)
        for (const auto& second : vectors)
        {
            auto entry = Case{};
            std::copy_n(first, lanes, entry.inputs);
            if (formula.inputCount == 2) std::copy_n(second, lanes, entry.inputs + lanes);
            cases.push_back(entry);
            if (formula.inputCount == 1) break;
        }
    auto state = 3951u;
    for (auto index = 0; index < 150; ++index)
    {
        auto entry = Case{};
        for (auto number = 0u; number < numbersOf(formula); ++number)
        {
            state = state * 1664525u + 1013904223u;
            entry.inputs[number] = (static_cast<float>(state >> 8) / 16777216.0f - 0.5f) * (index % 3 == 0 ? 4.0f : index % 3 == 1 ? 2000.0f : 1e-3f);
        }
        cases.push_back(entry);
    }
    return cases;
}

// 0 and -0, ties, whole numbers, the neighbours of 0 and 1, denormals, the limits, what is not finite, and a spread between.
auto inputsOf(const LbVmFormulaInfo& formula) -> std::vector<Case>
{
    if (formula.lanes > 1) return vectorInputsOf(formula);
    const std::uint32_t edges[] = {0x00000000, 0x80000000, 0x3f800000, 0xbf800000, 0x3f000000, 0xbf000000, 0x40200000, 0x7f7fffff,
        0xff7fffff, 0x7f800000, 0xff800000, 0x7fc00000, 0x3f7fffff, 0x3f800001, 0xbf7fffff, 0x00000001, 0x80000001, 0x007fffff,
        0x00800000, 0x80800000, 0x3fc00000, 0xbfc00000, 0xc0200000, 0x4b000001, 0xcb000001, 0x4b7fffff, 0x3effffff, 0xb2800000,
        0x3f000001, 0xbeffffff, 0x40000000, 0xc0000000, 0x3fffffff, 0x40000001, 0xbfffffff, 0xc0000001, 0x4affffff, 0xcaffffff,
        0x4b800000, 0x33800000, 0xb3000000, 0xb3800000, 0x807fffff, 0xffc00000};
    auto values = std::vector<float>{};
    const auto edgeCount = formula.inputCount == 1 ? std::size(edges) : std::size_t{formula.inputCount == 2 ? 20u : formula.inputCount == 3 ? 12u : 4u};
    for (auto index = std::size_t{}; index < edgeCount; ++index) values.push_back(fromBits(edges[index]));
    auto cases = std::vector<Case>{};
    auto total = std::size_t{1};
    for (auto input = 0u; input < formula.inputCount; ++input) total *= values.size();
    for (auto index = std::size_t{}; index < total; ++index)
    {
        auto rest = index;
        auto entry = Case{};
        for (auto input = 0u; input < formula.inputCount; ++input, rest /= values.size()) entry.inputs[input] = values[rest % values.size()];
        cases.push_back(entry);
    }
    if (formula.inputCount == 3)
    {
        // Every place of the value about two limits (at, just inside, just outside, between, far away), the limits in both orders,
        // equal, one step apart, denormal, too far apart for a float or for a graphics card, and the largest distance.
        const float limits[][2] = {{0, 1}, {1, 0}, {-2, 3}, {3, -2}, {1, 1}, {0, -0.0f}, {1, fromBits(0x3f800001)}, {fromBits(0x3f800001), 1},
            {0, fromBits(1)}, {0, fromBits(0x00800000)}, {-3e38f, 3e38f}, {3e38f, -3e38f}, {-1.5e38f, 1.5e38f}, {-4e37f, 4e37f}, {4e37f, -4e37f}, {1e6f, 1e6f + 0.25f}, {1e-20f, 2e-20f}};
        for (const auto& limit : limits)
        {
            const auto low = limit[0], high = limit[1], middle = low * 0.5f + high * 0.5f;
            for (const auto x : {low, high, middle, low * 0.75f + high * 0.25f, std::nextafter(low, high), std::nextafter(low, -high),
                     std::nextafter(high, low), std::nextafter(high, high * 2 + 1), -3.4e38f, 3.4e38f})
                cases.push_back({{x, low, high}});
        }
    }
    if (std::string{formula.name} == "Ease")
        for (auto kind = 0; kind < 32; ++kind)
            for (auto place = -1; place <= 17; ++place) cases.push_back({{static_cast<float>(place) / 16.0f, static_cast<float>(kind)}});
    if (std::string{formula.name} == "Mod")
        // The quotient is whole or rounds to a whole number, is large, or the sizes are far apart.
        for (const auto x : {0.7f, 0.3f, 1.0f, 6.0f, 12345.678f, 16777215.0f, 1e10f, 1e30f, 3.4e38f})
            for (const auto y : {0.1f, 0.3f, 3.0f, 0.7f, 7.5f, 1e-3f, 1e9f, fromBits(3), fromBits(0x00800001)})
                for (const auto sign : {1.0f, -1.0f}) cases.push_back({{x * sign, y}}), cases.push_back({{x * sign, -y}});
    if (std::string{formula.name} == "Remap")
    {
        for (auto input = 0u; input < 5; ++input)
            for (const auto x : {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
            {
                auto entry = Case{{0.5f, 0.0f, 1.0f, 2.0f, 3.0f}};
                entry.inputs[input] = x;
                cases.push_back(entry);
            }
        for (const auto x : {-1.0f, 0.0f, 0.25f, 1.0f, 3.0f})
            for (const auto low : {-1.0f, 0.0f, 1.0f})
                for (const auto high : {-2.0f, 0.0f, 1.0f, 1e6f})
                    for (const auto toLow : {-7.5f, 0.0f, 10.0f})
                        for (const auto toHigh : {-7.5f, 0.3f, 1e4f}) cases.push_back({{x, low, high, toLow, toHigh}});
    }
    if (std::string{formula.name}.rfind("Normalize", 0) == 0)
        // At and beside each half turn.
        for (auto half = -9; half <= 9; ++half)
        {
            const auto angle = static_cast<float>(half) * (formula.name[9] == 'D' ? 180.0f : 3.14159274f);
            for (const auto x : {angle, std::nextafter(angle, -1e9f), std::nextafter(angle, 1e9f)}) cases.push_back({{x}});
        }
    auto state = 395u;
    for (auto index = 0; index < 100; ++index)
    {
        auto entry = Case{};
        for (auto input = 0u; input < formula.inputCount; ++input)
        {
            state = state * 1664525u + 1013904223u;
            entry.inputs[input] = (static_cast<float>(state >> 8) / 16777216.0f - 0.5f) * (index % 2 == 0 ? 4.0f : 2000.0f);
        }
        cases.push_back(entry);
    }
    return cases;
}

void evaluateNode(const LbVmFormulaInfo& formula, const CustomNodeDescriptor& node, Case& entry)
{
    auto inputs = std::vector<float>(32);
    for (auto input = 0u; input < node.inputCount; ++input)
        for (auto lane = 0u; lane < node.inputTypes[input]; ++lane) inputs.at(input * 4 + lane) = entry.inputs[input * formula.lanes + lane];
    auto outputs = std::vector<float>(4);
    auto call = CustomNodeInvocation{};
    entry.status = runtime_test_fixture::invokeCustom(node, inputs, outputs, &call);
    std::copy_n(outputs.begin(), 4, entry.values);
    if (entry.status == Result::Ok) return;
    LIBERAFX_CHECK(entry.status == Result::ValueReplaced); // #581: never an error
    entry.status = call.note == &value_notes::kLbDivide ? Result::DivideByZero : call.note == &value_notes::kLbNotAllowed ? formula.error : Result::NonFinite;
}

using Columns = std::vector<std::vector<float>>;

auto batchStatus(const Case& entry) -> Result { return entry.status == Result::Ok ? Result::Ok : Result::ValueReplaced; }

auto evaluateBatch(const LbVmFormulaInfo& formula, const std::vector<Case>& cases, Columns& output, int repeats = 1, bool inputsFinite = false,
    const CustomNodeDescriptor* narrow = nullptr) -> Result
{
    const auto& node = narrow != nullptr ? *narrow : nodeOf(formula, formula.node);
    auto columns = Columns{};
    auto inputs = std::vector<const float*>{};
    auto slots = std::vector<CustomValueSlot>(node.inputCount);
    for (auto input = 0u; input < node.inputCount; ++input)
    {
        slots[input] = {node.inputTypes[input], 0, node.inputTypes[input], input * 4};
        for (auto lane = 0u; lane < node.inputTypes[input]; ++lane)
        {
            auto& column = columns.emplace_back();
            for (const auto& entry : cases) column.push_back(entry.inputs[input * formula.lanes + lane]);
        }
    }
    for (const auto& column : columns) inputs.push_back(column.data());
    auto outputSlot = CustomValueSlot{node.outputTypes[0], 0, node.outputTypes[0], 0};
    output.assign(node.outputTypes[0], std::vector<float>(cases.size()));
    float* outputs[4]{};
    for (auto lane = std::size_t{}; lane < output.size(); ++lane) outputs[lane] = output[lane].data();
    auto invocation = CustomNodeInvocation{};
    invocation.inputCount = node.inputCount;
    invocation.inputSlots = slots.data();
    invocation.outputCount = 1;
    invocation.outputSlots = &outputSlot;
    invocation.inputsFinite = inputsFinite;
    auto status = Result::Ok;
    for (auto repeat = 0; repeat < repeats; ++repeat) status = node.functionBatch(invocation, cases.size(), inputs.data(), outputs);
    return status;
}

auto sameResults(const Columns& output, std::size_t particle, const Case& entry) -> bool
{
    for (auto lane = std::size_t{}; lane < output.size(); ++lane)
        if (bitsOf(output[lane][particle]) != bitsOf(entry.values[lane])) return false;
    return true;
}

auto finiteInputs(const LbVmFormulaInfo& formula, const Case& entry) -> bool
{
    return std::all_of(entry.inputs, entry.inputs + numbersOf(formula), [](float value) { return std::isfinite(value); });
}

// #581: one wrong particle, at any place of a block, gets its values, and all others keep theirs: an input that is not finite (NaN
// and both infinities, in every input) and an input that the operation does not allow. The second also when the batch plan
// knows that the inputs are finite (inputsFinite, #270) and the loop does not look at them.
void errorsInBlocks(const LbVmFormulaInfo& formula, const std::vector<Case>& cases, const std::vector<Case>& valid)
{
    auto block = std::vector<Case>(valid.begin(), valid.begin() + 32);
    auto output = Columns{};
    auto notFinite = 0;
    for (const auto& entry : cases)
    {
        if (entry.status == Result::Ok) continue;
        const auto finite = finiteInputs(formula, entry);
        notFinite += finite ? 0 : 1;
        LIBERAFX_CHECK(finite || entry.status == Result::NonFinite);
        for (const auto place : {0u, 13u, 31u})
        {
            const auto kept = std::exchange(block[place], entry);
            LIBERAFX_CHECK(evaluateBatch(formula, block, output) == Result::ValueReplaced);
            for (auto particle = 0u; particle < 32; ++particle) LIBERAFX_CHECK(sameResults(output, particle, block[particle]));
            if (finite) LIBERAFX_CHECK(evaluateBatch(formula, block, output, 1, true) == Result::ValueReplaced && sameResults(output, place, entry));
            block[place] = kept;
        }
    }
    LIBERAFX_CHECK(notFinite != 0);
    // Two wrong ones.
    const auto first = std::find_if(cases.begin(), cases.end(), [&](const Case& entry) { return entry.status != Result::Ok && finiteInputs(formula, entry); });
    const auto second = std::find_if(cases.begin(), cases.end(), [&](const Case& entry) { return !finiteInputs(formula, entry); });
    if (first == cases.end()) return;
    block[5] = *first, block[20] = *second;
    LIBERAFX_CHECK(evaluateBatch(formula, block, output) == Result::ValueReplaced);
    for (auto particle = 0u; particle < 32; ++particle) LIBERAFX_CHECK(sameResults(output, particle, block[particle]));
}

// The loop does not look at the results of an operation with `result: finite`. So its promise is tested over all sizes of
// numbers: the batch gives the scalar call's status and bits, and finite inputs have a result or the operation's own error.
void finiteResults(const LbVmFormulaInfo& formula, const CustomNodeDescriptor& node)
{
    auto state = 3950u;
    auto output = Columns{};
    for (auto index = 0; index < 200000; ++index)
    {
        auto entry = Case{};
        for (auto input = 0u; input < numbersOf(formula); ++input)
        {
            state = state * 1664525u + 1013904223u;
            entry.inputs[input] = fromBits(state ^ state >> 15);
        }
        evaluateNode(formula, node, entry);
        LIBERAFX_CHECK(evaluateBatch(formula, {entry}, output) == batchStatus(entry) && sameResults(output, 0, entry));
        if (!finiteInputs(formula, entry)) continue;
        LIBERAFX_CHECK(entry.status == Result::Ok || entry.status == formula.error || !formula.finite);
        LIBERAFX_CHECK(evaluateBatch(formula, {entry}, output, 1, true) == batchStatus(entry));
    }
}

auto lineOf(const LbVmFormulaInfo& formula, const Case& entry) -> std::string
{
    char text[32];
    auto line = std::string{formula.name};
    for (auto number = 0u; number < numbersOf(formula); ++number)
    {
        std::snprintf(text, sizeof text, " %08x", bitsOf(entry.inputs[number]));
        line += text;
    }
    line += " =";
    if (entry.status == Result::Ok)
        for (auto lane = 0u; lane < formula.resultLanes; ++lane) std::snprintf(text, sizeof text, " %08x", bitsOf(entry.values[lane])), line += text;
    else line += entry.status == Result::NonFinite ? " NonFinite" : entry.status == Result::DivideByZero ? " DivideByZero" : " InvalidArgument";
    // The engines measure the tolerance against it (FormulaReferenceCases.cs).
    if (formula.terms != nullptr) std::snprintf(text, sizeof text, " ~ %08x", bitsOf(formula.terms(entry.inputs)) & 0x7fffffffu), line += text;
    return line;
}

// A denormal number counts as 0: a graphics card may flush it, on the way in or out.
auto steps(float value) -> std::int64_t
{
    const auto bits = bitsOf(value);
    if ((bits & 0x7f800000u) == 0) return 0;
    const auto size = static_cast<std::int64_t>((bits & 0x7fffffffu) - 0x007fffffu);
    return (bits & 0x80000000u) != 0 ? -size : size;
}

#ifdef LIBERAFX_FORMULA_TESTS_GPU
auto shaderValues(const LbVmFormulaInfo& formula, const Case& entry) -> Case
{
    // The value types of a packet: 0 a float, 4 to 6 two to four lanes.
    const auto type = [](unsigned lanes) { return lanes == 1 ? 0u : lanes + 2u; };
    const auto word = [&](unsigned operand)
    {
        const auto inputs = operand < formula.operandCount ? unsigned{formula.inputsPerOperand[operand]} : 1u;
        return type(formula.lanes * inputs) << 24 | operand;
    };
    LIBERAFX_CHECK(formula.gpuInstruction != vm_formula::kLbVmNoInstruction);
    const std::uint32_t instruction[8] = {formula.gpuInstruction | type(formula.resultLanes) << 16, 0, word(0), word(1), word(2), word(3), 0, 0};
    std::uint32_t operands[16]{};
    for (auto operand = 0u; operand < formula.operandCount; ++operand)
        for (auto lane = 0u; lane < formula.lanes * formula.inputsPerOperand[operand]; ++lane) operands[operand * 4 + lane] = bitsOf(entry.inputs[formula.packet[operand] * formula.lanes + lane]);
    std::uint32_t result[4]{};
    LIBERAFX_CHECK(libera_gpu_pure_operation(instruction, operands, nullptr, 0, result) == LIBERA_OK);
    auto made = entry;
    made.status = Result::Ok;
    for (auto lane = 0u; lane < formula.resultLanes; ++lane) made.values[lane] = fromBits(result[lane]);
    return made;
}

auto compareShader(const LbVmFormulaInfo& formula, const Case& entry) -> bool
{
    // LiberaFx.Converter.Gpu.Tests compares what the converter makes of other instructions with the record.
    if (formula.gpuInstruction == vm_formula::kLbVmNoInstruction) return true;
    if (formula.fixedInput != vm_formula::kLbVmNoInput && entry.inputs[formula.fixedInput] != formula.fixedValue) return true;
    if (formula.ownRule && entry.status != Result::Ok) return true;
    const auto shader = shaderValues(formula, entry);
    const auto terms = formula.terms == nullptr ? 0.0 : double{formula.terms(entry.inputs)};
    for (auto lane = 0u; lane < formula.resultLanes; ++lane)
    {
        if (std::abs(double{shader.values[lane]} - double{entry.values[lane]}) <= formula.gpuTolerance * 0x1p-23 * terms) continue;
        if (shader.values[lane] == 0 && std::abs(double{entry.values[lane]}) * (1 + formula.gpuTolerance * 0x1p-23) > 0x1.fffffep127) continue;
        const auto difference = steps(shader.values[lane]) - steps(entry.values[lane]);
        if (std::max(difference, -difference) <= static_cast<std::int64_t>(formula.gpuTolerance)) continue;
        std::fprintf(stderr, "%s\n      shader %s\n", lineOf(formula, entry).c_str(), lineOf(formula, shader).c_str());
        return false;
    }
    return true;
}
#endif

// The nodes with fewer lanes than the formula: the results of the widest one with 0 in the lanes that they do not have.
void narrowNodes(const LbVmFormulaInfo& formula, const std::vector<Case>& cases)
{
    for (const auto id : formula.narrow)
    {
        if (id == 0) continue;
        const auto& node = nodeOf(formula, id);
        LIBERAFX_CHECK(node.outputTypes[0] == (formula.resultLanes == 1 ? 1 : node.inputTypes[0]));
        for (auto entry : cases)
        {
            for (auto number = 0u; number < numbersOf(formula); ++number)
                if (number % formula.lanes >= node.inputTypes[0]) entry.inputs[number] = 0;
            auto narrow = entry;
            evaluateNode(formula, nodeOf(formula, formula.node), entry);
            evaluateNode(formula, node, narrow);
            auto output = Columns{};
            LIBERAFX_CHECK(narrow.status == entry.status && evaluateBatch(formula, {narrow}, output, 1, false, &node) == batchStatus(entry));
            LIBERAFX_CHECK(sameBits(narrow.values, entry.values, node.outputTypes[0]) && sameResults(output, 0, narrow));
        }
    }
}

// The nodes for vectors: the batch gives the bits of the scalar call in every lane (a shared input has one number for all lanes).
void wideForms()
{
    auto count = std::size_t{};
    const auto* nodes = builtinNodes(count);
    auto state = 39u, tested = 0u;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto& node = nodes[index];
        if (std::memcmp(node.typeId, nodes[0].typeId, 15) != 0 || node.functionBatch == nullptr || node.outputTypes[0] < 2 || node.outputTypes[0] > 4) continue;
        ++tested;
        constexpr auto particles = std::size_t{37};
        auto columns = std::vector<std::vector<float>>{};
        auto results = std::vector<std::vector<float>>(node.outputTypes[0], std::vector<float>(particles));
        const float* in[16]{};
        float* out[4]{};
        CustomValueSlot slots[4]{};
        for (auto input = 0u; input < node.inputCount; ++input)
        {
            slots[input] = {1, 0, node.inputTypes[input], input * 4};
            for (auto lane = 0u; lane < node.inputTypes[input]; ++lane)
                for (auto& value : columns.emplace_back(particles)) state = state * 1664525u + 1013904223u, value = static_cast<float>(state >> 8) / 1048576.0f - 8.0f;
        }
        for (auto column = std::size_t{}; column < columns.size(); ++column) in[column] = columns[column].data();
        for (auto lane = std::size_t{}; lane < results.size(); ++lane) out[lane] = results[lane].data();
        auto outputSlot = CustomValueSlot{1, 0, node.outputTypes[0], 0};
        auto invocation = CustomNodeInvocation{};
        invocation.inputCount = node.inputCount, invocation.inputSlots = slots;
        invocation.outputCount = 1, invocation.outputSlots = &outputSlot;
        LIBERAFX_CHECK(node.functionBatch(invocation, particles, in, out) == Result::Ok);
        for (auto particle = std::size_t{}; particle < particles; ++particle)
        {
            auto inputs = std::vector<float>(16), outputs = std::vector<float>(4);
            auto column = std::size_t{};
            for (auto input = 0u; input < node.inputCount; ++input)
                for (auto lane = 0u; lane < node.inputTypes[input]; ++lane) inputs[input * 4 + lane] = columns[column++][particle];
            LIBERAFX_CHECK(runtime_test_fixture::invokeCustom(node, inputs, outputs) == Result::Ok);
            for (auto lane = 0u; lane < results.size(); ++lane) LIBERAFX_CHECK(bitsOf(outputs[lane]) == bitsOf(results[lane][particle]));
        }
    }
    LIBERAFX_CHECK(tested >= 12);
}

void time()
{
    for (const auto& formula : kLbVmFormulas)
    {
        auto cases = std::vector<Case>(1024);
        for (auto index = std::size_t{}; index < cases.size(); ++index)
            for (auto number = 0u; number < numbersOf(formula); ++number)
                cases[index].inputs[number] = number == 0 ? 0.001f * static_cast<float>(index) : number % 2 == 1 ? 0.2f : 0.8f;
        auto output = Columns{};
        auto best = 1e30;
        for (auto round = 0; round < 15; ++round)
        {
            constexpr auto repeats = 2000;
            const auto start = std::chrono::steady_clock::now();
            LIBERAFX_CHECK(evaluateBatch(formula, cases, output, repeats) == Result::Ok);
            const auto end = std::chrono::steady_clock::now();
            best = std::min(best, std::chrono::duration<double, std::nano>(end - start).count() / (repeats * 1024.0));
        }
        std::printf("%-12s %.3f ns a particle\n", formula.name, best);
    }
}

auto run(int argc, char** argv) -> int
{
    LIBERAFX_CHECK(argc >= 2);
    const auto mode = std::string{argc > 2 ? argv[2] : ""};
    if (mode == "--time") return time(), 0;
    const auto writes = mode == "--write" || mode == "--write-shader";
    auto lines = std::vector<std::string>{};
    auto wrong = 0;
    for (const auto& formula : kLbVmFormulas)
    {
        const auto& node = nodeOf(formula, formula.node);
        auto cases = inputsOf(formula);
        auto valid = std::vector<Case>{};
        for (auto& entry : cases)
        {
            evaluateNode(formula, node, entry);
#ifdef LIBERAFX_FORMULA_TESTS_GPU
            if (mode == "--write-shader" && formula.gpuInstruction != vm_formula::kLbVmNoInstruction) entry = shaderValues(formula, entry);
#endif
            lines.push_back(lineOf(formula, entry));
            if (entry.status == Result::Ok) valid.push_back(entry);
            if (writes) continue;
            auto output = Columns{};
            LIBERAFX_CHECK(evaluateBatch(formula, {entry}, output) == batchStatus(entry) && sameResults(output, 0, entry));
#ifdef LIBERAFX_FORMULA_TESTS_GPU
            wrong += compareShader(formula, entry) ? 0 : 1;
#endif
        }
        if (writes) continue;
        auto output = Columns{};
        LIBERAFX_CHECK(evaluateBatch(formula, valid, output) == Result::Ok);
        for (auto index = std::size_t{}; index < valid.size(); ++index) LIBERAFX_CHECK(sameResults(output, index, valid[index]));
        errorsInBlocks(formula, cases, valid);
        narrowNodes(formula, cases);
        finiteResults(formula, node);
    }
    if (!writes) wideForms();
    if (writes)
    {
        auto file = std::ofstream{argv[1], std::ios::binary};
        file << "# The recorded results of the operations in Core/Shared/Vm/Formulas.lsl, as float bits (#395). Written by liberafx_formula_tests --write.\n"
                "# A line that changes is a changed operation: it needs a decision and a release note.\n";
        for (const auto& line : lines) file << line << '\n';
        LIBERAFX_CHECK(file.good());
        return 0;
    }
    auto file = std::ifstream{argv[1]};
    auto recorded = std::vector<std::string>{};
    for (auto line = std::string{}; std::getline(file, line);)
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.front() != '#') recorded.push_back(line);
    }
    if (recorded.size() != lines.size()) std::fprintf(stderr, "%zu recorded lines, %zu results\n", recorded.size(), lines.size()), ++wrong;
    for (auto index = std::size_t{}; index < std::min(recorded.size(), lines.size()); ++index)
        if (recorded[index] != lines[index]) std::fprintf(stderr, "recorded %s\n     now %s\n", recorded[index].c_str(), lines[index].c_str()), ++wrong;
    return wrong == 0 ? 0 : 1;
}
} // namespace liberafx::formula_tests

int main(int argc, char** argv) { return liberafx::formula_tests::run(argc, argv); }
