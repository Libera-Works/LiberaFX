#include "liberafx/math/LbFloatPolicy.h"
#include "liberafx/math/LbDeterministicMath.h"
#include "liberafx/math/LbTypedMath.h"
#include "LbTypedMathInternal.h"

#include <cmath>

// #144 rotations in float: Transform (TRS and the other orders), Decompose and the quaternion operations. Sines and
// cosines come from deterministic::sinCosDegrees, so the results are the same bits everywhere and multiples of 90
// degrees are exact.
namespace liberafx::math::typed
{
namespace typed_rotation_detail
{
constexpr auto degreesPerRadian = 57.29577951308232087680;

struct Rotation final
{
    float m[9]{};  // row-major 3x3
};

// Rz(yaw) * Ry(-pitch) * Rx(-roll), the convention of LbMatrixMath.h.
auto rotationMatrix(const LbFloat3& degrees) noexcept -> Rotation
{
    auto sr = 0.0f, cr = 0.0f, sp = 0.0f, cp = 0.0f, sy = 0.0f, cy = 0.0f;
    deterministic::sinCosDegrees(degrees[0], sr, cr);
    deterministic::sinCosDegrees(degrees[1], sp, cp);
    deterministic::sinCosDegrees(degrees[2], sy, cy);
    auto rotation = Rotation{};
    rotation.m[0] = cy * cp;
    rotation.m[1] = (cy * sp) * sr - sy * cr;
    rotation.m[2] = (-cy * sp) * cr - sy * sr;
    rotation.m[3] = sy * cp;
    rotation.m[4] = (sy * sp) * sr + cy * cr;
    rotation.m[5] = (-sy * sp) * cr + cy * sr;
    rotation.m[6] = sp;
    rotation.m[7] = -cp * sr;
    rotation.m[8] = cp * cr;
    return rotation;
}

auto wrapDegrees(double radians) noexcept -> float
{
    auto degrees = radians * degreesPerRadian;
    if (degrees >= 180.0) degrees -= 360.0;
    return static_cast<float>(degrees);
}

// Euler angles (degrees) of a rotation matrix given as r[row * 3 + column]. Shared by Decompose and quaternion to
// Euler so both take the same gimbal branch.
auto eulerFromRotation(const float* r) noexcept -> LbFloat3
{
    const auto sinPitch = r[6] < -1.0f ? -1.0f : (r[6] > 1.0f ? 1.0f : r[6]);
    const auto cosPitch = deterministic::hypot(r[0], r[3]);
    const auto pitch = static_cast<float>(
        deterministic::atan2Radians(static_cast<double>(sinPitch), static_cast<double>(cosPitch)) * degreesPerRadian);
    if (cosPitch <= kLbGimbalTolerance)
    {
        const auto yaw = deterministic::atan2Radians(-static_cast<double>(r[1]), static_cast<double>(r[4]));
        return {0.0f, sinPitch < 0 ? -90.0f : 90.0f, wrapDegrees(yaw)};
    }
    const auto roll = deterministic::atan2Radians(-static_cast<double>(r[7]), static_cast<double>(r[8]));
    const auto yaw = deterministic::atan2Radians(static_cast<double>(r[3]), static_cast<double>(r[0]));
    return {wrapDegrees(roll), pitch, wrapDegrees(yaw)};
}

auto lengthSquared(const LbFloat4& q) noexcept -> float
{
    return ((q[0] * q[0] + q[1] * q[1]) + q[2] * q[2]) + q[3] * q[3];
}
} // namespace typed_rotation_detail

using typed_math_detail::finite;
using typed_math_detail::powerOfTwoScale;
using typed_math_detail::scaleValues;
using typed_rotation_detail::eulerFromRotation;
using typed_rotation_detail::lengthSquared;
using typed_rotation_detail::rotationMatrix;

auto makeTransform(const LbFloat3& position, const LbFloat3& rotationDegrees, const LbFloat3& scale,
                   TransformOrder order) noexcept -> LbMatrix3x4
{
    if (static_cast<unsigned>(order) > 5) return {};
    const auto rotation = rotationMatrix(rotationDegrees);
    const auto leftScale = order == TransformOrder::TSR || order == TransformOrder::STR || order == TransformOrder::SRT;
    auto result = LbMatrix3x4{};
    for (auto row = 0u; row < 3; ++row)
    {
        for (auto column = 0u; column < 3; ++column)
        {
            result[row * 4 + column] = rotation.m[row * 3 + column] * scale[leftScale ? row : column];
        }
    }
    auto translated = position;
    if (order == TransformOrder::STR)
    {
        for (auto lane = 0u; lane < 3; ++lane) translated[lane] = position[lane] * scale[lane];
    }
    else if (order == TransformOrder::RTS || order == TransformOrder::RST || order == TransformOrder::SRT)
    {
        auto local = position;
        if (order == TransformOrder::RST)
        {
            for (auto lane = 0u; lane < 3; ++lane) local[lane] = position[lane] * scale[lane];
        }
        for (auto row = 0u; row < 3; ++row)
        {
            translated[row] = (rotation.m[row * 3] * local[0] + rotation.m[row * 3 + 1] * local[1]) +
                              rotation.m[row * 3 + 2] * local[2];
        }
        if (order == TransformOrder::SRT)
        {
            for (auto lane = 0u; lane < 3; ++lane) translated[lane] = translated[lane] * scale[lane];
        }
    }
    for (auto lane = 0u; lane < 3; ++lane) result[lane * 4 + 3] = translated[lane];
    return result;
}

auto decompose(const LbMatrix3x4& matrix, LbDecomposed& result) noexcept -> bool
{
    result = {};
    if (!finite(matrix)) return false;
    const auto linear = toMatrix3x3(matrix);
    auto exponent = 0;
    if (!powerOfTwoScale(linear, exponent)) return false;
    const auto scaled = scaleValues(linear, std::ldexp(1.0f, -exponent));
    auto magnitudes = LbFloat3{};
    auto largest = 0.0f;
    for (auto column = 0u; column < 3; ++column)
    {
        const auto x = scaled[column], y = scaled[3 + column], z = scaled[6 + column];
        magnitudes[column] = std::sqrt((x * x + y * y) + z * z);
        if (magnitudes[column] > largest) largest = magnitudes[column];
    }
    for (auto column = 0u; column < 3; ++column)
    {
        if (!(magnitudes[column] > kLbDecomposeTolerance * largest)) return false;
    }
    float axes[9]{};
    for (auto row = 0u; row < 3; ++row)
    {
        for (auto column = 0u; column < 3; ++column) axes[row * 3 + column] = scaled[row * 3 + column] / magnitudes[column];
    }
    const auto dot = [&axes](unsigned first, unsigned second) noexcept
    { return (axes[first] * axes[second] + axes[3 + first] * axes[3 + second]) + axes[6 + first] * axes[6 + second]; };
    if (std::fabs(dot(0, 1)) > kLbShearTolerance || std::fabs(dot(0, 2)) > kLbShearTolerance ||
        std::fabs(dot(1, 2)) > kLbShearTolerance)
    {
        return false;
    }
    const auto determinant = (axes[0] * (axes[4] * axes[8] - axes[5] * axes[7]) -
                              axes[1] * (axes[3] * axes[8] - axes[5] * axes[6])) +
                             axes[2] * (axes[3] * axes[7] - axes[4] * axes[6]);
    if (std::fabs(std::fabs(determinant) - 1.0f) > 4.0f * kLbShearTolerance) return false;
    if (determinant < 0)
    {
        magnitudes[0] = -magnitudes[0];
        for (auto row = 0u; row < 3; ++row) axes[row * 3] = -axes[row * 3];
    }
    const auto unscale = std::ldexp(1.0f, exponent);
    auto candidate = LbDecomposed{};
    candidate.position = {matrix[3], matrix[7], matrix[11]};
    candidate.rotationDegrees = eulerFromRotation(axes);
    for (auto lane = 0u; lane < 3; ++lane) candidate.scale[lane] = magnitudes[lane] * unscale;
    if (!finite(candidate.scale)) return false;
    // The angles must rebuild the matrix (catches anything the checks above let through).
    const auto rebuilt = makeTransform(candidate.position, candidate.rotationDegrees, candidate.scale);
    for (auto row = 0u; row < 3; ++row)
    {
        for (auto column = 0u; column < 3; ++column)
        {
            const auto difference = std::fabs(rebuilt[row * 4 + column] - matrix[row * 4 + column]);
            if (!(difference <= kLbShearTolerance * std::fabs(candidate.scale[column]))) return false;
        }
    }
    result = candidate;
    return true;
}

auto decompose(const LbMatrix4x4& matrix, LbDecomposed& result) noexcept -> bool
{
    result = {};
    auto affine = LbMatrix3x4{};
    return toMatrix3x4(matrix, affine) && decompose(affine, result);
}

auto quaternionNormalize(const LbFloat4& value, LbFloat4& result) noexcept -> bool
{
    result = kLbIdentityQuaternion;
    auto exponent = 0;
    if (!finite(value) || !powerOfTwoScale(value, exponent)) return false;
    const auto scaled = scaleValues(value, std::ldexp(1.0f, -exponent));
    const auto length = std::sqrt(lengthSquared(scaled));
    for (auto lane = 0u; lane < 4; ++lane) result[lane] = scaled[lane] / length;
    return true;
}

auto quaternionConjugate(const LbFloat4& value) noexcept -> LbFloat4
{
    return {-value[0], -value[1], -value[2], value[3]};
}

auto quaternionInverse(const LbFloat4& value, LbFloat4& result) noexcept -> bool
{
    result = kLbIdentityQuaternion;
    auto exponent = 0;
    if (!finite(value) || !powerOfTwoScale(value, exponent)) return false;
    const auto factor = std::ldexp(1.0f, -exponent);
    const auto scaled = scaleValues(value, factor);
    const auto squared = lengthSquared(scaled);
    auto candidate = quaternionConjugate(scaled);
    for (auto& component : candidate) component = (component / squared) * factor;
    if (!finite(candidate)) return false;
    result = candidate;
    return true;
}

auto quaternionMultiply(const LbFloat4& a, const LbFloat4& b) noexcept -> LbFloat4
{
    return {((a[3] * b[0] + a[0] * b[3]) + a[1] * b[2]) - a[2] * b[1],
            ((a[3] * b[1] - a[0] * b[2]) + a[1] * b[3]) + a[2] * b[0],
            ((a[3] * b[2] + a[0] * b[1]) - a[1] * b[0]) + a[2] * b[3],
            ((a[3] * b[3] - a[0] * b[0]) - a[1] * b[1]) - a[2] * b[2]};
}

auto quaternionFromEuler(const LbFloat3& degrees) noexcept -> LbFloat4
{
    auto sx = 0.0f, cx = 0.0f, sy = 0.0f, cy = 0.0f, sz = 0.0f, cz = 0.0f;
    deterministic::sinCosDegrees(-degrees[0] * 0.5f, sx, cx);
    deterministic::sinCosDegrees(-degrees[1] * 0.5f, sy, cy);
    deterministic::sinCosDegrees(degrees[2] * 0.5f, sz, cz);
    return quaternionMultiply({0, 0, sz, cz}, quaternionMultiply({0, sy, 0, cy}, {sx, 0, 0, cx}));
}

auto quaternionToMatrix(const LbFloat4& value, LbMatrix3x3& result) noexcept -> bool
{
    auto q = LbFloat4{};
    const auto valid = quaternionNormalize(value, q);
    const auto x = q[0], y = q[1], z = q[2], w = q[3];
    result = {1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y - z * w), 2.0f * (x * z + y * w),
              2.0f * (x * y + z * w), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z - x * w),
              2.0f * (x * z - y * w), 2.0f * (y * z + x * w), 1.0f - 2.0f * (x * x + y * y)};
    return valid;
}

