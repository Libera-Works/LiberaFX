// Generated from Core/Shared/Vm/ConstraintFormulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
#pragma once

#include "../Math/LbFloatPolicy.h"
#include "../Gpu/LbLslCpp.h"

#include <cmath>
#include <cstdint>

// Always inlined: as calls, the vectors go through memory and a contact takes up to twice as long.
#if defined(_MSC_VER)
#define LIBERAFX_CONSTRAINT_INLINE __forceinline
#else
#define LIBERAFX_CONSTRAINT_INLINE inline __attribute__((always_inline))
#endif

namespace liberafx::constraint_formula
{
using gpu_reference::abs;
using gpu_reference::ceil;
using gpu_reference::clamp;
using gpu_reference::cross;
using gpu_reference::dot;
using gpu_reference::Float2;
using gpu_reference::Float3;
using gpu_reference::Float4;
using gpu_reference::floor;
using gpu_reference::fmod;
using gpu_reference::isfinite;
using gpu_reference::length;
using gpu_reference::lerp;
using gpu_reference::max;
using gpu_reference::min;
using gpu_reference::normalize;
using gpu_reference::round;
using gpu_reference::rsqrt;
using gpu_reference::saturate;
using gpu_reference::sqrt;
using gpu_reference::trunc;
using gpu_reference::uint;

inline double abs(double v) noexcept { return std::fabs(v); }
inline double floor(double v) noexcept { return std::floor(v); }
inline double ceil(double v) noexcept { return std::ceil(v); }
inline double trunc(double v) noexcept { return std::trunc(v); }
inline double sqrt(double v) noexcept { return std::sqrt(v); }
inline double rsqrt(double v) noexcept { return 1.0 / std::sqrt(v); }
inline double fmod(double a, double b) noexcept { return std::fmod(a, b); }
inline double min(double a, double b) noexcept { return a < b ? a : b; }
inline double max(double a, double b) noexcept { return a > b ? a : b; }
inline double clamp(double v, double lo, double hi) noexcept { return min(max(v, lo), hi); }
inline double round(double v) noexcept { return std::nearbyint(v); }
inline double lerp(double a, double b, double t) noexcept { return a + (b - a) * t; }
inline bool isfinite(double v) noexcept { return std::isfinite(v); }
inline double saturate(double v) noexcept { return clamp(v, 0.0, 1.0); }

template <typename Real> LIBERAFX_CONSTRAINT_INLINE Float3<Real> LiberaConstraintDirection(const Float3<Real>& a) noexcept
{
    Real size = length(a);
    return size > Real(9.999999974752427e-7) ? a * (Real(1.0) / (size > Real(9.999999974752427e-7) ? size : Real(9.999999974752427e-7))) : Float3<Real>(Real(0.0), Real(1.0), Real(0.0));
}

template <typename Real> LIBERAFX_CONSTRAINT_INLINE Float4<Real> LiberaConstraintContact(uint kind, bool inside, const Float3<Real>& position, const Float3<Real>& center, const Float3<Real>& size) noexcept
{
    Float3<Real> local = position - center;
    if (kind == 0u)
    {
        Float3<Real> up = LiberaConstraintDirection(size);
        return Float4<Real>(up, dot(local, up));
    }
    if (kind == 1u)
    {
        Float3<Real> away = LiberaConstraintDirection(local);
        Real reach = length(local);
        return inside ? Float4<Real>(away * -Real(1.0), size.x - reach) : Float4<Real>(away, reach - size.x);
    }
    Float3<Real> h = max(size, Float3<Real>(Real(0.0), Real(0.0), Real(0.0)));
    Real ax = h.x - abs(local.x);
    Real ay = h.y - abs(local.y);
    Real az = h.z - abs(local.z);
    Real least = min(ax, min(ay, az));
    Float3<Real> face = Float3<Real>(Real(0.0), Real(0.0), local.z < Real(0.0) ? -Real(1.0) : Real(1.0));
    if (!(least < ax)) face = Float3<Real>(local.x < Real(0.0) ? -Real(1.0) : Real(1.0), Real(0.0), Real(0.0));
    else if (!(least < ay)) face = Float3<Real>(Real(0.0), local.y < Real(0.0) ? -Real(1.0) : Real(1.0), Real(0.0));
    if (inside) return Float4<Real>(face * -Real(1.0), least);
    Float3<Real> clamped = max(min(local, h), h * -Real(1.0));
    Float3<Real> outside = local - clamped;
    Real gap = length(outside);
    bool isOutside = gap > Real(9.999999974752427e-7);
    return isOutside ? Float4<Real>(outside * (Real(1.0) / (isOutside ? gap : Real(9.999999974752427e-7))), gap) : Float4<Real>(face, -least);
}

template <typename Real> LIBERAFX_CONSTRAINT_INLINE Float3<Real> LiberaConstraintPushOut(const Float3<Real>& x, const Float4<Real>& contact, Real radius) noexcept
{
    if (contact.w < radius)
    {
        Real push = radius - contact.w;
        return x + contact.xyz() * push;
    }
    return x;
}

template <typename Real> LIBERAFX_CONSTRAINT_INLINE Float3<Real> LiberaConstraintFriction(const Float3<Real>& start, const Float3<Real>& x, const Float3<Real>& carried, const Float3<Real>& normal, Real share) noexcept
{
    Float3<Real> slide = x - start - carried;
    Real part = dot(slide, normal);
    return x - (slide - normal * part) * share;
}

template <typename Real> LIBERAFX_CONSTRAINT_INLINE Float4<Real> LiberaConstraintTetherStep(const Float3<Real>& d, Real len, Real most, Real wi, Real wj, Real relaxation, Real multiplier) noexcept
{
    if (!(len > Real(0.0))) return Float4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(0.0));
    Real weight = wi + wj;
    if (!(weight > Real(0.0))) return Float4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(0.0));
    Real next = min(multiplier + relaxation * (most - len) / weight, Real(0.0));
    Real delta = next - multiplier;
    if (!isfinite(delta)) return Float4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(0.0));
    return Float4<Real>((wi * delta) * d / len, delta);
}

template <typename Real> LIBERAFX_CONSTRAINT_INLINE Float4<Real> LiberaConstraintLinkStep(const Float3<Real>& d, Real len, Real rest, Real wi, Real wj, Real alpha, Real relaxation, Real multiplier) noexcept
{
    if (!(len > Real(0.0))) return Float4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(0.0));
    Real denominator = wi + wj + alpha;
    if (!(denominator > Real(0.0))) return Float4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(0.0));
    Real delta = relaxation * (-(len - rest) - alpha * multiplier) / denominator;
    if (!isfinite(delta)) return Float4<Real>(Real(0.0), Real(0.0), Real(0.0), Real(0.0));
    return Float4<Real>((wi * delta) * d / len, delta);
}
} // namespace liberafx::constraint_formula

#undef LIBERAFX_CONSTRAINT_INLINE
