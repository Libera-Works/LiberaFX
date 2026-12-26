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

struct float3;
struct float2Ref;
struct int2;
struct int3;
struct uint3;

struct float2
{
    float x = 0, y = 0;
    float2() = default;
    float2(float a, float b) : x(a), y(b) {}
    explicit float2(const int2& v);
};

struct float3
{
    float x = 0, y = 0, z = 0;
    float3() = default;
    float3(float a, float b, float c) : x(a), y(b), z(c) {}
    float3(float a, const float2& v) : x(a), y(v.x), z(v.y) {}
    explicit float3(const int3& v);
    inline float2Ref yz();
};

// Swizzles of two and three lanes that can be read and written (.xy = ..., .yzw += ...).
struct float2Ref
{
    float& a;
    float& b;
    operator float2() const { return {a, b}; }
    float2Ref& operator=(const float2& v)
    {
        a = v.x;
        b = v.y;
        return *this;
    }
    float2Ref& operator=(const float2Ref& v) { return *this = static_cast<float2>(v); }
};

inline float2Ref float3::yz() { return {y, z}; }

struct float3Ref
{
    float& a;
    float& b;
    float& c;
    operator float3() const { return {a, b, c}; }
    float3Ref& operator=(const float3& v)
    {
        a = v.x;
        b = v.y;
        c = v.z;
        return *this;
    }
    float3Ref& operator=(const float3Ref& v) { return *this = static_cast<float3>(v); }
    float3Ref& operator+=(const float3& v)
    {
        a += v.x;
        b += v.y;
        c += v.z;
        return *this;
    }
};

struct float4
{
    float x = 0, y = 0, z = 0, w = 0;
    float4() = default;
    float4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    float4(float a, const float3& v) : x(a), y(v.x), z(v.y), w(v.z) {}
    float4(const float3& v, float d) : x(v.x), y(v.y), z(v.z), w(d) {}
    float4(const float2& v, float c, float d) : x(v.x), y(v.y), z(c), w(d) {}
    float2 xy() const { return {x, y}; }
    float2Ref xy() { return {x, y}; }
    float2Ref yz() { return {y, z}; }
    float2Ref zw() { return {z, w}; }
    float3Ref xyz() { return {x, y, z}; }
    float3Ref yzw() { return {y, z, w}; }
    float4 xxxx() const { return {x, x, x, x}; }
    float& operator[](uint index) { return index == 0u ? x : index == 1u ? y : index == 2u ? z : w; }
};

struct int2
{
    int x = 0, y = 0;
    int2() = default;
    int2(int a, int b) : x(a), y(b) {}
    explicit int2(const float2& v) : x(static_cast<int>(v.x)), y(static_cast<int>(v.y)) {}
};
inline float2::float2(const int2& v) : x(static_cast<float>(v.x)), y(static_cast<float>(v.y)) {}
inline int2 operator+(const int2& a, const int2& b) { return {a.x + b.x, a.y + b.y}; }

