// #395: the operations of Core/Shared/Vm/Formulas.lsl against their recorded results (FormulaReference.txt): the CPU VM's
// nodes, one by one and as a batch, give the recorded bits or the recorded error; the shader's text gives the same values
// within the operation's tolerance, and 0 for an error.
//   liberafx_formula_tests FILE            compares
//   liberafx_formula_tests FILE --write    records. Only together with a decision that a result may change
//   liberafx_formula_tests FILE --write-shader    writes what the shader's text gives, to compare two versions of it
//   liberafx_formula_tests FILE --time     nanoseconds for each particle of a batch, for work on the kernels
#include "../../Source/Vm/LbVmFormulas.generated.h"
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

struct Case final
{
    float inputs[4]{};
    Result status = Result::Ok;
    float value = 0;
};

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

auto nodeOf(const LbVmFormulaInfo& formula) -> const CustomNodeDescriptor&
{
    const std::uint8_t prefix[] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44, 0, 0, 0, 0, 0};
    auto count = std::size_t{};
    const auto* nodes = builtinNodes(count);
    const auto* found = std::find_if(nodes, nodes + count, [&](const CustomNodeDescriptor& node)
        { return std::memcmp(node.typeId, prefix, sizeof prefix) == 0 && node.typeId[15] == formula.node; });
    LIBERAFX_CHECK(found != nodes + count && found->inputCount == formula.inputCount);
    return *found;
}

// 0 and -0, ties, whole numbers, the neighbours of 0 and 1, denormals, the limits, what is not finite, and a spread between.
auto inputsOf(const LbVmFormulaInfo& formula) -> std::vector<Case>
{
    const std::uint32_t edges[] = {0x00000000, 0x80000000, 0x3f800000, 0xbf800000, 0x3f000000, 0xbf000000, 0x40200000, 0x7f7fffff,
        0xff7fffff, 0x7f800000, 0xff800000, 0x7fc00000, 0x3f7fffff, 0x3f800001, 0xbf7fffff, 0x00000001, 0x80000001, 0x007fffff,
        0x00800000, 0x80800000, 0x3fc00000, 0xbfc00000, 0xc0200000, 0x4b000001, 0xcb000001, 0x4b7fffff, 0x3effffff, 0xb2800000,
        0x3f000001, 0xbeffffff, 0x40000000, 0xc0000000, 0x3fffffff, 0x40000001, 0xbfffffff, 0xc0000001, 0x4affffff, 0xcaffffff,
        0x4b800000, 0x33800000, 0xb3000000, 0xb3800000, 0x807fffff, 0xffc00000};
    auto values = std::vector<float>{};
    const auto edgeCount = formula.inputCount == 1 ? std::size(edges) : std::size_t{formula.inputCount == 2 ? 20u : 12u};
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
                cases.push_back({{x, low, high, 0}});
        }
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

void evaluateNode(const CustomNodeDescriptor& node, Case& entry)
{
    auto inputs = std::vector<float>(16);
    for (auto input = 0u; input < node.inputCount; ++input) inputs[input * 4] = entry.inputs[input];
    auto outputs = std::vector<float>(4);
    entry.status = runtime_test_fixture::invokeCustom(node, inputs, outputs);
    entry.value = entry.status == Result::Ok ? outputs[0] : 0;
}