auto quaternionToEuler(const LbFloat4& value, LbFloat3& degrees) noexcept -> bool
{
    degrees = {};
    auto rotation = LbMatrix3x3{};
    if (!quaternionToMatrix(value, rotation)) return false;
    degrees = eulerFromRotation(rotation.data());
    return true;
}

auto quaternionFromAxisAngle(const LbFloat3& axis, float degrees, LbFloat4& result) noexcept -> bool
{
    auto unit = LbFloat4{};
    if (!std::isfinite(degrees) || !quaternionNormalize({axis[0], axis[1], axis[2], 0.0f}, unit))
    {
        result = kLbIdentityQuaternion;
        return false;
    }
    auto sine = 0.0f, cosine = 0.0f;
    deterministic::sinCosDegrees(degrees * 0.5f, sine, cosine);
    result = {unit[0] * sine, unit[1] * sine, unit[2] * sine, cosine};
    return true;
}

auto quaternionSlerp(const LbFloat4& a, const LbFloat4& b, float t, LbFloat4& result) noexcept -> bool
{
    result = kLbIdentityQuaternion;
    auto first = LbFloat4{}, second = LbFloat4{};
    if (!std::isfinite(t) || !quaternionNormalize(a, first) || !quaternionNormalize(b, second)) return false;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    auto dot = ((first[0] * second[0] + first[1] * second[1]) + first[2] * second[2]) + first[3] * second[3];
    if (dot < 0)
    {
        dot = -dot;
        for (auto& component : second) component = -component;
    }
    if (dot > 1.0f) dot = 1.0f;
    auto firstWeight = 1.0f - t, secondWeight = t;
    if (dot < kLbSlerpLinearDot)
    {
        const auto angle = deterministic::acosRadians(dot);
        const auto sine = deterministic::sinRadians(angle);
        firstWeight = deterministic::toFloat(deterministic::sinRadians((1.0 - t) * angle) / sine);
        secondWeight = deterministic::toFloat(deterministic::sinRadians(static_cast<double>(t) * angle) / sine);
    }
    auto blended = LbFloat4{};
    for (auto lane = 0u; lane < 4; ++lane) blended[lane] = firstWeight * first[lane] + secondWeight * second[lane];
    return quaternionNormalize(blended, result);
}

auto quaternionRotate(const LbFloat4& value, const LbFloat3& vector, LbFloat3& result) noexcept -> bool
{
    auto rotation = LbMatrix3x3{};
    if (!quaternionToMatrix(value, rotation))
    {
        result = vector;
        return false;
    }
    result = transform(rotation, vector);
    return true;
}
} // namespace liberafx::math::typed
