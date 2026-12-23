// #291 (docs/design/shared-contracts.md section 4): the C ABI the converter and its tests use instead of their own
// maths. libera_vm_evaluate gives evaluateReference's bits; libera_curve_sample is the authored F-Curve the editor
// bakes tables from.
#include "liberafx/LiberaFX.h"
#include "../../Source/Vm/LbVmReference.h"
#include "../../Source/Math/LbRandomMath.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int failures = 0;

static void require(bool condition, const char* what)
{
    if (condition) return;
    ++failures;
    std::printf("FAILED: %s\n", what);
}

static auto findOp(const char* id) -> uint16_t
{
    for (auto op = 1u; op < libera_vm_operation_count(); ++op)
    {
        LiberaVmOperationInfo info{};
        if (libera_vm_operation_info(static_cast<uint16_t>(op), &info) == LIBERA_OK && std::strcmp(info.id, id) == 0)
            return static_cast<uint16_t>(op);
    }
    return 0;
}

static auto sameBits(float a, float b) -> bool
{
    return std::memcmp(&a, &b, sizeof a) == 0;
}

int main()
{
    using namespace liberafx::vm;
    require(libera_vm_operation_count() == kLbVmOpCount, "operation count");
    LiberaVmOperationInfo info{};
    require(libera_vm_operation_info(0, &info) == LIBERA_INVALID_ARGUMENT, "op 0 refused");
    require(libera_vm_operation_info(static_cast<uint16_t>(kLbVmOpCount), &info) == LIBERA_INVALID_ARGUMENT, "op past the table refused");
    const auto add = findOp("AddF3");
    require(add == static_cast<uint16_t>(LbVmOp::AddF3), "AddF3 found by id with its generated number");
    require(libera_vm_operation_info(add, &info) == LIBERA_OK && std::strcmp(info.operation, "Add") == 0 &&
                info.inputCount == 2 && info.inputWords == 6 && info.resultWords == 3 &&
                info.inputTypes[0] == static_cast<uint8_t>(LbVmType::Float3),
        "AddF3 info");

    // Every table operation over a few lanes gives evaluateReference's bits.
    const float samples[] = {0.0f, -0.0f, 1.0f, -2.5f, 3.0e-39f, 1.0e30f, 0.33f, 7.0f};
    for (auto op = 1u; op < kLbVmOpCount; ++op)
    {
        const auto& table = kLbVmOperations[op];
        constexpr auto lanes = 3u;
        std::vector<float> inputs(std::size_t{table.inputWords} * lanes);
        for (auto word = 0u; word < inputs.size(); ++word) inputs[word] = samples[(word * 5u + op) % 8u];
        std::vector<float> result(std::size_t{table.resultWords} * lanes, 99.0f);
        auto failed = ~0u;
        const auto status = libera_vm_evaluate(static_cast<uint16_t>(op), inputs.data(), table.inputWords, result.data(),
            table.resultWords, lanes, &failed);
        for (auto lane = 0u; lane < lanes; ++lane)
        {
            const float* operands[kLbVmMaxInputs]{};
            auto cursor = inputs.data() + std::size_t{lane} * table.inputWords;
            for (auto index = 0u; index < table.inputCount; ++index)
            {
                operands[index] = cursor;
                cursor += kLbVmTypeWords[static_cast<std::size_t>(table.inputs[index])];
            }
            std::vector<float> expected(table.resultWords);
            const auto ok = evaluateReference(static_cast<LbVmOp>(op), operands, expected.data());
            if (!ok) require(status == LIBERA_ARITHMETIC_OVERFLOW && failed <= lane, table.id);
            for (auto word = 0u; word < table.resultWords; ++word)
                require(sameBits(result[std::size_t{lane} * table.resultWords + word], expected[word]), table.id);
        }
    }
    const auto divide = findOp("DivideI32");
    const float zeroDivide[] = {int32ToWord(7), int32ToWord(0)};
    float quotient = 5.0f;
    auto failedLane = ~0u;
    require(libera_vm_evaluate(divide, zeroDivide, 2, &quotient, 1, 1, &failedLane) == LIBERA_ARITHMETIC_OVERFLOW &&
                failedLane == 0 && quotient == 0.0f,
        "Int32 division by zero reported");
    require(libera_vm_evaluate(add, zeroDivide, 2, &quotient, 1, 1, nullptr) == LIBERA_INVALID_ARGUMENT, "word count checked");

    // Authored curves.
    const LiberaCurveKey steps[] = {{0, 1, 0, 0, 1.0 / 3, 1.0 / 3, 0, 0}, {1, 5, 0, 0, 1.0 / 3, 1.0 / 3, 1, 0},
                                    {2, 9, 0, 0, 1.0 / 3, 1.0 / 3, 2, 0}, {3, 3, 2, 0, 1.0 / 3, 1.0 / 3, 0, 0}};
    const double times[] = {-1, 0, 0.5, 1, 1.5, 2.5, 3, 4};
    double values[8]{};
    require(libera_curve_sample(steps, 4, times, values, 8) == LIBERA_OK, "curve sample");
    require(values[0] == 1 && values[1] == 1 && values[2] == 1 && values[3] == 5 && values[4] == 7 && values[6] == 3 &&
                values[7] == 3,
        "constant holds its left value up to the right key, then linear");
    const auto t = 0.5, span = 1.0;
    const auto hermite = (2 * t * t * t - 3 * t * t + 1) * 9.0 + (t * t * t - 2 * t * t + t) * span * 0.0 +
                         (-2 * t * t * t + 3 * t * t) * 3.0 + (t * t * t - t * t) * span * 2.0;
    require(values[5] == hermite, "unweighted cubic is Hermite");
    const LiberaCurveKey weighted[] = {{0, 0, 0, 1, 0.33, 0.8, 2, 0}, {1, 1, 1, 0, 0.6, 0.33, 2, 0}};
    double previous = -1;
    for (auto step = 0; step <= 64; ++step)
    {
        const double time = step / 64.0;
        double value = 0;
        require(libera_curve_sample(weighted, 2, &time, &value, 1) == LIBERA_OK && value >= previous - 1e-12 &&
                    value >= -1e-12 && value <= 1 + 1e-12,
            "weighted cubic stays monotonic between flat ends");
        previous = value;
    }
    const LiberaCurveKey unsorted[] = {{1, 0, 0, 0, 1.0 / 3, 1.0 / 3, 1, 0}, {0.5, 1, 0, 0, 1.0 / 3, 1.0 / 3, 1, 0}};
    require(libera_curve_sample(unsorted, 2, times, values, 1) == LIBERA_INVALID_ARGUMENT, "keys must be in time order");
    // A jump: two keys at one time. The segment ending there gives the value at that time; after it the next one.
    const LiberaCurveKey jump[] = {{0, 0, 0, 0, 1.0 / 3, 1.0 / 3, 1, 0}, {1, 2, 0, 0, 1.0 / 3, 1.0 / 3, 1, 0},
        {1, 5, 0, 0, 1.0 / 3, 1.0 / 3, 1, 0}, {2, 5, 0, 0, 1.0 / 3, 1.0 / 3, 1, 0}};
    const double jumpTimes[] = {0.5, 1.0, 1.5};
    double jumpValues[3]{};
    require(libera_curve_sample(jump, 4, jumpTimes, jumpValues, 3) == LIBERA_OK && jumpValues[0] == 1 && jumpValues[1] == 2 &&
        jumpValues[2] == 5, "two keys at one time");
    double empty = 7;
    require(libera_curve_sample(nullptr, 0, times, &empty, 1) == LIBERA_OK && empty == 0, "no keys gives zero");
    // The weighted expansion: the weighted segment of `weighted` becomes 16 unweighted cubic segments whose keys lie on
    // the authored curve; an unweighted curve keeps its keys; the count is reported before any output is written.
    std::uint32_t expandedCount = 0;
    require(libera_curve_expand_weighted(weighted, 2, nullptr, nullptr, 0, &expandedCount) == LIBERA_OK && expandedCount == 17,
        "weighted expansion counts 2 + 15 keys");
    LiberaCurveKey expanded[17]{};
    std::uint32_t sources[17]{};
    require(libera_curve_expand_weighted(weighted, 2, expanded, sources, 16, &expandedCount) == LIBERA_INVALID_ARGUMENT,
        "weighted expansion refuses too small a capacity");
    require(libera_curve_expand_weighted(weighted, 2, expanded, sources, 17, &expandedCount) == LIBERA_OK && sources[0] == 0 &&
            sources[16] == 1 && expanded[16].time == 1 && expanded[16].value == 1,
        "weighted expansion keeps the authored keys");
    for (auto index = 1; index < 16; ++index)
    {
        double onCurve = 0;
        require(sources[index] == UINT32_MAX && expanded[index].interpolation == 2 && expanded[index].inWeight == 1.0 / 3 &&
                    expanded[index].outWeight == 1.0 / 3 && expanded[index].time > expanded[index - 1].time &&
                    libera_curve_sample(weighted, 2, &expanded[index].time, &onCurve, 1) == LIBERA_OK &&
                    std::abs(onCurve - expanded[index].value) < 1e-6,
            "weighted expansion adds unweighted keys on the curve");
    }
    require(libera_curve_expand_weighted(jump, 4, expanded, sources, 17, &expandedCount) == LIBERA_OK && expandedCount == 4 &&
            sources[3] == 3,
        "an unweighted curve keeps its keys");
    // Built-in nodes: Saturate (…37) and Lerp (…15) as the VM calls them; an unknown type is refused.
    const uint8_t saturate[16] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44, 0, 0, 0, 0, 0, 0x37};
    const uint8_t lerp[16] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44, 0, 0, 0, 0, 0, 0x15};
    const float over = 1.5f;
    float clamped = -1.0f;
    require(libera_builtin_node_evaluate(saturate, &over, 1, &clamped, 1) == LIBERA_OK && clamped == 1.0f, "Saturate");
    const float lerpInputs[] = {2.0f, 6.0f, 0.25f};
    float mixed = 0.0f;
    require(libera_builtin_node_evaluate(lerp, lerpInputs, 3, &mixed, 1) == LIBERA_OK && mixed == 3.0f, "Lerp");
    require(libera_builtin_node_evaluate(saturate, lerpInputs, 3, &mixed, 1) == LIBERA_INVALID_ARGUMENT, "input words checked");
    const uint8_t unknown[16] = {1};
    require(libera_builtin_node_evaluate(unknown, &over, 1, &clamped, 1) == LIBERA_NODE_NOT_FOUND, "unknown node refused");

    // The shared random rule.
    require(libera_random_word(7, 11, 13) == liberafx::math::randomWord(7, 11, 13) &&
                libera_random_unit(7, 11, 13) == liberafx::math::randomUnit(7, 11, 13) &&
                libera_random_instance_system_seed(1, 5) == liberafx::math::instanceSystemSeed(1, 5) &&
                libera_random_particle_seed(9, 0x100000003ull) == liberafx::math::particleSeed(9, 0x100000003ull) &&
                libera_random_initial_game_seed() == liberafx::math::kLbInitialGameSeed &&
                libera_random_play_seed(5, 1) == liberafx::math::playSeed(5, 1) &&
                libera_random_truly_random_seed(9, 0) == liberafx::math::GameSeed{0, 0, 0, 9}.nextTrulyRandom(false),
        "random rule");
    if (failures != 0) return 1;
    std::printf("Interop math checks passed.\n");
    return 0;
}
