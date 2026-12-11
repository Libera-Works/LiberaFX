#include "liberafx/math/LbFloatPolicy.h"
#include "liberafx/LbVmReference.h"
#include "liberafx/math/LbDeterministicMath.h"
#include "liberafx/math/LbTypedMath.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <limits>

namespace liberafx::vm
{
namespace vm_reference_detail
{
using namespace liberafx::math;
namespace det = liberafx::math::deterministic;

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

void storeDecomposed(float* out, const typed::LbDecomposed& value, bool valid) noexcept
{
    store(out, value.position);
    store(out + 4, value.rotationDegrees);
    store(out + 8, value.scale);
    out[11] = validWord(valid);
}

auto evaluate(LbVmOp op, const float* const* in, float* out) noexcept -> bool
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
    case LbVmOp::None: break;
    }
    return false;
}
} // namespace vm_reference_detail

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
