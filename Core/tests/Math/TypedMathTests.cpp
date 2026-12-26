// #144: typed float VM math. Edge cases from docs/design/vm-typed-values.md ("Operations and edge cases"), agreement
// with the double implementation of today's nodes, the operation table and the golden bits of every table operation.
#include "../../Source/Vm/LbVmReference.h"
#include "liberafx/engine/Math/LbMathDeterminism.h"
#include "../../Source/Math/LbMatrixMath.h"
#include "../../Source/Math/LbQuaternionMath.h"
#include "../../Source/Math/LbTypedMath.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace
{
using namespace liberafx::math;
namespace vm = liberafx::vm;
auto failures = 0;

void require(bool condition, const char* what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAILED: %s\n", what);
        ++failures;
    }
}

template <std::size_t size>
auto near(const std::array<float, size>& actual, const std::array<double, size>& expected, double tolerance) -> bool
{
    for (auto index = 0u; index < size; ++index)
    {
        if (!(std::fabs(actual[index] - expected[index]) <= tolerance * std::max(1.0, std::fabs(expected[index]))))
            return false;
    }
    return true;
}

template <std::size_t size>
auto allZero(const std::array<float, size>& values) -> bool
{
    return std::all_of(values.begin(), values.end(), [](float value) { return value == 0.0f; });
}

auto widen(const LbMatrix3x4& matrix) -> LbMatrix
{
    auto result = LbMatrix{};
    for (auto index = 0u; index < 12; ++index) result[index] = matrix[index];
    result[15] = 1;
    return result;
}

auto narrow(const LbMatrix& matrix) -> std::array<double, 12>
{
    auto result = std::array<double, 12>{};
    for (auto index = 0u; index < 12; ++index) result[index] = matrix[index];
    return result;
}

void checkTransformsMatchDouble()
{
    const LbFloat3 position{1.5f, -2.0f, 3.25f}, rotation{30.0f, -45.0f, 120.0f}, scale{2.0f, 0.5f, -1.5f};
    for (auto order = 0; order < 6; ++order)
    {
        const auto actual = typed::makeTransform(position, rotation, scale, static_cast<TransformOrder>(order));
        const auto expected = makeOrderedTransform({1.5, -2.0, 3.25}, {30, -45, 120}, {2.0, 0.5, -1.5},
                                                   static_cast<TransformOrder>(order));
        require(near(actual, narrow(expected), 1e-6), "makeTransform matches the double Transform for every order");
    }
    const auto quarter = typed::makeTransform({0, 0, 0}, {90, 90, 90}, {1, 1, 1});
    for (auto value : quarter)
    {
        require(value == 0.0f || value == 1.0f || value == -1.0f, "90-degree rotations are exact");
    }
    require(allZero(typed::makeTransform(position, rotation, scale, static_cast<TransformOrder>(6))),
            "an unknown order gives the zero matrix");

    const auto parent = typed::makeTransform({1, 2, 3}, {10, 20, 30}, {1, 2, 3});
    const auto local = typed::makeTransform({-4, 5, 0.5f}, {-60, 5, 15}, {0.5f, 0.5f, 2});
    const auto product = typed::multiply(parent, local);
    auto expected = LbMatrix{};
    const auto p = widen(parent), l = widen(local);
    for (auto row = 0u; row < 4; ++row)
        for (auto column = 0u; column < 4; ++column)
            for (auto k = 0u; k < 4; ++k) expected[row * 4 + column] += p[row * 4 + k] * l[k * 4 + column];
    require(near(product, narrow(expected), 1e-6), "3x4 multiply matches the 4x4 product");
    require(near(typed::multiply(typed::toMatrix4x4(parent), typed::toMatrix4x4(local)),
                 [&] { auto e = std::array<double, 16>{}; for (auto i = 0u; i < 16; ++i) e[i] = expected[i]; return e; }(), 1e-6),
            "4x4 multiply matches");
    const auto point = typed::transformPoint(product, {0.25f, -1.0f, 2.0f});
    const auto chained = typed::transformPoint(parent, typed::transformPoint(local, {0.25f, -1.0f, 2.0f}));
    require(near(point, {chained[0], chained[1], chained[2]}, 1e-5), "transformPoint composes like multiply");
    const auto direction = typed::transformDirection(product, {1, 0, 0});
    require(near(direction, {product[0], product[4], product[8]}, 0), "transformDirection ignores translation");
    const auto projected = typed::transformPoint(typed::toMatrix4x4(product), {0.25f, -1.0f, 2.0f});
    require(projected[3] == 1.0f && near(std::array<float, 3>{projected[0], projected[1], projected[2]},
                                         {point[0], point[1], point[2]}, 0),
            "4x4 transformPoint of an affine matrix has w = 1 and no divide");
}

