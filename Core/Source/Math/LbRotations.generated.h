// Generated from Core/Shared/Vm/Rotations.lsl by Tools/Write-Rotations.py. DO NOT EDIT.
#pragma once

#include "LbRotationMath.h"

namespace liberafx::math::rotations
{
template <typename Real> inline Real4<Real> LiberaRotationUnit(Real4<Real> q) noexcept
{
    Real4<Real> unit = LiberaFormulaNormalize(q);
    return dot(unit, unit) > Real(0.5) ? unit : Real4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(1.0));
}

template <typename Real> inline Real4<Real> LiberaRotationConjugate(Real4<Real> q) noexcept
{
    return q * Real4<Real>(-Real(1.0), -Real(1.0), -Real(1.0), Real(1.0));
}

template <typename Real> inline Real4<Real> LiberaRotationInverse(Real4<Real> q) noexcept
{
    Real4<Real> unit = LiberaFormulaNormalize(q);
    return dot(unit, unit) > Real(0.5) ? LiberaRotationConjugate(unit) / length(q) : Real4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(1.0));
}

template <typename Real> inline Real4<Real> LiberaRotationMultiply(Real4<Real> a, Real4<Real> b) noexcept
{
    return Real4<Real>(a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}

template <typename Real> inline Real4<Real> LiberaRotationFromEuler(Real3<Real> degrees) noexcept
{
    Real3<Real> halves = degrees * Real3<Real>(-Real(0.5), -Real(0.5), Real(0.5));
    Real sx = LiberaMathSinDegrees(halves.x);
    Real cx = LiberaMathCosDegrees(halves.x);
    Real sy = LiberaMathSinDegrees(halves.y);
    Real cy = LiberaMathCosDegrees(halves.y);
    Real sz = LiberaMathSinDegrees(halves.z);
    Real cz = LiberaMathCosDegrees(halves.z);
    Real x = cy * sx;
    Real y = sy * cx;
    Real z = -(sy * sx);
    Real w = cy * cx;
    return Real4<Real>(cz * x - sz * y, cz * y + sz * x, cz * z + sz * w, cz * w - sz * z);
}

template <typename Real> inline Real4<Real> LiberaRotationAxisAngle(Real3<Real> axis, Real degrees) noexcept
{
    Real3<Real> unit = LiberaFormulaNormalize(axis);
    Real3<Real> part = unit * LiberaMathSinDegrees(degrees * Real(0.5));
    Real cosine = LiberaMathCosDegrees(degrees * Real(0.5));
    return dot(unit, unit) > Real(0.5) ? Real4<Real>(part.x, part.y, part.z, cosine) : Real4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(1.0));
}

template <typename Real> inline Real LiberaRotationWrapped(Real degrees) noexcept
{
    return degrees < Real(180.0) ? degrees : degrees - Real(360.0);
}

template <typename Real> inline Real3<Real> LiberaRotationToEuler(Real4<Real> q) noexcept
{
    Real4<Real> r = LiberaRotationUnit(q);
    Real m00 = Real(1.0) - Real(2.0) * (r.y * r.y + r.z * r.z);
    Real m01 = Real(2.0) * (r.x * r.y - r.z * r.w);
    Real m10 = Real(2.0) * (r.x * r.y + r.z * r.w);
    Real m11 = Real(1.0) - Real(2.0) * (r.x * r.x + r.z * r.z);
    Real m20 = Real(2.0) * (r.x * r.z - r.y * r.w);
    Real m21 = Real(2.0) * (r.y * r.z + r.x * r.w);
    Real m22 = Real(1.0) - Real(2.0) * (r.x * r.x + r.y * r.y);
    Real sine = clamp(m20, -Real(1.0), Real(1.0));
    Real cosine = sqrt(m00 * m00 + m10 * m10);
    Real up = sine < Real(0.0) ? -Real(90.0) : Real(90.0);
    Real3<Real> locked = Real3<Real>(Real(0.0), up, LiberaRotationWrapped(LiberaMathAtan2(-m01, m11) * Real(57.29577951308232)));
    Real roll = LiberaRotationWrapped(LiberaMathAtan2(-m21, m22) * Real(57.29577951308232));
    Real yaw = LiberaRotationWrapped(LiberaMathAtan2(m10, m00) * Real(57.29577951308232));
    return cosine > Real(0.000244140625) ? Real3<Real>(roll, LiberaMathAtan2(sine, cosine) * Real(57.29577951308232), yaw) : locked;
}

template <typename Real> inline Real4<Real> LiberaRotationSlerp(Real4<Real> start, Real4<Real> end, Real t) noexcept
{
    Real4<Real> first = LiberaRotationUnit(start);
    Real4<Real> other = LiberaRotationUnit(end);
    Real near = dot(first, other);
    Real4<Real> second = near < Real(0.0) ? other * -Real(1.0) : other;
    Real part = saturate(t);
    Real angle = Real(2.0) * LiberaMathAtan2(length(first - second), length(first + second));
    Real sine = LiberaMathSin(angle);
    bool far = abs(near) < Real(0.9995);
    Real before = far ? LiberaMathSin((Real(1.0) - part) * angle) / sine : Real(1.0) - part;
    Real after = far ? LiberaMathSin(part * angle) / sine : part;
    return LiberaRotationUnit(first * before + second * after);
}

template <typename Real> inline Real3<Real> LiberaRotationRotate(Real4<Real> q, Real3<Real> v) noexcept
{
    Real4<Real> r = LiberaRotationUnit(q);
    Real3<Real> axis = Real3<Real>(r.x, r.y, r.z);
    Real3<Real> across = cross(axis, v) * Real(2.0);
    return v + across * r.w + cross(axis, across);
}

template <typename Real> inline Real3<Real> LiberaRotationRow0(Real3<Real> s, Real3<Real> c) noexcept
{
    return Real3<Real>(c.z * c.y, c.z * s.y * s.x - s.z * c.x, -(c.z * s.y * c.x + s.z * s.x));
}

template <typename Real> inline Real3<Real> LiberaRotationRow1(Real3<Real> s, Real3<Real> c) noexcept
{
    return Real3<Real>(s.z * c.y, s.z * s.y * s.x + c.z * c.x, c.z * s.x - s.z * s.y * c.x);
}

template <typename Real> inline Real3<Real> LiberaRotationRow2(Real3<Real> s, Real3<Real> c) noexcept
{
    return Real3<Real>(s.y, -(c.y * s.x), c.y * c.x);
}

template <typename Real> inline Real4<Real> LiberaRotationCofactors(Real3<Real> a, Real3<Real> b, Real3<Real> c, Real3<Real> d) noexcept
{
    Real s0 = a.y * b.z - b.y * a.z;
    Real s1 = a.x * b.z - b.x * a.z;
    Real s2 = a.x * b.y - b.x * a.y;
    Real c0 = c.y * d.z - d.y * c.z;
    Real c1 = c.x * d.z - d.x * c.z;
    Real c2 = c.x * d.y - d.x * c.y;
    return Real4<Real>(b.x * c0 - b.y * c1 + b.z * c2, -(a.x * c0 - a.y * c1 + a.z * c2), d.x * s0 - d.y * s1 + d.z * s2, -(c.x * s0 - c.y * s1 + c.z * s2));
}

} // namespace liberafx::math::rotations
