#pragma once

// #562: what the functions of Core/Shared/Vm/Rotations.lsl are made of, for float and for double (LbRotations.generated.h).
#include "LbFloatPolicy.h"
#include "LbDeterministicMath.h"

#include <cmath>

namespace liberafx::math::rotations
{
template <typename Real> struct Real3 final
{
    Real x{}, y{}, z{};
    Real3() = default;
    Real3(Real a, Real b, Real c) noexcept : x(a), y(b), z(c) {}
    friend auto operator+(const Real3& a, const Real3& b) noexcept -> Real3 { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend auto operator*(const Real3& a, const Real3& b) noexcept -> Real3 { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
    friend auto operator*(const Real3& a, Real b) noexcept -> Real3 { return {a.x * b, a.y * b, a.z * b}; }
    friend auto operator/(const Real3& a, Real b) noexcept -> Real3 { return {a.x / b, a.y / b, a.z / b}; }
};

template <typename Real> struct Real4 final
{
    Real x{}, y{}, z{}, w{};
    Real4() = default;
    Real4(Real a, Real b, Real c, Real d) noexcept : x(a), y(b), z(c), w(d) {}
    friend auto operator+(const Real4& a, const Real4& b) noexcept -> Real4 { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
    friend auto operator-(const Real4& a, const Real4& b) noexcept -> Real4 { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
    friend auto operator*(const Real4& a, const Real4& b) noexcept -> Real4 { return {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w}; }
    friend auto operator*(const Real4& a, Real b) noexcept -> Real4 { return {a.x * b, a.y * b, a.z * b, a.w * b}; }
    friend auto operator/(const Real4& a, Real b) noexcept -> Real4 { return {a.x / b, a.y / b, a.z / b, a.w / b}; }
};

template <typename Real> auto dot(const Real3<Real>& a, const Real3<Real>& b) noexcept -> Real { return a.x * b.x + a.y * b.y + a.z * b.z; }
template <typename Real> auto dot(const Real4<Real>& a, const Real4<Real>& b) noexcept -> Real { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
template <typename Real> auto cross(const Real3<Real>& a, const Real3<Real>& b) noexcept -> Real3<Real>
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline auto larger(double a, double b) noexcept -> double { return a < b ? b : a; }
inline auto larger(float a, float b) noexcept -> float { return a < b ? b : a; }
template <typename Real> auto largest(const Real3<Real>& v) noexcept -> Real { return larger(larger(std::fabs(v.x), std::fabs(v.y)), std::fabs(v.z)); }
template <typename Real> auto largest(const Real4<Real>& v) noexcept -> Real
{
    return larger(larger(larger(std::fabs(v.x), std::fabs(v.y)), std::fabs(v.z)), std::fabs(v.w));
}

// Both divide by the largest number first, so that no square is too large or too small.
template <typename Vector> auto length(const Vector& v) noexcept
{
    const auto size = largest(v);
    if (!(size > 0)) return size;
    const auto part = v / size;
    return std::sqrt(dot(part, part)) * size;
}
template <typename Vector> auto LiberaFormulaNormalize(const Vector& v) noexcept -> Vector
{
    const auto size = largest(v);
    if (!(size > 0) || !std::isfinite(size)) return {};
    const auto part = v / size;
    return part / std::sqrt(dot(part, part));
}

template <typename Real> auto abs(Real x) noexcept -> Real { return std::fabs(x); }
template <typename Real> auto sqrt(Real x) noexcept -> Real { return std::sqrt(x); }
template <typename Real> auto clamp(Real x, Real low, Real high) noexcept -> Real { return x < low ? low : (high < x ? high : x); }
template <typename Real> auto saturate(Real x) noexcept -> Real { return clamp(x, Real(0), Real(1)); }
template <typename Real> auto LiberaMathSin(Real x) noexcept -> Real { return static_cast<Real>(deterministic::sinRadians(x)); }
template <typename Real> auto LiberaMathAtan2(Real y, Real x) noexcept -> Real { return static_cast<Real>(deterministic::atan2Radians(y, x)); }
template <typename Real> auto LiberaMathSinDegrees(Real x) noexcept -> Real
{
    Real sine{}, cosine{};
    deterministic::sinCosDegrees(x, sine, cosine);
    return sine;
}
template <typename Real> auto LiberaMathCosDegrees(Real x) noexcept -> Real
{
    Real sine{}, cosine{};
    deterministic::sinCosDegrees(x, sine, cosine);
    return cosine;
}
} // namespace liberafx::math::rotations