void checkInverse()
{
    for (auto seed = 0; seed < 64; ++seed)
    {
        const auto angle = static_cast<float>(seed) * 17.0f;
        const auto matrix = typed::makeTransform({seed * 0.5f, -3.0f, 100.0f}, {angle, angle * 0.5f, -angle},
                                                 {0.25f + seed * 0.1f, 2.0f, seed % 2 ? -1.0f : 1.0f});
        auto inverse = LbMatrix3x4{};
        require(typed::inverse(matrix, inverse), "TRS matrices invert");
        auto expected = LbMatrix{};
        require(invertMatrix(widen(matrix), expected), "double inverse");
        require(near(inverse, narrow(expected), 1e-5), "3x4 inverse matches the double inverse");
        auto inverse4 = LbMatrix4x4{};
        require(typed::inverse(typed::toMatrix4x4(matrix), inverse4), "4x4 inverse of an affine matrix");
        auto expected4 = std::array<double, 16>{};
        for (auto index = 0u; index < 16; ++index) expected4[index] = expected[index];
        require(near(inverse4, expected4, 1e-5), "4x4 inverse matches the double inverse");
        auto inverse3 = LbMatrix3x3{};
        require(typed::inverse(typed::toMatrix3x3(matrix), inverse3), "3x3 inverse");
        require(near(inverse3, {expected[0], expected[1], expected[2], expected[4], expected[5], expected[6], expected[8],
                                expected[9], expected[10]}, 1e-5),
                "3x3 inverse matches the linear part");
    }
    // Singular, near-singular and scale invariance.
    auto result = LbMatrix3x4{};
    require(!typed::inverse(typed::makeTransform({1, 2, 3}, {10, 20, 30}, {1, 0, 1}), result) && allZero(result),
            "a zero scale axis is singular: zero matrix, invalid");
    require(!typed::inverse(LbMatrix3x4{}, result), "the zero matrix is singular");
    const auto tilted = typed::makeTransform({0, 0, 0}, {10, 20, 30}, {1, 1, 1});
    for (auto factor : {1e-30f, 1e-10f, 1.0f, 1e10f, 1e30f})
    {
        auto scaled = tilted;
        for (auto& value : scaled) value *= factor;
        auto inverse = LbMatrix3x4{};
        require(typed::inverse(scaled, inverse), "invertibility does not depend on scale");
    }
    auto flat = tilted;
    for (auto column = 0u; column < 3; ++column) flat[8 + column] = flat[column] + 1e-9f * flat[4 + column];
    require(!typed::inverse(flat, result), "a nearly dependent row is singular");
    auto poisoned = tilted;
    poisoned[5] = std::numeric_limits<float>::quiet_NaN();
    require(!typed::inverse(poisoned, result) && allZero(result), "non-finite input is invalid");
    poisoned[5] = std::numeric_limits<float>::infinity();
    require(!typed::inverse(poisoned, result), "infinite input is invalid");
    auto projective = LbMatrix4x4{2, 0, 0, 1, 0, 1, 0, 2, 0, 0, 1, 3, 0.5f, 0, 0, 1};
    auto inverse4 = LbMatrix4x4{};
    require(typed::inverse(projective, inverse4), "a projective 4x4 inverts");
    const auto identity = typed::multiply(projective, inverse4);
    require(near(identity, [] { auto e = std::array<double, 16>{}; for (auto i = 0u; i < 4; ++i) e[i * 5] = 1; return e; }(), 1e-6),
            "M * inverse(M) = I");
    projective[4] = projective[0];
    projective[5] = projective[1];
    projective[6] = projective[2];
    projective[7] = projective[3];
    require(!typed::inverse(projective, inverse4) && allZero(inverse4), "two equal rows are singular");
}

