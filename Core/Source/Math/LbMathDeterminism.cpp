#include "LbFloatPolicy.h"
#include "liberafx/engine/Math/LbMathDeterminism.h"
#include "../Vm/LbVmReference.h"
#include "LbDeterministicMath.h"
#include "LbFastMath.h"
#include "LbTypedMath.h"

#include <array>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <limits>

// #144 golden-bits check. The inputs come from an integer hash and exact conversions, so every platform builds the
// same inputs; the digests then compare the outputs bit for bit.
namespace liberafx::math
{
namespace math_determinism_detail
{
// Recorded on Windows x64 (MSVC 19.52, /fp:precise) when the library was written, 2026-12-12. Change them only
// together with a deliberate change of a formula, and say so in the commit. 2026-12-15: re-recorded once for the Fast
// functions (FSin family: FSin, FCos, FTan, FExp, FLog, FAtan2, FPow) added to both lists and their FMA-proof 2 pi
// wrap of huge angles; the 17 accurate function digests did not change. 2026-12-23: operations re-recorded for the
// Select operations (#359); without them the digest is still 0xa1df1d4c0ae84543.
// 2026-12-26: operations re-recorded for the one source of the rotations (#562, Core/Shared/Vm/Rotations.lsl). InverseM44,
// ComposeTransform and QuaternionFromEuler differ only in the sign of a zero; QuaternionInverse, ToEuler, AxisAngle, Slerp
// and RotateVector are now calculated in double and rounded once. The other digests did not change.
constexpr std::uint64_t goldenFunctions = 0x25e3217b3d56e048ull;
constexpr std::uint64_t goldenOperations = 0x07081ab1ef0a7f0full;
constexpr auto functionSamples = 4096u;
constexpr auto operationSamples = 256u;
constexpr auto fnvOffset = 14695981039346656037ull;
constexpr auto fnvPrime = 1099511628211ull;

struct Digest final
{
    std::uint64_t value = fnvOffset;
    void byte(std::uint8_t data) noexcept { value = (value ^ data) * fnvPrime; }
    void word(std::uint32_t data) noexcept
    {
        for (auto shift = 0u; shift < 32; shift += 8) byte(static_cast<std::uint8_t>(data >> shift));
    }
    void floatBits(float data) noexcept
    {
        auto bits = std::uint32_t{0x7fc00000u};
        if (!std::isnan(data)) std::memcpy(&bits, &data, sizeof(bits));
        word(bits);
    }
    void wide(std::uint64_t data) noexcept
    {
        word(static_cast<std::uint32_t>(data));
        word(static_cast<std::uint32_t>(data >> 32));
    }
};

struct Generator final
{
    std::uint64_t state = 0;
    auto next() noexcept -> std::uint64_t
    {
        auto z = (state += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    // Exact: a 24-bit integer times 2^-24, then one rounding per float operation.
    auto uniform(float low, float high) noexcept -> float
    {
        const auto unit = static_cast<float>(next() >> 40) * 0x1p-24f;
        return low + unit * (high - low);
    }
    auto logUniform() noexcept -> float
    {
        const auto exponent = static_cast<int>(next() % 61) - 30;
        const auto mantissa = 1.0f + static_cast<float>(next() >> 41) * 0x1p-23f;
        const auto value = std::ldexp(mantissa, exponent);
        return (next() & 1) ? -value : value;
    }
    auto rawBits() noexcept -> float
    {
        const auto bits = static_cast<std::uint32_t>(next());
        auto value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
};

constexpr std::array<float, 28> specials{0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.0f, 3.14159265f, -3.14159265f,
    1.57079633f, 90.0f, 180.0f, 360.0f, -270.0f, 1e-30f, 1e30f, FLT_MIN, std::numeric_limits<float>::denorm_min(),
    FLT_MAX, -FLT_MAX, std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
    std::numeric_limits<float>::quiet_NaN(), 88.7f, -103.9f, 1e6f, 1e10f, 1e38f};

auto sample(Generator& generator, std::uint32_t index) noexcept -> float
{
    if (index < specials.size()) return specials[index];
    switch (index % 4)
    {
    case 0: return generator.uniform(-10.0f, 10.0f);
    case 1: return generator.uniform(-1.0f, 1.0f);
    case 2: return generator.logUniform();
    default: return generator.rawBits();
    }
}

auto functionDigest(std::uint32_t function) noexcept -> std::uint64_t
{
    namespace det = deterministic;
    namespace fst = fast;
    auto first = Generator{0x1000u + function};
    auto second = Generator{0x2000u + function};
    auto digest = Digest{};
    for (auto index = 0u; index < functionSamples; ++index)
    {
        const auto x = sample(first, index);
        const auto y = sample(second, (index * 7u + 3u) % functionSamples);
        switch (function)
        {
        case 0: digest.floatBits(det::sin(x)); break;
        case 1: digest.floatBits(det::cos(x)); break;
        case 2: digest.floatBits(det::tan(x)); break;
        case 3: digest.floatBits(det::asin(x)); break;
        case 4: digest.floatBits(det::acos(x)); break;
        case 5: digest.floatBits(det::atan(x)); break;
        case 6: digest.floatBits(det::atan2(x, y)); break;
        case 7: digest.floatBits(det::exp(x)); break;
        case 8: digest.floatBits(det::exp2(x)); break;
        case 9: digest.floatBits(det::log(x)); break;
        case 10: digest.floatBits(det::log2(x)); break;
        case 11: digest.floatBits(det::log10(x)); break;
        case 12: digest.floatBits(det::pow(x, y)); break;
        case 13: digest.floatBits(det::cbrt(x)); break;
        case 14: digest.floatBits(det::hypot(x, y)); break;
        case 15: digest.floatBits(det::sqrt(x)); break;
        case 17: digest.floatBits(fst::sin(x)); break;
        case 18: digest.floatBits(fst::cos(x)); break;
        case 19: digest.floatBits(fst::tan(x)); break;
        case 20: digest.floatBits(fst::exp(x)); break;
        case 21: digest.floatBits(fst::log(x)); break;
        case 22: digest.floatBits(fst::pow(x, y)); break;
        case 23: digest.floatBits(fst::atan2(x, y)); break;
        default:
        {
            auto sine = 0.0f, cosine = 0.0f;
            det::sinCosDegrees(x, sine, cosine);
            digest.floatBits(sine);
            digest.floatBits(cosine);
            break;
        }
        }
    }
    return digest.value;
}

auto matrixSample(Generator& generator, std::uint32_t index, vm::LbVmType type, float* words) noexcept
{
    const auto trs = [&generator](float translationRange, bool singular) noexcept
    {
        const auto position = LbFloat3{generator.uniform(-translationRange, translationRange),
                                       generator.uniform(-translationRange, translationRange),
                                       generator.uniform(-translationRange, translationRange)};
        const auto rotation = LbFloat3{generator.uniform(-360.0f, 360.0f), generator.uniform(-360.0f, 360.0f),
                                       generator.uniform(-360.0f, 360.0f)};
        auto scale = LbFloat3{generator.uniform(0.1f, 3.0f), generator.uniform(0.1f, 3.0f), generator.uniform(0.1f, 3.0f)};
        if (generator.next() & 1) scale[0] = -scale[0];
        if (singular) scale[generator.next() % 3] = 0.0f;
        return typed::makeTransform(position, rotation, scale);
    };
    auto affine = LbMatrix3x4{};
    const auto kind = index % 4;
    if (kind == 0)
    {
        for (auto& value : affine) value = generator.uniform(-4.0f, 4.0f);
    }
    else
    {
        affine = trs(kind == 3 ? 100000.0f : 10.0f, kind == 2);
    }
    if (type == vm::LbVmType::Matrix3x3)
    {
        const auto linear = typed::toMatrix3x3(affine);
        std::memcpy(words, linear.data(), sizeof(linear));
    }
    else if (type == vm::LbVmType::Matrix3x4)
    {
        std::memcpy(words, affine.data(), sizeof(affine));
    }
    else
    {
        auto full = typed::toMatrix4x4(affine);
        if (kind == 0)
        {
            for (auto column = 0u; column < 4; ++column) full[12 + column] = generator.uniform(-1.0f, 1.0f);
        }
        std::memcpy(words, full.data(), sizeof(full));
    }
}

void operandSample(Generator& generator, std::uint32_t index, vm::LbVmOp op, std::uint32_t operand, vm::LbVmType type,
                   float* words) noexcept
{
    switch (type)
    {
    case vm::LbVmType::Int32:
        if (op == vm::LbVmOp::ComposeTransform) words[0] = vm::int32ToWord(static_cast<std::int32_t>(index % 7));
        else if (index % 16 == 0) words[0] = vm::int32ToWord(index % 32 == 0 ? std::numeric_limits<std::int32_t>::min() : 0);
        else words[0] = vm::int32ToWord(static_cast<std::int32_t>(generator.next() % 2001) - 1000);
        return;
    case vm::LbVmType::Matrix3x3:
    case vm::LbVmType::Matrix3x4:
    case vm::LbVmType::Matrix4x4:
        matrixSample(generator, index + operand, type, words);
        return;
    default:
        for (auto lane = 0u; lane < vm::kLbVmTypeWords[static_cast<unsigned>(type)]; ++lane)
        {
            words[lane] = index % 16 == 0 ? specials[(index / 16 + lane) % specials.size()]
                                          : generator.uniform(-10.0f, 10.0f);
        }
        return;
    }
}

auto operationDigest(vm::LbVmOp op) noexcept -> std::uint64_t
{
    const auto& info = vm::kLbVmOperations[static_cast<unsigned>(op)];
    auto generator = Generator{0x3000u + static_cast<unsigned>(op)};
    auto digest = Digest{};
    for (auto index = 0u; index < operationSamples; ++index)
    {
        float operands[vm::kLbVmMaxInputs][16]{};
        const float* inputs[vm::kLbVmMaxInputs]{};
        for (auto operand = 0u; operand < info.inputCount; ++operand)
        {
            operandSample(generator, index, op, operand, info.inputs[operand], operands[operand]);
            inputs[operand] = operands[operand];
        }
        float result[64]{};
        digest.byte(vm::evaluateReference(op, inputs, result) ? 1 : 0);
        for (auto word = 0u; word < info.resultWords; ++word) digest.floatBits(result[word]);
    }
    return digest.value;
}

auto contractionOff() noexcept -> bool
{
    const auto single = deterministic::contractionProbe(1.0f + 0x1p-12f, 1.0f + 0x1p-13f, -(1.0f + 0x1p-12f + 0x1p-13f));
    const auto wide = deterministic::contractionProbe(1.0 + 0x1p-27, 1.0 + 0x1p-28, -(1.0 + 0x1p-27 + 0x1p-28));
    return single == 0.0f && wide == 0.0;
}
} // namespace math_determinism_detail

auto mathFunctionName(std::uint32_t index) noexcept -> const char*
{
    constexpr const char* names[kLbMathFunctionCount] = {"sin", "cos", "tan", "asin", "acos", "atan", "atan2",
        "exp", "exp2", "log", "log2", "log10", "pow", "cbrt", "hypot", "sqrt", "sinCosDegrees", "FSin", "FCos", "FTan",
        "FExp", "FLog", "FPow", "FAtan2"};
    return index < kLbMathFunctionCount ? names[index] : "";
}

auto mathFunctionDigest(std::uint32_t index) noexcept -> std::uint64_t
{
    return index < kLbMathFunctionCount ? math_determinism_detail::functionDigest(index) : 0;
}

auto vmOperationDigest(vm::LbVmOp op) noexcept -> std::uint64_t
{
    const auto index = static_cast<unsigned>(op);
    return index > 0 && index < vm::kLbVmOpCount ? math_determinism_detail::operationDigest(op) : 0;
}

auto checkMathDeterminism() noexcept -> LbMathDeterminismReport
{
    auto report = LbMathDeterminismReport{};
    auto functions = math_determinism_detail::Digest{};
    for (auto index = 0u; index < kLbMathFunctionCount; ++index) functions.wide(mathFunctionDigest(index));
    auto operations = math_determinism_detail::Digest{};
    for (auto index = 1u; index < vm::kLbVmOpCount; ++index)
    {
        operations.wide(vmOperationDigest(static_cast<vm::LbVmOp>(index)));
    }
    report.functions = functions.value;
    report.operations = operations.value;
    report.expectedFunctions = math_determinism_detail::goldenFunctions;
    report.expectedOperations = math_determinism_detail::goldenOperations;
    report.contractionOff = math_determinism_detail::contractionOff();
    report.matches = report.contractionOff && report.functions == report.expectedFunctions &&
                     report.operations == report.expectedOperations;
    return report;
}
} // namespace liberafx::math