auto evaluateBatch(const CustomNodeDescriptor& node, const std::vector<Case>& cases, std::vector<float>& output, int repeats = 1,
    bool inputsFinite = false) -> Result
{
    auto columns = std::vector<std::vector<float>>(node.inputCount);
    auto inputs = std::vector<const float*>(node.inputCount);
    auto slots = std::vector<CustomValueSlot>(node.inputCount);
    for (auto input = 0u; input < node.inputCount; ++input)
    {
        for (const auto& entry : cases) columns[input].push_back(entry.inputs[input]);
        inputs[input] = columns[input].data();
        slots[input] = {1, 0, 1, input * 4};
    }
    auto outputSlot = CustomValueSlot{1, 0, 1, 0};
    output.assign(cases.size(), 0);
    float* outputs[1] = {output.data()};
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

auto finiteInputs(const CustomNodeDescriptor& node, const Case& entry) -> bool
{
    return std::all_of(entry.inputs, entry.inputs + node.inputCount, [](float value) { return std::isfinite(value); });
}

// One particle's error, at any place of a block, is the error of the whole block: an input that is not finite (NaN and
// both infinities, in every input) and an input that the operation does not allow. The second also when the batch plan
// knows that the inputs are finite (inputsFinite, #270) and the loop does not look at them.
void errorsInBlocks(const CustomNodeDescriptor& node, const std::vector<Case>& cases, const std::vector<Case>& valid)
{
    auto block = std::vector<Case>(valid.begin(), valid.begin() + 32);
    auto output = std::vector<float>{};
    auto notFinite = 0;
    for (const auto& entry : cases)
    {
        if (entry.status == Result::Ok) continue;
        const auto finite = finiteInputs(node, entry);
        notFinite += finite ? 0 : 1;
        LIBERAFX_CHECK(finite || entry.status == Result::NonFinite);
        for (const auto place : {0u, 13u, 31u})
        {
            const auto kept = std::exchange(block[place], entry);
            LIBERAFX_CHECK(evaluateBatch(node, block, output) == entry.status);
            if (finite) LIBERAFX_CHECK(evaluateBatch(node, block, output, 1, true) == entry.status);
            block[place] = kept;
        }
    }
    LIBERAFX_CHECK(notFinite != 0);
    // Two errors: the first particle decides.
    const auto first = std::find_if(cases.begin(), cases.end(), [&](const Case& entry) { return entry.status != Result::Ok && finiteInputs(node, entry); });
    const auto second = std::find_if(cases.begin(), cases.end(), [&](const Case& entry) { return !finiteInputs(node, entry); });
    if (first == cases.end()) return;
    block[5] = *first, block[20] = *second;
    LIBERAFX_CHECK(evaluateBatch(node, block, output) == first->status);
    std::swap(block[5], block[20]);
    LIBERAFX_CHECK(evaluateBatch(node, block, output) == Result::NonFinite);
}

// The loop does not look at the results of an operation with `result: finite`. So its promise is tested over all sizes of
// numbers: the batch gives the scalar call's status and bits, and finite inputs have a result or the operation's own error.
void finiteResults(const LbVmFormulaInfo& formula, const CustomNodeDescriptor& node)
{
    auto state = 3950u;
    auto output = std::vector<float>{};
    for (auto index = 0; index < 200000; ++index)
    {
        auto entry = Case{};
        for (auto input = 0u; input < node.inputCount; ++input)
        {
            state = state * 1664525u + 1013904223u;
            entry.inputs[input] = fromBits(state ^ state >> 15);
        }
        evaluateNode(node, entry);
        LIBERAFX_CHECK(evaluateBatch(node, {entry}, output) == entry.status);
        if (entry.status == Result::Ok) LIBERAFX_CHECK(bitsOf(output[0]) == bitsOf(entry.value));
        if (!finiteInputs(node, entry)) continue;
        LIBERAFX_CHECK(entry.status == Result::Ok || entry.status == formula.error || !formula.finite);
        LIBERAFX_CHECK(evaluateBatch(node, {entry}, output, 1, true) == entry.status);
    }
}

auto lineOf(const LbVmFormulaInfo& formula, const Case& entry) -> std::string
{
    char text[32];
    auto line = std::string{formula.name};
    for (auto input = 0u; input < formula.inputCount; ++input)
    {
        std::snprintf(text, sizeof text, " %08x", bitsOf(entry.inputs[input]));
        line += text;
    }
    std::snprintf(text, sizeof text, " = %08x", bitsOf(entry.value));
    line += entry.status == Result::Ok ? text : entry.status == Result::NonFinite ? " = NonFinite"
        : entry.status == Result::DivideByZero ? " = DivideByZero" : " = InvalidArgument";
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
auto shaderValue(const LbVmFormulaInfo& formula, const Case& entry) -> float
{
    const std::uint32_t instruction[8] = {formula.gpuInstruction, 0, 0, 1, 2, 3, 0, 0};
    std::uint32_t operands[16]{};
    for (auto operand = 0u; operand < formula.operandCount; ++operand) operands[operand * 4] = bitsOf(entry.inputs[formula.packet[operand]]);
    std::uint32_t result[4]{};
    LIBERAFX_CHECK(libera_gpu_pure_operation(instruction, operands, nullptr, 0, result) == LIBERA_OK);
    return fromBits(result[0]);
}

auto compareShader(const LbVmFormulaInfo& formula, const Case& entry) -> bool
{
    if (formula.fixedInput != vm_formula::kLbVmNoInput && entry.inputs[formula.fixedInput] != formula.fixedValue) return true;
    const auto value = shaderValue(formula, entry);
    const auto difference = steps(value) - steps(entry.value);
    if (std::max(difference, -difference) <= static_cast<std::int64_t>(formula.gpuTolerance)) return true;
    std::fprintf(stderr, "%s: the shader gives %08x\n", lineOf(formula, entry).c_str(), bitsOf(value));
    return false;
}
#endif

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
        const auto& node = nodeOf(formula);
        auto cases = std::vector<Case>{};
        for (auto index = 0; index < 1024; ++index) cases.push_back({{0.001f * static_cast<float>(index), 0.2f, 0.8f, 0}});
        auto output = std::vector<float>{};
        auto best = 1e30;
        for (auto round = 0; round < 15; ++round)
        {
            constexpr auto repeats = 2000;
            const auto start = std::chrono::steady_clock::now();
            if (node.functionBatch != nullptr) LIBERAFX_CHECK(evaluateBatch(node, cases, output, repeats) == Result::Ok);
            else
            {
                alignas(16) float in[16]{}, out[4]{};
                CustomValueSlot slots[4]{{1, 0, 1, 0}, {1, 0, 1, 4}, {1, 0, 1, 8}, {1, 0, 1, 12}};
                auto invocation = CustomNodeInvocation{};
                invocation.inputs = in, invocation.inputCount = node.inputCount, invocation.inputSlots = slots;
                invocation.outputs = out, invocation.outputCount = 1, invocation.outputSlots = slots;
                for (auto repeat = 0; repeat < repeats; ++repeat)
                    for (const auto& entry : cases)
                    {
                        in[0] = entry.inputs[0], in[4] = entry.inputs[1], in[8] = entry.inputs[2];
                        LIBERAFX_CHECK(node.function(invocation) == Result::Ok);
                    }
            }
            const auto end = std::chrono::steady_clock::now();
            best = std::min(best, std::chrono::duration<double, std::nano>(end - start).count() / (repeats * 1024.0));
        }
        std::printf("%-12s %.3f ns a particle%s\n", formula.name, best, node.functionBatch ? "" : " (no batch form)");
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
        const auto& node = nodeOf(formula);
        auto cases = inputsOf(formula);
        auto valid = std::vector<Case>{};
        for (auto& entry : cases)
        {
            evaluateNode(node, entry);
#ifdef LIBERAFX_FORMULA_TESTS_GPU
            if (mode == "--write-shader") entry.value = shaderValue(formula, entry), entry.status = Result::Ok;
#endif
            lines.push_back(lineOf(formula, entry));
            if (entry.status == Result::Ok) valid.push_back(entry);
            if (writes) continue;
            auto output = std::vector<float>{};
            LIBERAFX_CHECK(evaluateBatch(node, {entry}, output) == entry.status);
#ifdef LIBERAFX_FORMULA_TESTS_GPU
            wrong += compareShader(formula, entry) ? 0 : 1;
#endif
        }
        if (writes) continue;
        auto output = std::vector<float>{};
        LIBERAFX_CHECK(evaluateBatch(node, valid, output) == Result::Ok);
        for (auto index = std::size_t{}; index < valid.size(); ++index) LIBERAFX_CHECK(bitsOf(output[index]) == bitsOf(valid[index].value));
        errorsInBlocks(node, cases, valid);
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
