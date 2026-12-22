#include "../Math/LbFloatPolicy.h"
#include "LbVmReference.h"
#include "../Math/LbDeterministicMath.h"
#include "../Math/LbFastMath.h"
#include "../Math/LbTypedMath.h"

#include <array>
#include <cstddef>
#include <utility>

#if defined(_MSC_VER)
#define LIBERAFX_VM_REFERENCE_INLINE __forceinline
#else
#define LIBERAFX_VM_REFERENCE_INLINE inline __attribute__((always_inline))
#endif
#include <cstring>
#include <limits>

namespace liberafx::vm
{
namespace vm_reference_detail
{
using namespace liberafx::math;
namespace det = liberafx::math::deterministic;
namespace fast = liberafx::math::fast;

template <std::size_t size>
auto load(const float* words) noexcept -> std::array<float, size>
{
    auto value = std::array<float, size>{};
    for (auto index = 0u; index < size; ++index) value[index] = words[index];
    return value;
}

template <std::size_t size>
void store(float* words, const std::array<float, size>& value) noexcept
{
    for (auto index = 0u; index < size; ++index) words[index] = value[index];
}

template <std::size_t size, typename Operation>
void componentwise(const float* const* in, float* out, Operation operation) noexcept
{
    for (auto lane = 0u; lane < size; ++lane) out[lane] = operation(in[0][lane], in[1][lane]);
}

template <std::size_t size, typename Operation>
void withScalar(const float* const* in, float* out, Operation operation) noexcept
{
    for (auto lane = 0u; lane < size; ++lane) out[lane] = operation(in[0][lane], in[1][0]);
}

// Int32: two's complement; overflow and division by zero are errors, as in the current VM.
auto int32Operation(LbVmOp op, std::int32_t a, std::int32_t b, std::int32_t& result) noexcept -> bool
{
    auto wide = std::int64_t{};
    switch (op)
    {
    case LbVmOp::AddI32: wide = std::int64_t{a} + b; break;
    case LbVmOp::SubtractI32: wide = std::int64_t{a} - b; break;
    case LbVmOp::MultiplyI32: wide = std::int64_t{a} * b; break;
    default:
        if (b == 0 || (a == std::numeric_limits<std::int32_t>::min() && b == -1)) return false;
        wide = a / b;
        break;
    }
    if (wide < std::numeric_limits<std::int32_t>::min() || wide > std::numeric_limits<std::int32_t>::max()) return false;
    result = static_cast<std::int32_t>(wide);
    return true;
}

auto validWord(bool valid) noexcept -> float
{
    return valid ? 1.0f : 0.0f;
}

// Moves keep the exact bits (Int32 words travel in float storage).
void copyWords(const float* source, float* target, std::size_t count) noexcept
{
    std::memcpy(target, source, count * sizeof(float));
}

// Mask: in[1] holds the channel index (0..3) of each output lane; anything else is an error.
auto mask(const float* const* in, float* out, unsigned width) noexcept -> bool
{
    for (auto lane = 0u; lane < width; ++lane)
    {
        const auto channel = in[1][lane];
        if (!(channel == 0.0f || channel == 1.0f || channel == 2.0f || channel == 3.0f)) return false;
        out[lane] = in[0][static_cast<unsigned>(channel)];
    }
    return true;
}

// Matrix Axes: the columns of the linear part and the translation column (zero for 3x3).
void axes(const float* matrix, unsigned stride, bool translation, float* out) noexcept
{
    for (auto column = 0u; column < 4; ++column)
    {
        for (auto row = 0u; row < 3; ++row)
        {
            out[column * 4 + row] = column < 3 || translation ? matrix[row * stride + column] : 0.0f;
        }
        if (column < 3) out[column * 4 + 3] = 0.0f;
    }
}

void storeDecomposed(float* out, const typed::LbDecomposed& value, bool valid) noexcept
{
    store(out, value.position);
    store(out + 4, value.rotationDegrees);
    store(out + 8, value.scale);
    out[11] = validWord(valid);
}

// Forced inline: a column kernel calls it with a constant op, so the switch folds away.
LIBERAFX_VM_REFERENCE_INLINE auto evaluate(LbVmOp op, const float* const* in, float* out) noexcept -> bool
{
    const auto add = [](float a, float b) noexcept { return a + b; };
    const auto subtract = [](float a, float b) noexcept { return a - b; };
    const auto multiply = [](float a, float b) noexcept { return a * b; };
    const auto divide = [](float a, float b) noexcept { return a / b; };
    switch (op)
    {
    case LbVmOp::AddF1: componentwise<1>(in, out, add); return true;
    case LbVmOp::AddF2: componentwise<2>(in, out, add); return true;
    case LbVmOp::AddF3: componentwise<3>(in, out, add); return true;
    case LbVmOp::AddF4: componentwise<4>(in, out, add); return true;
    case LbVmOp::SubtractF1: componentwise<1>(in, out, subtract); return true;
    case LbVmOp::SubtractF2: componentwise<2>(in, out, subtract); return true;
    case LbVmOp::SubtractF3: componentwise<3>(in, out, subtract); return true;
    case LbVmOp::SubtractF4: componentwise<4>(in, out, subtract); return true;
    case LbVmOp::MultiplyF1: componentwise<1>(in, out, multiply); return true;
    case LbVmOp::MultiplyF2: componentwise<2>(in, out, multiply); return true;
    case LbVmOp::MultiplyF3: componentwise<3>(in, out, multiply); return true;
    case LbVmOp::MultiplyF4: componentwise<4>(in, out, multiply); return true;
    case LbVmOp::MultiplyF2F1: withScalar<2>(in, out, multiply); return true;
    case LbVmOp::MultiplyF3F1: withScalar<3>(in, out, multiply); return true;
    case LbVmOp::MultiplyF4F1: withScalar<4>(in, out, multiply); return true;
    case LbVmOp::DivideF1: componentwise<1>(in, out, divide); return true;
    case LbVmOp::DivideF2: componentwise<2>(in, out, divide); return true;
    case LbVmOp::DivideF3: componentwise<3>(in, out, divide); return true;
    case LbVmOp::DivideF4: componentwise<4>(in, out, divide); return true;
    case LbVmOp::DivideF2F1: withScalar<2>(in, out, divide); return true;
    case LbVmOp::DivideF3F1: withScalar<3>(in, out, divide); return true;
    case LbVmOp::DivideF4F1: withScalar<4>(in, out, divide); return true;
    case LbVmOp::AddI32:
    case LbVmOp::SubtractI32:
    case LbVmOp::MultiplyI32:
    case LbVmOp::DivideI32:
    {
        auto value = std::int32_t{};
        if (!int32Operation(op, wordToInt32(in[0][0]), wordToInt32(in[1][0]), value)) return false;
        out[0] = int32ToWord(value);
        return true;
    }
    case LbVmOp::MatrixMultiplyM33: store(out, typed::multiply(load<9>(in[0]), load<9>(in[1]))); return true;
    case LbVmOp::MatrixMultiplyM34: store(out, typed::multiply(load<12>(in[0]), load<12>(in[1]))); return true;
    case LbVmOp::MatrixMultiplyM44: store(out, typed::multiply(load<16>(in[0]), load<16>(in[1]))); return true;
    case LbVmOp::TransformM33: store(out, typed::transform(load<9>(in[0]), load<3>(in[1]))); return true;
    case LbVmOp::TransformPointM34:
        store(out, typed::transformPoint(load<12>(in[0]), load<3>(in[1])));
        out[3] = 1.0f;
        return true;
    case LbVmOp::TransformDirectionM34:
        store(out, typed::transformDirection(load<12>(in[0]), load<3>(in[1])));
        out[3] = 0.0f;
        return true;
    case LbVmOp::TransformPointM44: store(out, typed::transformPoint(load<16>(in[0]), load<3>(in[1]))); return true;
    case LbVmOp::TransformDirectionM44: store(out, typed::transformDirection(load<16>(in[0]), load<3>(in[1]))); return true;
    case LbVmOp::InverseM33:
    {
        auto value = LbMatrix3x3{};
        const auto valid = typed::inverse(load<9>(in[0]), value);
        store(out, value);
        out[9] = validWord(valid);
        return true;
    }
    case LbVmOp::InverseM34:
    {
        auto value = LbMatrix3x4{};
        const auto valid = typed::inverse(load<12>(in[0]), value);
        store(out, value);
        out[12] = validWord(valid);
        return true;
    }
    case LbVmOp::InverseM44:
    {
        auto value = LbMatrix4x4{};
        const auto valid = typed::inverse(load<16>(in[0]), value);
        store(out, value);
        out[16] = validWord(valid);
        return true;
    }
    case LbVmOp::ToMatrix4x4M34: store(out, typed::toMatrix4x4(load<12>(in[0]))); return true;
    case LbVmOp::ToMatrix3x4M33: store(out, typed::toMatrix3x4(load<9>(in[0]))); return true;
    case LbVmOp::ToMatrix3x3M34: store(out, typed::toMatrix3x3(load<12>(in[0]))); return true;
    case LbVmOp::ToMatrix3x4M44:
    {
        auto value = LbMatrix3x4{};
        const auto valid = typed::toMatrix3x4(load<16>(in[0]), value);
        store(out, value);
        out[12] = validWord(valid);
        return true;
    }
    case LbVmOp::ComposeTransform:
    {
        const auto order = wordToInt32(in[3][0]);
        const auto known = order >= 0 && order <= 5;
        store(out, known ? typed::makeTransform(load<3>(in[0]), load<3>(in[1]), load<3>(in[2]),
                                                static_cast<TransformOrder>(order))
                         : LbMatrix3x4{});
        return true;
    }
    case LbVmOp::DecomposeM34:
    {
        auto value = typed::LbDecomposed{};
        const auto valid = typed::decompose(load<12>(in[0]), value);
        storeDecomposed(out, value, valid);
        return true;
    }
    case LbVmOp::DecomposeM44:
    {
        auto value = typed::LbDecomposed{};
        const auto valid = typed::decompose(load<16>(in[0]), value);
        storeDecomposed(out, value, valid);
        return true;
    }
    case LbVmOp::QuaternionNormalize:
    {
        auto value = LbFloat4{};
        typed::quaternionNormalize(load<4>(in[0]), value);
        store(out, value);
        return true;
    }
    case LbVmOp::QuaternionConjugate: store(out, typed::quaternionConjugate(load<4>(in[0]))); return true;
    case LbVmOp::QuaternionInverse:
    {
        auto value = LbFloat4{};
        typed::quaternionInverse(load<4>(in[0]), value);
        store(out, value);
        return true;
    }
    case LbVmOp::QuaternionMultiply: store(out, typed::quaternionMultiply(load<4>(in[0]), load<4>(in[1]))); return true;
    case LbVmOp::QuaternionFromEuler: store(out, typed::quaternionFromEuler(load<3>(in[0]))); return true;
    case LbVmOp::QuaternionToEuler:
    {
        auto value = LbFloat3{};
        typed::quaternionToEuler(load<4>(in[0]), value);
        store(out, value);
        return true;
    }
    case LbVmOp::QuaternionAxisAngle:
    {
        auto value = LbFloat4{};
        typed::quaternionFromAxisAngle(load<3>(in[0]), in[1][0], value);
        store(out, value);
        return true;
    }
    case LbVmOp::QuaternionSlerp:
    {
        auto value = LbFloat4{};
        typed::quaternionSlerp(load<4>(in[0]), load<4>(in[1]), in[2][0], value);
        store(out, value);
        return true;
    }
    case LbVmOp::QuaternionRotateVector:
    {
        auto value = LbFloat3{};
        typed::quaternionRotate(load<4>(in[0]), load<3>(in[1]), value);
        store(out, value);
        return true;
    }
    case LbVmOp::QuaternionToMatrix:
    {
        auto value = LbMatrix3x3{};
        typed::quaternionToMatrix(load<4>(in[0]), value);
        store(out, value);
        return true;
    }
    case LbVmOp::Sin: out[0] = det::sin(in[0][0]); return true;
    case LbVmOp::Cos: out[0] = det::cos(in[0][0]); return true;
    case LbVmOp::Tan: out[0] = det::tan(in[0][0]); return true;
    case LbVmOp::Asin: out[0] = det::asin(in[0][0]); return true;
    case LbVmOp::Acos: out[0] = det::acos(in[0][0]); return true;
    case LbVmOp::Atan: out[0] = det::atan(in[0][0]); return true;
    case LbVmOp::Exp: out[0] = det::exp(in[0][0]); return true;
    case LbVmOp::Exp2: out[0] = det::exp2(in[0][0]); return true;
    case LbVmOp::Log: out[0] = det::log(in[0][0]); return true;
    case LbVmOp::Log2: out[0] = det::log2(in[0][0]); return true;
    case LbVmOp::Log10: out[0] = det::log10(in[0][0]); return true;
    case LbVmOp::Sqrt: out[0] = det::sqrt(in[0][0]); return true;
    case LbVmOp::Cbrt: out[0] = det::cbrt(in[0][0]); return true;
    case LbVmOp::Atan2: out[0] = det::atan2(in[0][0], in[1][0]); return true;
    case LbVmOp::Pow: out[0] = det::pow(in[0][0], in[1][0]); return true;
    case LbVmOp::Hypot: out[0] = det::hypot(in[0][0], in[1][0]); return true;
    case LbVmOp::FSin: out[0] = fast::sin(in[0][0]); return true;
    case LbVmOp::FCos: out[0] = fast::cos(in[0][0]); return true;
    case LbVmOp::FTan: out[0] = fast::tan(in[0][0]); return true;
    case LbVmOp::FExp: out[0] = fast::exp(in[0][0]); return true;
    case LbVmOp::FLog: out[0] = fast::log(in[0][0]); return true;
    case LbVmOp::FAtan2: out[0] = fast::atan2(in[0][0], in[1][0]); return true;
    case LbVmOp::FPow: out[0] = fast::pow(in[0][0], in[1][0]); return true;
    case LbVmOp::MoveF1: copyWords(in[0], out, 1); return true;
    case LbVmOp::MoveF2: copyWords(in[0], out, 2); return true;
    case LbVmOp::MoveF3: copyWords(in[0], out, 3); return true;
    case LbVmOp::MoveF4: copyWords(in[0], out, 4); return true;
    case LbVmOp::MoveI32: copyWords(in[0], out, 1); return true;
    case LbVmOp::MoveM33: copyWords(in[0], out, 9); return true;
    case LbVmOp::MoveM34: copyWords(in[0], out, 12); return true;
    case LbVmOp::MoveM44: copyWords(in[0], out, 16); return true;
    case LbVmOp::BroadcastF2: out[0] = out[1] = in[0][0]; return true;
    case LbVmOp::BroadcastF3: out[0] = out[1] = out[2] = in[0][0]; return true;
    case LbVmOp::BroadcastF4: out[0] = out[1] = out[2] = out[3] = in[0][0]; return true;
    case LbVmOp::ExtendF2F3: copyWords(in[0], out, 2); out[2] = in[1][0]; return true;
    case LbVmOp::ExtendF2F4: copyWords(in[0], out, 2); out[2] = out[3] = in[1][0]; return true;
    case LbVmOp::ExtendF3F4: copyWords(in[0], out, 3); out[3] = in[1][0]; return true;
    case LbVmOp::TruncateF3F2: copyWords(in[0], out, 2); return true;
    case LbVmOp::TruncateF4F2: copyWords(in[0], out, 2); return true;
    case LbVmOp::TruncateF4F3: copyWords(in[0], out, 3); return true;
    case LbVmOp::MaskF2: return mask(in, out, 2);
    case LbVmOp::MaskF3: return mask(in, out, 3);
    case LbVmOp::MaskF4: return mask(in, out, 4);
    case LbVmOp::FloatToInt32:
    {
        const auto value = in[0][0];
        if (!(value == value) || value >= 2147483648.0f || value < -2147483648.0f) return false;
        out[0] = int32ToWord(static_cast<std::int32_t>(value));
        return true;
    }
    case LbVmOp::Int32ToFloat: out[0] = static_cast<float>(wordToInt32(in[0][0])); return true;
    case LbVmOp::ComposeMatrixM33:
        for (auto row = 0u; row < 3; ++row) copyWords(in[row], out + row * 3, 3);
        return true;
    case LbVmOp::ComposeMatrixM34:
        for (auto row = 0u; row < 3; ++row) copyWords(in[row], out + row * 4, 4);
        return true;
    case LbVmOp::ComposeMatrixM44:
        for (auto row = 0u; row < 4; ++row) copyWords(in[row], out + row * 4, 4);
        return true;
    case LbVmOp::MatrixRowsM33:
        for (auto row = 0u; row < 3; ++row)
        {
            copyWords(in[0] + row * 3, out + row * 4, 3);
            out[row * 4 + 3] = 0.0f;
        }
        out[12] = out[13] = out[14] = 0.0f;
        out[15] = 1.0f;
        return true;
    case LbVmOp::MatrixAxesM33: axes(in[0], 3, false, out); return true;
    case LbVmOp::MatrixAxesM34: axes(in[0], 4, true, out); return true;
    case LbVmOp::MatrixAxesM44: axes(in[0], 4, true, out); return true;
    case LbVmOp::TransformPointM33:
    case LbVmOp::TransformDirectionM33:
        store(out, typed::transform(load<9>(in[0]), load<3>(in[1])));
        out[3] = op == LbVmOp::TransformPointM33 ? 1.0f : 0.0f;
        return true;
    // #359 Select: number, limit, value below the limit, value from the limit on.
    case LbVmOp::SelectF1:
    case LbVmOp::SelectF2:
    case LbVmOp::SelectF3:
    case LbVmOp::SelectF4:
    case LbVmOp::SelectM33:
    case LbVmOp::SelectM34:
    case LbVmOp::SelectM44:
        copyWords(in[0][0] < in[1][0] ? in[2] : in[3], out, kLbVmOperations[static_cast<std::uint16_t>(op)].resultWords);
        return true;
    case LbVmOp::None: break;
    default: break;
    }
    return false;
}

// #270: evaluateReference lane by lane with the op, its word counts and its Float outputs known at compile time.
template <std::uint16_t index>
auto column(float* out, const float* const* in, std::size_t lanes, std::size_t stride) noexcept -> LbColumnStatus
{
    constexpr auto& info = kLbVmOperations[index];
    constexpr auto op = static_cast<LbVmOp>(index);
    float gathered[kLbVmMaxInputs][16];
    const float* pointers[kLbVmMaxInputs]{};
    for (auto input = 0u; input < kLbVmMaxInputs; ++input) pointers[input] = gathered[input];
    float result[32];
    for (auto lane = std::size_t{}; lane < lanes; ++lane)
    {
        for (auto input = 0u; input < info.inputCount; ++input)
        {
            const auto words = kLbVmTypeWords[static_cast<std::uint8_t>(info.inputs[input])];
            for (auto word = 0u; word < words; ++word) gathered[input][word] = in[input][word * stride + lane];
        }
        for (auto word = 0u; word < info.resultWords; ++word) result[word] = 0.0f;
        if (!evaluate(op, pointers, result)) return LbColumnStatus::Invalid;
        auto bad = 0u;
        for (auto output = 0u; output < info.outputCount; ++output)
        {
            if (info.outputs[output] == LbVmType::Int32) continue;
            const auto words = kLbVmTypeWords[static_cast<std::uint8_t>(info.outputs[output])];
            for (auto word = 0u; word < words; ++word)
            {
                auto bits = std::uint32_t{};
                std::memcpy(&bits, &result[info.outputOffsets[output] + word], sizeof(bits));
                bad |= (bits & 0x7f800000u) == 0x7f800000u ? 1u : 0u;
            }
        }
        if (bad != 0) return LbColumnStatus::NonFinite;
        for (auto word = 0u; word < info.resultWords; ++word) out[word * stride + lane] = result[word];
    }
    return LbColumnStatus::Ok;
}

template <std::size_t... indices>
constexpr auto columnTable(std::index_sequence<indices...>) noexcept -> std::array<LbColumnKernel, sizeof...(indices)>
{
    return {{(indices == 0 ? nullptr : &column<static_cast<std::uint16_t>(indices)>)...}};
}

inline constexpr auto kLbColumnKernels = columnTable(std::make_index_sequence<kLbVmOpCount>{});
} // namespace vm_reference_detail

auto columnKernel(LbVmOp op) noexcept -> LbColumnKernel
{
    const auto index = static_cast<std::uint16_t>(op);
    return index < kLbVmOpCount ? vm_reference_detail::kLbColumnKernels[index] : nullptr;
}

auto int32ToWord(std::int32_t value) noexcept -> float
{
    auto word = 0.0f;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

auto wordToInt32(float word) noexcept -> std::int32_t
{
    auto value = std::int32_t{};
    std::memcpy(&value, &word, sizeof(value));
    return value;
}

auto evaluateReference(LbVmOp op, const float* const* inputs, float* result) noexcept -> bool
{
    const auto index = static_cast<std::uint16_t>(op);
    if (index == 0 || index >= kLbVmOpCount) return false;
    const auto words = kLbVmOperations[index].resultWords;
    for (auto word = 0u; word < words; ++word) result[word] = 0.0f;
    if (vm_reference_detail::evaluate(op, inputs, result)) return true;
    for (auto word = 0u; word < words; ++word) result[word] = 0.0f;
    return false;
}
} // namespace liberafx::vm