void checkConversions()
{
    const auto affine = typed::makeTransform({1, 2, 3}, {4, 5, 6}, {1, 2, 3});
    auto back = LbMatrix3x4{};
    require(typed::toMatrix3x4(typed::toMatrix4x4(affine), back) && back == affine, "3x4 -> 4x4 -> 3x4 round trip");
    auto projective = typed::toMatrix4x4(affine);
    projective[14] = 0.25f;
    require(!typed::toMatrix3x4(projective, back) && back == affine, "4x4 with a projective row: first rows, invalid");
    require(typed::toMatrix3x3(typed::toMatrix3x4(kLbIdentity3x3)) == kLbIdentity3x3, "3x3 <-> 3x4");
}

void checkDecompose()
{
    for (auto seed = 0; seed < 48; ++seed)
    {
        const LbFloat3 position{seed * 1.25f, -7.0f, 0.5f};
        const LbFloat3 rotation{seed * 7.0f - 170.0f, seed * 3.5f - 80.0f, 175.0f - seed * 7.0f};
        const LbFloat3 scale{seed % 3 == 0 ? -1.5f : 1.5f, 0.75f + seed * 0.05f, 3.0f};
        auto result = typed::LbDecomposed{};
        require(typed::decompose(typed::makeTransform(position, rotation, scale), result), "TRS decomposes");
        require(near(result.position, {position[0], position[1], position[2]}, 0), "decompose: position");
        require(near(result.scale, {scale[0], scale[1], scale[2]}, 1e-5), "decompose: scale with reflection on X");
        require(near(result.rotationDegrees, {rotation[0], rotation[1], rotation[2]}, 1e-3), "decompose: rotation");
    }
    auto gimbal = typed::LbDecomposed{};
    require(typed::decompose(typed::makeTransform({}, {30, 90, 40}, {1, 1, 1}), gimbal) &&
                gimbal.rotationDegrees[0] == 0.0f && gimbal.rotationDegrees[1] == 90.0f,
            "pitch 90 takes the gimbal branch with roll 0");
    auto rebuilt = typed::makeTransform({}, gimbal.rotationDegrees, {1, 1, 1});
    const auto original = typed::makeTransform({}, {30, 90, 40}, {1, 1, 1});
    require(near(rebuilt, [&] { auto e = std::array<double, 12>{}; for (auto i = 0u; i < 12; ++i) e[i] = original[i]; return e; }(), 1e-5),
            "the gimbal angles rebuild the same rotation");
    auto result = typed::LbDecomposed{};
    auto sheared = typed::makeTransform({}, {}, {1, 1, 1});
    sheared[1] = 0.5f;
    require(!typed::decompose(sheared, result) && allZero(result.scale) && allZero(result.position), "shear fails, outputs zero");
    require(!typed::decompose(typed::makeTransform({1, 2, 3}, {}, {1, 0, 1}), result), "a zero scale axis fails");
    auto poisoned = typed::makeTransform({}, {}, {1, 1, 1});
    poisoned[3] = std::numeric_limits<float>::infinity();
    require(!typed::decompose(poisoned, result), "non-finite input fails");
    auto projective = typed::toMatrix4x4(typed::makeTransform({}, {}, {1, 1, 1}));
    projective[12] = 0.5f;
    require(!typed::decompose(projective, result), "a projective 4x4 fails");
    require(typed::decompose(typed::toMatrix4x4(typed::makeTransform({1, 2, 3}, {5, 6, 7}, {2, 2, 2})), result),
            "an affine 4x4 decomposes");
}