struct int3
{
    int x = 0, y = 0, z = 0;
    int3() = default;
    int3(int a, int b, int c) : x(a), y(b), z(c) {}
    explicit int3(const float3& v) : x(static_cast<int>(v.x)), y(static_cast<int>(v.y)), z(static_cast<int>(v.z)) {}
    explicit int3(const uint3& v);
};
inline float3::float3(const int3& v) : x(static_cast<float>(v.x)), y(static_cast<float>(v.y)), z(static_cast<float>(v.z)) {}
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
#define LIBERAFX_LSL_VECTOR_OPS(T, LANES)                                                                              \
    inline T operator+(const T& a, const T& b) { T r; LANES(r, a, b, +); return r; }                                   \
    inline T operator-(const T& a, const T& b) { T r; LANES(r, a, b, -); return r; }                                   \
    inline T operator*(const T& a, const T& b) { T r; LANES(r, a, b, *); return r; }                                   \
    inline T operator/(const T& a, const T& b) { T r; LANES(r, a, b, /); return r; }                                   \
    inline T operator+(const T& a, float s) { return a + splat##T(s); }                                                \
    inline T operator-(const T& a, float s) { return a - splat##T(s); }                                                \
    inline T operator*(const T& a, float s) { return a * splat##T(s); }                                                \
    inline T operator/(const T& a, float s) { return a / splat##T(s); }                                                \
    inline T operator+(float s, const T& a) { return splat##T(s) + a; }                                                \
    inline T operator-(float s, const T& a) { return splat##T(s) - a; }                                                \
    inline T operator*(float s, const T& a) { return splat##T(s) * a; }                                                \
    inline T& operator+=(T& a, const T& b) { return a = a + b; }                                                      \
    inline T& operator-=(T& a, const T& b) { return a = a - b; }                                                      \
    inline T& operator*=(T& a, const T& b) { return a = a * b; }

#define LIBERAFX_LSL_LANES2(r, a, b, op) r.x = a.x op b.x; r.y = a.y op b.y
#define LIBERAFX_LSL_LANES3(r, a, b, op) r.x = a.x op b.x; r.y = a.y op b.y; r.z = a.z op b.z
#define LIBERAFX_LSL_LANES4(r, a, b, op) r.x = a.x op b.x; r.y = a.y op b.y; r.z = a.z op b.z; r.w = a.w op b.w

inline float2 splatfloat2(float s) { return {s, s}; }
inline float3 splatfloat3(float s) { return {s, s, s}; }
inline float4 splatfloat4(float s) { return {s, s, s, s}; }
LIBERAFX_LSL_VECTOR_OPS(float2, LIBERAFX_LSL_LANES2)
LIBERAFX_LSL_VECTOR_OPS(float3, LIBERAFX_LSL_LANES3)
LIBERAFX_LSL_VECTOR_OPS(float4, LIBERAFX_LSL_LANES4)
#undef LIBERAFX_LSL_VECTOR_OPS
#undef LIBERAFX_LSL_LANES2
#undef LIBERAFX_LSL_LANES3
#undef LIBERAFX_LSL_LANES4

inline float3 operator-(const float3& a) { return {-a.x, -a.y, -a.z}; }

// Bit casts.
inline float asfloat(uint v) { float f; std::memcpy(&f, &v, sizeof f); return f; }
inline uint asuint(float v) { uint u; std::memcpy(&u, &v, sizeof u); return u; }
inline uint asuint(int v) { return static_cast<uint>(v); }
inline uint asuint(uint v) { return v; }
inline int asint(uint v) { return static_cast<int>(v); }
inline float4 asfloat(const uint4& v) { return {asfloat(v.x), asfloat(v.y), asfloat(v.z), asfloat(v.w)}; }
inline uint4 asuint(const float4& v) { return {asuint(v.x), asuint(v.y), asuint(v.z), asuint(v.w)}; }

// Scalar functions (the shader language's names), then their lane-wise forms.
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
inline float3 floor(const float3& v) { return {floor(v.x), floor(v.y), floor(v.z)}; }
inline float4 min(const float4& a, const float4& b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z), min(a.w, b.w)}; }
inline float4 max(const float4& a, const float4& b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z), max(a.w, b.w)}; }
inline float dot(const float2& a, const float2& b) { return a.x * b.x + a.y * b.y; }
inline float dot(const float3& a, const float3& b) { return (a.x * b.x + a.y * b.y) + a.z * b.z; }
inline float dot(const float4& a, const float4& b) { return ((a.x * b.x + a.y * b.y) + a.z * b.z) + a.w * b.w; }
inline float length(const float2& v) { return std::sqrt(dot(v, v)); }
inline float length(const float3& v) { return std::sqrt(dot(v, v)); }
inline float length(const float4& v) { return std::sqrt(dot(v, v)); }
inline float3 cross(const float3& a, const float3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
// #301: what the ribbon strip geometry (GpuTopology/GpuTopologyStrip.lsl) uses besides the above.
inline float round(float v) { return std::nearbyint(v); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float3 lerp(const float3& a, const float3& b, float t) { return a + (b - a) * t; }
inline float4 lerp(const float4& a, const float4& b, float t) { return a + (b - a) * t; }
inline bool isfinite(float v) { return std::isfinite(v); }
// #357: what the noises (Procedural/PixelNoise.lsl) use besides the above.
inline float saturate(float v) { return clamp(v, 0.0f, 1.0f); }
inline float2 floor(const float2& v) { return {floor(v.x), floor(v.y)}; }
// #356: what the pixel interpreter (Procedural/PixelInterpreter.lsl) uses besides the above.
inline float2 max(const float2& a, const float2& b) { return {max(a.x, b.x), max(a.y, b.y)}; }
inline float2 clamp(const float2& v, const float2& lo, const float2& hi) { return {clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y)}; }
inline float4 clamp(const float4& v, const float4& lo, const float4& hi) { return min(max(v, lo), hi); }
inline float4 saturate(const float4& v) { return {saturate(v.x), saturate(v.y), saturate(v.z), saturate(v.w)}; }
inline float4 abs(const float4& v) { return {abs(v.x), abs(v.y), abs(v.z), abs(v.w)}; }
inline float4 floor(const float4& v) { return {floor(v.x), floor(v.y), floor(v.z), floor(v.w)}; }
inline float4 ceil(const float4& v) { return {ceil(v.x), ceil(v.y), ceil(v.z), ceil(v.w)}; }
inline float3 normalize(const float3& v) { return v / length(v); }
inline float smoothstep(float lo, float hi, float v)
{
    const auto t = saturate((v - lo) / (hi - lo));
    return t * t * (3.0f - 2.0f * t);
}
} // namespace liberafx::gpu_reference
