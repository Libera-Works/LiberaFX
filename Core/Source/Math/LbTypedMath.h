#pragma once

// #144 typed VM values in float (docs/design/vm-typed-values.md, "Types and layouts" and "Operations and edge cases").
// Matrices are row-major and act on column vectors: TransformPoint(M, p) = M * (p, 1), Multiply(parent, local) =
// parent * local. Matrix3x4 is affine, translation in column 3, implied last row (0, 0, 0, 1). A quaternion is a
// Float4 (x, y, z, w). Every formula is evaluated in the stated order with no fused multiply-add, so the results are
// bit-identical on every platform (LbFloatPolicy.h). Rotations use degrees, X roll, Y pitch, Z yaw, the same
// convention as LbMatrixMath.h: Rz(yaw) * Ry(-pitch) * Rx(-roll).

#include "liberafx/math/LbMatrixMath.h"

#include <array>
#include <cstdint>

namespace liberafx::math
{
using LbFloat2 = std::array<float, 2>;
using LbFloat3 = std::array<float, 3>;
using LbFloat4 = std::array<float, 4>;
using LbMatrix3x3 = std::array<float, 9>;
using LbMatrix3x4 = std::array<float, 12>;
using LbMatrix4x4 = std::array<float, 16>;

inline constexpr LbMatrix3x3 kLbIdentity3x3{1, 0, 0, 0, 1, 0, 0, 0, 1};
inline constexpr LbMatrix3x4 kLbIdentity3x4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
inline constexpr LbMatrix4x4 kLbIdentity4x4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
inline constexpr LbFloat4 kLbIdentityQuaternion{0, 0, 0, 1};

// Inverse: singular when |det| <= kLbInverseTolerance * the product of the row lengths (Hadamard bound, so the test
// does not depend on scale). Decompose: a column shorter than kLbDecomposeTolerance * the longest fails, and so do
// columns whose normalised dot product exceeds kLbShearTolerance. Pitch within kLbGimbalTolerance of +-90 degrees
// takes the gimbal branch (roll 0). Slerp blends linearly above kLbSlerpLinearDot.
inline constexpr float kLbInverseTolerance = 0x1p-20f;
inline constexpr float kLbDecomposeTolerance = 0x1p-20f;
inline constexpr float kLbShearTolerance = 0x1p-12f;
inline constexpr float kLbGimbalTolerance = 0x1p-12f;
inline constexpr float kLbSlerpLinearDot = 1.0f - 0x1p-12f;

namespace typed
{
auto multiply(const LbMatrix3x3& parent, const LbMatrix3x3& local) noexcept -> LbMatrix3x3;
auto multiply(const LbMatrix3x4& parent, const LbMatrix3x4& local) noexcept -> LbMatrix3x4;
auto multiply(const LbMatrix4x4& parent, const LbMatrix4x4& local) noexcept -> LbMatrix4x4;

// 3x3: M * v. 3x4: L * p + t (point) or L * d (direction). 4x4: the xyz of M * (p, 1) or M * (d, 0) and the computed
// w, with no perspective divide.
auto transform(const LbMatrix3x3& matrix, const LbFloat3& vector) noexcept -> LbFloat3;
auto transformPoint(const LbMatrix3x4& matrix, const LbFloat3& point) noexcept -> LbFloat3;
auto transformDirection(const LbMatrix3x4& matrix, const LbFloat3& direction) noexcept -> LbFloat3;
auto transformPoint(const LbMatrix4x4& matrix, const LbFloat3& point) noexcept -> LbFloat4;
auto transformDirection(const LbMatrix4x4& matrix, const LbFloat3& direction) noexcept -> LbFloat4;

// False (and an all-zero result) for singular or non-finite input, or a non-finite result.
auto inverse(const LbMatrix3x3& matrix, LbMatrix3x3& result) noexcept -> bool;
auto inverse(const LbMatrix3x4& matrix, LbMatrix3x4& result) noexcept -> bool;
auto inverse(const LbMatrix4x4& matrix, LbMatrix4x4& result) noexcept -> bool;

auto toMatrix4x4(const LbMatrix3x4& matrix) noexcept -> LbMatrix4x4;
auto toMatrix3x4(const LbMatrix3x3& matrix) noexcept -> LbMatrix3x4;
auto toMatrix3x3(const LbMatrix3x4& matrix) noexcept -> LbMatrix3x3;
// Always writes the first three rows; true only when the input is finite and its last row is exactly (0, 0, 0, 1).
auto toMatrix3x4(const LbMatrix4x4& matrix, LbMatrix3x4& result) noexcept -> bool;

// Transform node: position, rotation (degrees) and scale composed in the given order (rightmost acts first).
auto makeTransform(const LbFloat3& position, const LbFloat3& rotationDegrees, const LbFloat3& scale,
                   TransformOrder order = TransformOrder::TRS) noexcept -> LbMatrix3x4;

struct LbDecomposed final
{
    LbFloat3 position{};
    LbFloat3 rotationDegrees{};
    LbFloat3 scale{};  // negative X scale for a reflection
};
// False (and all outputs zero) for non-finite input, a degenerate or sheared matrix, or a 4x4 that is not affine.
auto decompose(const LbMatrix3x4& matrix, LbDecomposed& result) noexcept -> bool;
auto decompose(const LbMatrix4x4& matrix, LbDecomposed& result) noexcept -> bool;

// Quaternions. Operations that need a unit quaternion normalise their input; a zero-length or non-finite input counts
// as the identity and the function returns false.
auto quaternionNormalize(const LbFloat4& value, LbFloat4& result) noexcept -> bool;
auto quaternionConjugate(const LbFloat4& value) noexcept -> LbFloat4;
auto quaternionInverse(const LbFloat4& value, LbFloat4& result) noexcept -> bool;
// a * b applies b first, then a.
auto quaternionMultiply(const LbFloat4& a, const LbFloat4& b) noexcept -> LbFloat4;
auto quaternionFromEuler(const LbFloat3& degrees) noexcept -> LbFloat4;
// False (and zero angles) for an invalid quaternion.
auto quaternionToEuler(const LbFloat4& value, LbFloat3& degrees) noexcept -> bool;
// Right-handed positive angle about the axis, degrees. A zero or non-finite axis or angle gives the identity.
auto quaternionFromAxisAngle(const LbFloat3& axis, float degrees, LbFloat4& result) noexcept -> bool;
// t is clamped to [0, 1]; takes the shorter arc.
auto quaternionSlerp(const LbFloat4& a, const LbFloat4& b, float t, LbFloat4& result) noexcept -> bool;
// An invalid quaternion leaves the vector unchanged.
auto quaternionRotate(const LbFloat4& value, const LbFloat3& vector, LbFloat3& result) noexcept -> bool;
auto quaternionToMatrix(const LbFloat4& value, LbMatrix3x3& result) noexcept -> bool;
} // namespace typed
} // namespace liberafx::math