void checkQuaternions()
{
    auto result = LbFloat4{};
    require(!typed::quaternionNormalize({0, 0, 0, 0}, result) && result == kLbIdentityQuaternion, "zero -> identity, invalid");
    require(!typed::quaternionNormalize({std::numeric_limits<float>::quiet_NaN(), 0, 0, 1}, result) &&
                result == kLbIdentityQuaternion,
            "NaN -> identity, invalid");
    require(typed::quaternionNormalize({0, 0, 0, 1e-30f}, result) && result == kLbIdentityQuaternion,
            "tiny quaternions normalise without underflow");
    require(typed::quaternionNormalize({1e30f, 0, 0, 1e30f}, result) && std::fabs(result[0] - 0.70710678f) < 1e-7f,
            "huge quaternions normalise without overflow");
    const LbFloat3 euler{25, -40, 130};
    const auto q = typed::quaternionFromEuler(euler);
    const auto expected = quaternionFromEuler({25, -40, 130});
    require(near(q, expected, 1e-6), "fromEuler matches the double node");
    auto rotation = LbMatrix3x3{};
    require(typed::quaternionToMatrix(q, rotation), "toMatrix");
    const auto transform = typed::makeTransform({}, euler, {1, 1, 1});
    require(near(rotation, {transform[0], transform[1], transform[2], transform[4], transform[5], transform[6],
                            transform[8], transform[9], transform[10]}, 1e-6),
            "the quaternion and the Transform rotation agree");
    auto back = LbFloat3{};
    require(typed::quaternionToEuler(q, back) && near(back, {25, -40, 130}, 1e-3), "toEuler round trip");
    auto rotated = LbFloat3{};
    require(typed::quaternionRotate(q, {1, 2, 3}, rotated) &&
                near(rotated, [&] { const auto r = typed::transform(rotation, {1, 2, 3}); return std::array<double, 3>{r[0], r[1], r[2]}; }(), 1e-6),
            "rotate = toMatrix * v");
    require(!typed::quaternionRotate({0, 0, 0, 0}, {1, 2, 3}, rotated) && rotated == LbFloat3{1, 2, 3},
            "an invalid quaternion leaves the vector unchanged");
    require(typed::quaternionFromAxisAngle({0, 0, 0}, 45, result) && result == kLbIdentityQuaternion,
            "zero axis -> identity");
    require(typed::quaternionFromAxisAngle({0, 0, 2}, 180, result) && result == LbFloat4{0, 0, 1, 0},
            "180 degrees about Z is exact");
    const auto other = typed::quaternionFromEuler({-10, 60, -20});
    require(typed::quaternionSlerp(q, other, 0, result) && near(result, {q[0], q[1], q[2], q[3]}, 1e-6), "slerp t=0");
    require(typed::quaternionSlerp(q, other, 1, result) && near(result, {other[0], other[1], other[2], other[3]}, 1e-6),
            "slerp t=1");
    auto expectedSlerp = LbQuaternion{};
    require(slerpQuaternion({q[0], q[1], q[2], q[3]}, {other[0], other[1], other[2], other[3]}, 0.3, expectedSlerp),
            "double slerp");
    require(typed::quaternionSlerp(q, other, 0.3f, result) && near(result, expectedSlerp, 1e-6), "slerp matches the double node");
    const LbFloat4 negated{-other[0], -other[1], -other[2], -other[3]};
    auto viaNegated = LbFloat4{};
    require(typed::quaternionSlerp(q, negated, 0.3f, viaNegated) && near(viaNegated, expectedSlerp, 1e-6),
            "slerp takes the shorter arc");
    const auto close = typed::quaternionFromEuler({25.001f, -40, 130});
    require(typed::quaternionSlerp(q, close, 0.5f, result), "nearly equal quaternions blend linearly");
    require(!typed::quaternionSlerp(q, other, std::numeric_limits<float>::quiet_NaN(), result), "slerp with NaN t");
    auto inverse = LbFloat4{};
    require(typed::quaternionInverse({0, 0, 2, 0}, inverse) && inverse == LbFloat4{0, 0, -0.5f, 0}, "inverse = conj / |q|^2");
    require(!typed::quaternionInverse({0, 0, 0, 0}, inverse) && inverse == kLbIdentityQuaternion, "inverse of zero");
    const auto composed = typed::quaternionMultiply(q, other);
    const auto expectedComposed = multiplyQuaternion({q[0], q[1], q[2], q[3]}, {other[0], other[1], other[2], other[3]});
    require(near(composed, expectedComposed, 1e-6), "multiply matches the double node");
}

