#include "liberafx/math/LbFloatPolicy.h"
#include "liberafx/math/LbTypedMath.h"
#include "LbTypedMathInternal.h"

#include <cmath>
#include <cstddef>

// #144 matrix operations in float. Sums run over k = 0, 1, 2(, 3) left to right; the translation is added last.
namespace liberafx::math::typed
{
namespace typed_math_detail
{
// Inverse of a 3x3 (adjugate / determinant) on values already scaled into [-1, 1].
auto invertScaled3x3(const LbMatrix3x3& m, LbMatrix3x3& result) noexcept -> bool
{
    const auto c00 = m[4] * m[8] - m[5] * m[7];
    const auto c01 = m[5] * m[6] - m[3] * m[8];
    const auto c02 = m[3] * m[7] - m[4] * m[6];
    const auto c10 = m[2] * m[7] - m[1] * m[8];
    const auto c11 = m[0] * m[8] - m[2] * m[6];
    const auto c12 = m[1] * m[6] - m[0] * m[7];
    const auto c20 = m[1] * m[5] - m[2] * m[4];
    const auto c21 = m[2] * m[3] - m[0] * m[5];
    const auto c22 = m[0] * m[4] - m[1] * m[3];
    const auto determinant = (m[0] * c00 + m[1] * c01) + m[2] * c02;
    const auto bound = (rowLength3(m[0], m[1], m[2]) * rowLength3(m[3], m[4], m[5])) * rowLength3(m[6], m[7], m[8]);
    if (!(std::fabs(determinant) > kLbInverseTolerance * bound)) return false;
    result = {c00 / determinant, c10 / determinant, c20 / determinant,
              c01 / determinant, c11 / determinant, c21 / determinant,
              c02 / determinant, c12 / determinant, c22 / determinant};
    return true;
}

} // namespace typed_math_detail

using typed_math_detail::finite;
using typed_math_detail::finiteOrClear;
using typed_math_detail::invertScaled3x3;
using typed_math_detail::powerOfTwoScale;
using typed_math_detail::rowLength4;
using typed_math_detail::scaleValues;

auto multiply(const LbMatrix3x3& a, const LbMatrix3x3& b) noexcept -> LbMatrix3x3
{
    auto c = LbMatrix3x3{};
    for (auto row = 0u; row < 3; ++row)
    {
        for (auto column = 0u; column < 3; ++column)
        {
            c[row * 3 + column] = (a[row * 3] * b[column] + a[row * 3 + 1] * b[3 + column]) + a[row * 3 + 2] * b[6 + column];
        }
    }
    return c;
}

auto multiply(const LbMatrix3x4& a, const LbMatrix3x4& b) noexcept -> LbMatrix3x4
{
    auto c = LbMatrix3x4{};
    for (auto row = 0u; row < 3; ++row)
    {
        const auto* r = &a[row * 4];
        for (auto column = 0u; column < 4; ++column)
        {
            c[row * 4 + column] = (r[0] * b[column] + r[1] * b[4 + column]) + r[2] * b[8 + column];
        }
        c[row * 4 + 3] = c[row * 4 + 3] + r[3];
    }
    return c;
}

auto multiply(const LbMatrix4x4& a, const LbMatrix4x4& b) noexcept -> LbMatrix4x4
{
    auto c = LbMatrix4x4{};
    for (auto row = 0u; row < 4; ++row)
    {
        const auto* r = &a[row * 4];
        for (auto column = 0u; column < 4; ++column)
        {
            c[row * 4 + column] =
                ((r[0] * b[column] + r[1] * b[4 + column]) + r[2] * b[8 + column]) + r[3] * b[12 + column];
        }
    }
    return c;
}

auto transform(const LbMatrix3x3& m, const LbFloat3& v) noexcept -> LbFloat3
{
    return {(m[0] * v[0] + m[1] * v[1]) + m[2] * v[2], (m[3] * v[0] + m[4] * v[1]) + m[5] * v[2],
            (m[6] * v[0] + m[7] * v[1]) + m[8] * v[2]};
}

auto transformPoint(const LbMatrix3x4& m, const LbFloat3& p) noexcept -> LbFloat3
{
    return {((m[0] * p[0] + m[1] * p[1]) + m[2] * p[2]) + m[3], ((m[4] * p[0] + m[5] * p[1]) + m[6] * p[2]) + m[7],
            ((m[8] * p[0] + m[9] * p[1]) + m[10] * p[2]) + m[11]};
}

auto transformDirection(const LbMatrix3x4& m, const LbFloat3& d) noexcept -> LbFloat3
{
    return {(m[0] * d[0] + m[1] * d[1]) + m[2] * d[2], (m[4] * d[0] + m[5] * d[1]) + m[6] * d[2],
            (m[8] * d[0] + m[9] * d[1]) + m[10] * d[2]};
}

auto transformPoint(const LbMatrix4x4& m, const LbFloat3& p) noexcept -> LbFloat4
{
    auto result = LbFloat4{};
    for (auto row = 0u; row < 4; ++row)
    {
        result[row] = ((m[row * 4] * p[0] + m[row * 4 + 1] * p[1]) + m[row * 4 + 2] * p[2]) + m[row * 4 + 3];
    }
    return result;
}

auto transformDirection(const LbMatrix4x4& m, const LbFloat3& d) noexcept -> LbFloat4
{
    auto result = LbFloat4{};
    for (auto row = 0u; row < 4; ++row)
    {
        result[row] = (m[row * 4] * d[0] + m[row * 4 + 1] * d[1]) + m[row * 4 + 2] * d[2];
    }
    return result;
}

auto inverse(const LbMatrix3x3& matrix, LbMatrix3x3& result) noexcept -> bool
{
    result.fill(0);
    auto exponent = 0;
    if (!finite(matrix) || !powerOfTwoScale(matrix, exponent)) return false;
    // M = 2^e * S, so M^-1 = S^-1 * 2^-e.
    auto scaled = LbMatrix3x3{};
    if (!invertScaled3x3(scaleValues(matrix, std::ldexp(1.0f, -exponent)), scaled)) return false;
    result = scaleValues(scaled, std::ldexp(1.0f, -exponent));
    return finiteOrClear(result);
}

auto inverse(const LbMatrix3x4& matrix, LbMatrix3x4& result) noexcept -> bool
{
    result.fill(0);
    if (!finite(matrix)) return false;
    auto linearInverse = LbMatrix3x3{};
    if (!inverse(toMatrix3x3(matrix), linearInverse)) return false;
    // t' = -(L^-1 * t)
    for (auto row = 0u; row < 3; ++row)
    {
        for (auto column = 0u; column < 3; ++column) result[row * 4 + column] = linearInverse[row * 3 + column];
        result[row * 4 + 3] = -((linearInverse[row * 3] * matrix[3] + linearInverse[row * 3 + 1] * matrix[7]) +
                                linearInverse[row * 3 + 2] * matrix[11]);
    }
    return finiteOrClear(result);
}

auto inverse(const LbMatrix4x4& matrix, LbMatrix4x4& result) noexcept -> bool
{
    result.fill(0);
    auto exponent = 0;
    if (!finite(matrix) || !powerOfTwoScale(matrix, exponent)) return false;
    const auto a = scaleValues(matrix, std::ldexp(1.0f, -exponent));
    // Cofactors from 2x2 sub-determinants of the top two and bottom two rows (branch-free; the GPU does the same).
    const auto s0 = a[0] * a[5] - a[4] * a[1];
    const auto s1 = a[0] * a[6] - a[4] * a[2];
    const auto s2 = a[0] * a[7] - a[4] * a[3];
    const auto s3 = a[1] * a[6] - a[5] * a[2];
    const auto s4 = a[1] * a[7] - a[5] * a[3];
    const auto s5 = a[2] * a[7] - a[6] * a[3];
    const auto c5 = a[10] * a[15] - a[14] * a[11];
    const auto c4 = a[9] * a[15] - a[13] * a[11];
    const auto c3 = a[9] * a[14] - a[13] * a[10];
    const auto c2 = a[8] * a[15] - a[12] * a[11];
    const auto c1 = a[8] * a[14] - a[12] * a[10];
    const auto c0 = a[8] * a[13] - a[12] * a[9];
    const auto determinant = ((((s0 * c5 - s1 * c4) + s2 * c3) + s3 * c2) - s4 * c1) + s5 * c0;
    const auto bound = ((rowLength4(a[0], a[1], a[2], a[3]) * rowLength4(a[4], a[5], a[6], a[7])) *
                        rowLength4(a[8], a[9], a[10], a[11])) * rowLength4(a[12], a[13], a[14], a[15]);
    if (!(std::fabs(determinant) > kLbInverseTolerance * bound)) return false;
    const auto adjugate = LbMatrix4x4{
        (a[5] * c5 - a[6] * c4) + a[7] * c3,     ((-a[1] * c5) + a[2] * c4) - a[3] * c3,
        (a[13] * s5 - a[14] * s4) + a[15] * s3,  ((-a[9] * s5) + a[10] * s4) - a[11] * s3,
        ((-a[4] * c5) + a[6] * c2) - a[7] * c1,  (a[0] * c5 - a[2] * c2) + a[3] * c1,
        ((-a[12] * s5) + a[14] * s2) - a[15] * s1, (a[8] * s5 - a[10] * s2) + a[11] * s1,
        (a[4] * c4 - a[5] * c2) + a[7] * c0,     ((-a[0] * c4) + a[1] * c2) - a[3] * c0,
        (a[12] * s4 - a[13] * s2) + a[15] * s0,  ((-a[8] * s4) + a[9] * s2) - a[11] * s0,
        ((-a[4] * c3) + a[5] * c1) - a[6] * c0,  (a[0] * c3 - a[1] * c1) + a[2] * c0,
        ((-a[12] * s3) + a[13] * s1) - a[14] * s0, (a[8] * s3 - a[9] * s1) + a[10] * s0};
    const auto unscale = std::ldexp(1.0f, -exponent);
    for (auto index = 0u; index < 16; ++index) result[index] = (adjugate[index] / determinant) * unscale;
    return finiteOrClear(result);
}

auto toMatrix4x4(const LbMatrix3x4& m) noexcept -> LbMatrix4x4
{
    return {m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], 0, 0, 0, 1};
}

auto toMatrix3x4(const LbMatrix3x3& m) noexcept -> LbMatrix3x4
{
    return {m[0], m[1], m[2], 0, m[3], m[4], m[5], 0, m[6], m[7], m[8], 0};
}

auto toMatrix3x3(const LbMatrix3x4& m) noexcept -> LbMatrix3x3
{
    return {m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]};
}

auto toMatrix3x4(const LbMatrix4x4& m, LbMatrix3x4& result) noexcept -> bool
{
    for (auto index = 0u; index < 12; ++index) result[index] = m[index];
    return finite(m) && m[12] == 0 && m[13] == 0 && m[14] == 0 && m[15] == 1;
}
} // namespace liberafx::math::typed
