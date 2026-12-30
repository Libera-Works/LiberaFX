#pragma once

// #291: the subset of the portable shader language (Core/Shared/Shaders, docs/design/shader-sdk.md) that the GPU
// interpreter's operand-only operations use, as C++, so the native library can compile the shader sources themselves
// (LbInteropGpuReference.cpp) and give the GPU's values without a hand-written copy. Include LbFloatPolicy.h first.
// The build turns the shader text into C++ first (LslToCpp.cmake): float literals get an f suffix,
// a swizzle .xyz becomes the call .xyz(), and `inout T name` becomes `T& name`.

#include <cmath>
#include <cstdint>
#include <cstring>

namespace liberafx::gpu_reference
{
using uint = std::uint32_t;

template <typename Real> struct Float2;
template <typename Real> struct Float3;
template <typename Real> struct Float2Ref;
template <typename Real> struct Float3Ref;
template <typename Real> struct Float4;
struct int2;
struct int3;
struct uint3;

template <typename Real> struct Float2
{
    Real x = 0, y = 0;
    Float2() = default;
    Float2(Real a, Real b) : x(a), y(b) {}
    explicit Float2(const int2& v);
};

template <typename Real> struct Float3
{
    Real x = 0, y = 0, z = 0;
    Float3() = default;
    Float3(Real a, Real b, Real c) : x(a), y(b), z(c) {}
    Float3(Real a, const Float2<Real>& v) : x(a), y(v.x), z(v.y) {}
    explicit Float3(const int3& v);
    Float2<Real> yz() const { return {y, z}; }
    inline Float2Ref<Real> yz();
};

// Swizzles of two and three lanes that can be read and written (.xy = ..., .yzw += ...).
template <typename Real> struct Float2Ref
{
    Real& a;
    Real& b;
    operator Float2<Real>() const { return {a, b}; }
    Float2Ref& operator=(const Float2<Real>& v)
    {
        a = v.x;
        b = v.y;
        return *this;
    }
    Float2Ref& operator=(const Float2Ref& v) { return *this = static_cast<Float2<Real>>(v); }
};

template <typename Real> inline Float2Ref<Real> Float3<Real>::yz() { return {y, z}; }

template <typename Real> struct Float3Ref
{
    Real& a;
    Real& b;
    Real& c;
    operator Float3<Real>() const { return {a, b, c}; }
    Float3Ref& operator=(const Float3<Real>& v)
    {
        a = v.x;
        b = v.y;
        c = v.z;
        return *this;
    }
    Float3Ref& operator=(const Float3Ref& v) { return *this = static_cast<Float3<Real>>(v); }
    Float3Ref& operator+=(const Float3<Real>& v)
    {
        a += v.x;
        b += v.y;
        c += v.z;
        return *this;
    }
};

template <typename Real> struct Float4
{
    Real x = 0, y = 0, z = 0, w = 0;
    Float4() = default;
    Float4(Real a, Real b, Real c, Real d) : x(a), y(b), z(c), w(d) {}
    Float4(Real a, const Float3<Real>& v) : x(a), y(v.x), z(v.y), w(v.z) {}
    Float4(const Float3<Real>& v, Real d) : x(v.x), y(v.y), z(v.z), w(d) {}
    Float4(const Float2<Real>& v, Real c, Real d) : x(v.x), y(v.y), z(c), w(d) {}
    Float2<Real> xy() const { return {x, y}; }
    Float2<Real> yz() const { return {y, z}; }
    Float2<Real> zw() const { return {z, w}; }
    Float3<Real> xyz() const { return {x, y, z}; }
    Float3<Real> yzw() const { return {y, z, w}; }
    Float2Ref<Real> xy() { return {x, y}; }
    Float2Ref<Real> yz() { return {y, z}; }
    Float2Ref<Real> zw() { return {z, w}; }
    Float3Ref<Real> xyz() { return {x, y, z}; }
    Float3Ref<Real> yzw() { return {y, z, w}; }
    Float4 xxxx() const { return {x, x, x, x}; }
    Real& operator[](uint index) { return index == 0u ? x : index == 1u ? y : index == 2u ? z : w; }
    Real operator[](uint index) const { return index == 0u ? x : index == 1u ? y : index == 2u ? z : w; }
};

using float2 = Float2<float>;
using float3 = Float3<float>;
using float4 = Float4<float>;
using float2Ref = Float2Ref<float>;
using float3Ref = Float3Ref<float>;

struct int2
{
    int x = 0, y = 0;
    int2() = default;
    int2(int a, int b) : x(a), y(b) {}
    explicit int2(const float2& v) : x(static_cast<int>(v.x)), y(static_cast<int>(v.y)) {}
};
template <typename Real> inline Float2<Real>::Float2(const int2& v) : x(static_cast<Real>(v.x)), y(static_cast<Real>(v.y)) {}
inline int2 operator+(const int2& a, const int2& b) { return {a.x + b.x, a.y + b.y}; }

struct int3
{
    int x = 0, y = 0, z = 0;
    int3() = default;
    int3(int a, int b, int c) : x(a), y(b), z(c) {}
    explicit int3(const float3& v) : x(static_cast<int>(v.x)), y(static_cast<int>(v.y)), z(static_cast<int>(v.z)) {}
    explicit int3(const uint3& v);
};
template <typename Real> inline Float3<Real>::Float3(const int3& v) : x(static_cast<Real>(v.x)), y(static_cast<Real>(v.y)), z(static_cast<Real>(v.z)) {}
inline int3 operator+(const int3& a, const int3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

struct uint3
{
    uint x = 0, y = 0, z = 0;
    uint3() = default;
    uint3(uint a, uint b, uint c) : x(a), y(b), z(c) {}
    explicit uint3(const float3& v) : x(static_cast<uint>(v.x)), y(static_cast<uint>(v.y)), z(static_cast<uint>(v.z)) {}
};
inline int3::int3(const uint3& v) : x(static_cast<int>(v.x)), y(static_cast<int>(v.y)), z(static_cast<int>(v.z)) {}

struct uint4
{
    uint x = 0, y = 0, z = 0, w = 0;
    uint4() = default;
    uint4(uint a, uint b, uint c, uint d) : x(a), y(b), z(c), w(d) {}
    uint& operator[](uint index) { return index == 0u ? x : index == 1u ? y : index == 2u ? z : w; }
};

// Lane-wise arithmetic, written out per type (no templates, so a swizzle converts implicitly).
#define LIBERAFX_LSL_VECTOR_OPS(T, Real, SPLAT, LANES)                                                                 \
    inline T operator+(const T& a, const T& b) { T r; LANES(r, a, b, +); return r; }                                   \
    inline T operator-(const T& a, const T& b) { T r; LANES(r, a, b, -); return r; }                                   \
    inline T operator*(const T& a, const T& b) { T r; LANES(r, a, b, *); return r; }                                   \
    inline T operator/(const T& a, const T& b) { T r; LANES(r, a, b, /); return r; }                                   \
    inline T operator+(const T& a, Real s) { return a + SPLAT<Real>(s); }                                              \
    inline T operator-(const T& a, Real s) { return a - SPLAT<Real>(s); }                                              \
    inline T operator*(const T& a, Real s) { return a * SPLAT<Real>(s); }                                              \
    inline T operator/(const T& a, Real s) { return a / SPLAT<Real>(s); }                                              \
    inline T operator+(Real s, const T& a) { return SPLAT<Real>(s) + a; }                                              \
    inline T operator-(Real s, const T& a) { return SPLAT<Real>(s) - a; }                                              \
    inline T operator*(Real s, const T& a) { return SPLAT<Real>(s) * a; }                                              \
    inline T& operator+=(T& a, const T& b) { return a = a + b; }                                                      \
    inline T& operator-=(T& a, const T& b) { return a = a - b; }                                                      \
    inline T& operator*=(T& a, const T& b) { return a = a * b; }

#define LIBERAFX_LSL_LANES2(r, a, b, op) r.x = a.x op b.x; r.y = a.y op b.y
#define LIBERAFX_LSL_LANES3(r, a, b, op) r.x = a.x op b.x; r.y = a.y op b.y; r.z = a.z op b.z
#define LIBERAFX_LSL_LANES4(r, a, b, op) r.x = a.x op b.x; r.y = a.y op b.y; r.z = a.z op b.z; r.w = a.w op b.w

inline float2 splatfloat2(float s) { return {s, s}; }
inline float3 splatfloat3(float s) { return {s, s, s}; }
inline float4 splatfloat4(float s) { return {s, s, s, s}; }
template <typename Real> inline Float2<Real> splat2(Real s) { return {s, s}; }
template <typename Real> inline Float3<Real> splat3(Real s) { return {s, s, s}; }
template <typename Real> inline Float4<Real> splat4(Real s) { return {s, s, s, s}; }
LIBERAFX_LSL_VECTOR_OPS(Float2<float>, float, splat2, LIBERAFX_LSL_LANES2)
LIBERAFX_LSL_VECTOR_OPS(Float3<float>, float, splat3, LIBERAFX_LSL_LANES3)
LIBERAFX_LSL_VECTOR_OPS(Float4<float>, float, splat4, LIBERAFX_LSL_LANES4)
LIBERAFX_LSL_VECTOR_OPS(Float2<double>, double, splat2, LIBERAFX_LSL_LANES2)
LIBERAFX_LSL_VECTOR_OPS(Float3<double>, double, splat3, LIBERAFX_LSL_LANES3)
LIBERAFX_LSL_VECTOR_OPS(Float4<double>, double, splat4, LIBERAFX_LSL_LANES4)
#undef LIBERAFX_LSL_VECTOR_OPS
#undef LIBERAFX_LSL_LANES2
#undef LIBERAFX_LSL_LANES3
#undef LIBERAFX_LSL_LANES4

inline float3 operator-(const float3& a) { return {-a.x, -a.y, -a.z}; }
template <typename Real> inline Float3<Real> operator-(const Float3<Real>& a) { return {-a.x, -a.y, -a.z}; }

// Bit casts.
inline float asfloat(uint v) { float f; std::memcpy(&f, &v, sizeof f); return f; }
inline uint asuint(float v) { uint u; std::memcpy(&u, &v, sizeof u); return u; }
inline uint asuint(int v) { return static_cast<uint>(v); }
inline uint asuint(uint v) { return v; }
inline int asint(uint v) { return static_cast<int>(v); }
inline float4 asfloat(const uint4& v) { return {asfloat(v.x), asfloat(v.y), asfloat(v.z), asfloat(v.w)}; }
inline uint4 asuint(const float4& v) { return {asuint(v.x), asuint(v.y), asuint(v.z), asuint(v.w)}; }

// Scalar functions (the shader language's names), then their lane-wise forms.
// Non-template float2/float3/float4 overloads stay so Float2Ref/Float3Ref swizzles convert implicitly.
inline float abs(float v) { return std::fabs(v); }
inline int abs(int v) { return v < 0 ? -v : v; }
inline float floor(float v) { return std::floor(v); }
inline float ceil(float v) { return std::ceil(v); }
inline float trunc(float v) { return std::trunc(v); }
inline float sqrt(float v) { return std::sqrt(v); }
inline float rsqrt(float v) { return 1.0f / std::sqrt(v); }
inline float fmod(float a, float b) { return std::fmod(a, b); }
inline float min(float a, float b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline int min(int a, int b) { return a < b ? a : b; }
inline int max(int a, int b) { return a > b ? a : b; }
inline uint min(uint a, uint b) { return a < b ? a : b; }
inline uint max(uint a, uint b) { return a > b ? a : b; }
inline float clamp(float v, float lo, float hi) { return min(max(v, lo), hi); }
inline int clamp(int v, int lo, int hi) { return min(max(v, lo), hi); }
inline float3 abs(const float3& v) { return {abs(v.x), abs(v.y), abs(v.z)}; }
template <typename Real> inline Float3<Real> abs(const Float3<Real>& v) { return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)}; }
inline float3 floor(const float3& v) { return {floor(v.x), floor(v.y), floor(v.z)}; }
template <typename Real> inline Float3<Real> floor(const Float3<Real>& v) { return {std::floor(v.x), std::floor(v.y), std::floor(v.z)}; }
template <typename Real> inline Float3<Real> min(const Float3<Real>& a, const Float3<Real>& b) { return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z}; }
template <typename Real> inline Float3<Real> max(const Float3<Real>& a, const Float3<Real>& b) { return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z}; }
inline float4 min(const float4& a, const float4& b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z), min(a.w, b.w)}; }
inline float4 max(const float4& a, const float4& b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z), max(a.w, b.w)}; }
template <typename Real> inline Float4<Real> min(const Float4<Real>& a, const Float4<Real>& b) { return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z, a.w < b.w ? a.w : b.w}; }
template <typename Real> inline Float4<Real> max(const Float4<Real>& a, const Float4<Real>& b) { return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z, a.w > b.w ? a.w : b.w}; }
inline float dot(const float2& a, const float2& b) { return a.x * b.x + a.y * b.y; }
inline float dot(const float3& a, const float3& b) { return (a.x * b.x + a.y * b.y) + a.z * b.z; }
inline float dot(const float4& a, const float4& b) { return ((a.x * b.x + a.y * b.y) + a.z * b.z) + a.w * b.w; }
template <typename Real> inline Real dot(const Float2<Real>& a, const Float2<Real>& b) { return a.x * b.x + a.y * b.y; }
template <typename Real> inline Real dot(const Float3<Real>& a, const Float3<Real>& b) { return (a.x * b.x + a.y * b.y) + a.z * b.z; }
template <typename Real> inline Real dot(const Float4<Real>& a, const Float4<Real>& b) { return ((a.x * b.x + a.y * b.y) + a.z * b.z) + a.w * b.w; }
inline float length(const float2& v) { return std::sqrt(dot(v, v)); }
inline float length(const float3& v) { return std::sqrt(dot(v, v)); }
inline float length(const float4& v) { return std::sqrt(dot(v, v)); }
template <typename Real> inline Real length(const Float2<Real>& v) { return std::sqrt(dot(v, v)); }
template <typename Real> inline Real length(const Float3<Real>& v) { return std::sqrt(dot(v, v)); }
template <typename Real> inline Real length(const Float4<Real>& v) { return std::sqrt(dot(v, v)); }
inline float3 cross(const float3& a, const float3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
template <typename Real> inline Float3<Real> cross(const Float3<Real>& a, const Float3<Real>& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
// #301: what the ribbon strip geometry (GpuTopology/GpuTopologyStrip.lsl) uses besides the above.
inline float round(float v) { return std::nearbyint(v); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float3 lerp(const float3& a, const float3& b, float t) { return a + (b - a) * t; }
inline float4 lerp(const float4& a, const float4& b, float t) { return a + (b - a) * t; }
template <typename Real> inline Float3<Real> lerp(const Float3<Real>& a, const Float3<Real>& b, Real t) { return a + (b - a) * t; }
template <typename Real> inline Float4<Real> lerp(const Float4<Real>& a, const Float4<Real>& b, Real t) { return a + (b - a) * t; }
inline bool isfinite(float v) { return std::isfinite(v); }
// #357: what the noises (Procedural/PixelNoise.lsl) use besides the above.
inline float saturate(float v) { return clamp(v, 0.0f, 1.0f); }
inline float2 floor(const float2& v) { return {floor(v.x), floor(v.y)}; }
template <typename Real> inline Float2<Real> floor(const Float2<Real>& v) { return {std::floor(v.x), std::floor(v.y)}; }
// #356: what the pixel interpreter (Procedural/PixelInterpreter.lsl) uses besides the above.
inline float2 max(const float2& a, const float2& b) { return {max(a.x, b.x), max(a.y, b.y)}; }
inline float2 clamp(const float2& v, const float2& lo, const float2& hi) { return {clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y)}; }
inline float4 clamp(const float4& v, const float4& lo, const float4& hi) { return min(max(v, lo), hi); }
inline float4 saturate(const float4& v) { return {saturate(v.x), saturate(v.y), saturate(v.z), saturate(v.w)}; }
inline float4 abs(const float4& v) { return {abs(v.x), abs(v.y), abs(v.z), abs(v.w)}; }
inline float4 floor(const float4& v) { return {floor(v.x), floor(v.y), floor(v.z), floor(v.w)}; }
inline float4 ceil(const float4& v) { return {ceil(v.x), ceil(v.y), ceil(v.z), ceil(v.w)}; }
template <typename Real> inline Float2<Real> max(const Float2<Real>& a, const Float2<Real>& b) { return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y}; }
template <typename Real> inline Float2<Real> clamp(const Float2<Real>& v, const Float2<Real>& lo, const Float2<Real>& hi) { return {v.x < lo.x ? lo.x : (v.x > hi.x ? hi.x : v.x), v.y < lo.y ? lo.y : (v.y > hi.y ? hi.y : v.y)}; }
template <typename Real> inline Float3<Real> clamp(const Float3<Real>& v, const Float3<Real>& lo, const Float3<Real>& hi) { return min(max(v, lo), hi); }
template <typename Real> inline Float4<Real> clamp(const Float4<Real>& v, const Float4<Real>& lo, const Float4<Real>& hi) { return min(max(v, lo), hi); }
template <typename Real> inline Float4<Real> saturate(const Float4<Real>& v) { return clamp(v, Float4<Real>{0, 0, 0, 0}, Float4<Real>{1, 1, 1, 1}); }
template <typename Real> inline Float4<Real> abs(const Float4<Real>& v) { return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z), std::fabs(v.w)}; }
template <typename Real> inline Float4<Real> floor(const Float4<Real>& v) { return {std::floor(v.x), std::floor(v.y), std::floor(v.z), std::floor(v.w)}; }
template <typename Real> inline Float4<Real> ceil(const Float4<Real>& v) { return {std::ceil(v.x), std::ceil(v.y), std::ceil(v.z), std::ceil(v.w)}; }
inline float3 normalize(const float3& v) { return v / length(v); }
template <typename Real> inline Float3<Real> normalize(const Float3<Real>& v) { return v / length(v); }
inline float smoothstep(float lo, float hi, float v)
{
    const auto t = saturate((v - lo) / (hi - lo));
    return t * t * (3.0f - 2.0f * t);
}
} // namespace liberafx::gpu_reference