void checkOperationTable()
{
    for (auto index = 1u; index < vm::kLbVmOpCount; ++index)
    {
        const auto& info = vm::kLbVmOperations[index];
        auto words = 0u;
        for (auto output = 0u; output < info.outputCount; ++output)
        {
            const auto width = vm::kLbVmTypeWords[static_cast<unsigned>(info.outputs[output])];
            const auto align = width >= 3 ? 4u : width;
            require(info.outputOffsets[output] % align == 0 && info.outputOffsets[output] >= words, info.id);
            words = info.outputOffsets[output] + width;
        }
        require(words == info.resultWords, info.id);
        // Every operation has a reference implementation; ones = 1.0 (or Int32 1) never fail.
        float operands[vm::kLbVmMaxInputs][16]{};
        const float* inputs[vm::kLbVmMaxInputs]{};
        for (auto operand = 0u; operand < info.inputCount; ++operand)
        {
            for (auto& word : operands[operand]) word = info.inputs[operand] == vm::LbVmType::Int32 ? vm::int32ToWord(1) : 1.0f;
            inputs[operand] = operands[operand];
        }
        float result[64]{};
        require(vm::evaluateReference(static_cast<vm::LbVmOp>(index), inputs, result), info.id);
    }
    float result[4]{};
    const auto zero = vm::int32ToWord(0), one = vm::int32ToWord(1);
    const float* divide[] = {&one, &zero};
    require(!vm::evaluateReference(vm::LbVmOp::DivideI32, divide, result), "Int32 division by zero is an error");
    const auto largest = vm::int32ToWord(std::numeric_limits<std::int32_t>::max());
    const float* overflow[] = {&largest, &one};
    require(!vm::evaluateReference(vm::LbVmOp::AddI32, overflow, result), "Int32 overflow is an error");
    const auto big = vm::int32ToWord(16777217);
    const float* exact[] = {&big, &one};
    require(vm::evaluateReference(vm::LbVmOp::AddI32, exact, result) && vm::wordToInt32(result[0]) == 16777218,
            "Int32 stays exact above 2^24");
    require(!vm::evaluateReference(vm::LbVmOp::None, divide, result), "unknown operation");
}

void checkGoldenBits()
{
    const auto report = checkMathDeterminism();
    for (auto index = 1u; index < vm::kLbVmOpCount; ++index)
    {
        std::printf("digest %-24s %016" PRIx64 "\n", vm::kLbVmOperations[index].id,
                    vmOperationDigest(static_cast<vm::LbVmOp>(index)));
    }
    std::printf("operations %016" PRIx64 " expected %016" PRIx64 "\n", report.operations, report.expectedOperations);
    require(report.operations == report.expectedOperations, "operation golden bits");
    require(report.matches, "the determinism report matches");
}
} // namespace

int main()
{
    checkTransformsMatchDouble();
    checkInverse();
    checkConversions();
    checkDecompose();
    checkQuaternions();
    checkOperationTable();
    checkGoldenBits();
    if (failures) return EXIT_FAILURE;
    std::puts("typed math tests passed");
    return EXIT_SUCCESS;
}
