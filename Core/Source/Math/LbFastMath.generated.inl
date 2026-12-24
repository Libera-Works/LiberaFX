// Generated from Core/Shared/Shaders/GpuShared/LiberaMath.lsl by Core/Source/Math/FastMathCpp.cmake. DO NOT EDIT.
#if defined(_MSC_VER)
#define LIBERA_INLINE __forceinline
#else
#define LIBERA_INLINE __attribute__((always_inline)) inline
#endif
// #144 deterministic shader math (docs/design/vm-typed-values.md, "GPU math" and "Fast math"). Every LIBERA FX shader
// calls these instead of the hardware sin/cos/tan/exp/log/pow/atan2, so the result no longer depends on the GPU vendor's
// transcendental approximations: only on IEEE float + - * / and floor, in the fixed order written here.
// LiberaMathF*: the Fast functions behind the FSin family of nodes. Core runs this text too (#395): LbFastMath.cpp calls the C++
// that Core/Source/Math/FastMathCpp.cmake makes of it, so the CPU and an IEEE device have the same bits. After a change run
// cmake -P Core/Source/Math/FastMathCpp.cmake and the same with Core/Source/Procedural/PixelShaderCpp.cmake.
// LiberaMath* (no F): the accurate functions, float-only twins of Core's LbDeterministicMath.cpp (which evaluates in
// double): higher-degree polynomials and a three-part reduction, within the tolerance the design doc states.
// GPUs may flush subnormals and divide with a small error; the measured tolerance covers that.
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaMathFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }
bool LiberaMathNegative(float x) { return (asuint(x) & 0x80000000u) != 0u; }
float LiberaMathNaN() { return asfloat(0x7fc00000u); }
float LiberaMathInfinity() { return asfloat(0x7f800000u); }

// floor of a number that fits an int. A CPU has no fast floor everywhere, but the way to an int and back is.
int LiberaMathFloorInt(float x)
{
    int whole = int(x);
    return whole - (float(whole) > x ? 1 : 0);
}

// 2^n for n in [-252, 254] as two exact power-of-two factors.
float LiberaMathScale(float value, int n)
{
    int first = n / 2;
    int rest = n - first;
    return (value * asfloat(uint(first + 127) << 23u)) * asfloat(uint(rest + 127) << 23u);
}

// Angles beyond 65536 rad: y -= m 2 pi, m = floor(y / 2 pi) cut to its top 8 significant bits (toward zero), 2 pi in
// two 16-bit parts. Every product m * part is exact, so a compiler that fuses the multiply-subtract (mad/FMA) gets the
// same bits on every GPU and the CPU. Each pass shrinks |y| by 2^7 or more; a usual angle needs none. The loop hint saves FXC a lot.
LIBERA_INLINE float LiberaMathWrapTwoPi(float x)
{
    float y = x;
    LIBERA_LOOP for (int round = 0; abs(y) > 65536.0f && round < 24; round++)
    {
        float m = asfloat(asuint(floor(y * 0.159154943f)) & 0xffff0000u);
        y = (y - m * 6.283203125f) - m * -1.7817598e-05f;
    }
    return y;
}

// ---- Fast (FSin family) -----------------------------------------------------------------------------------------

// One reduction by pi: x = n pi + r, |r| <= pi/2. Returns r and the sign (-1)^n (a multiply by it is exact).
LIBERA_INLINE float2 LiberaMathFReduce(float x)
{
    float y = LiberaMathWrapTwoPi(x);
    int k = LiberaMathFloorInt(y * 0.318309886f + 0.5f);
    float n = float(k);
    float r = (y - n * 3.140625f) - n * 9.67653589793e-4f;
    return float2(r, float(1 - ((k & 1) << 1)));
}
// Minimax over |r| <= pi/2: sine odd degree 7, cosine even degree 8.
float LiberaMathFKernelSin(float r)
{
    float z = r * r;
    return r * (1.0f + z * (-1.666567820e-01f + z * (8.312325728e-03f + z * -1.849089354e-04f)));
}
float LiberaMathFKernelCos(float r)
{
    float z = r * r;
    return (1.0f - 0.5f * z) + (z * z) * (4.166543642e-02f + z * (-1.386518512e-03f + z * 2.337801498e-05f));
}
float LiberaMathFSin(float x)
{
    if (!(x - x == 0.0f)) return LiberaMathNaN();
    float2 reduced = LiberaMathFReduce(x);
    return LiberaMathFKernelSin(reduced.x) * reduced.y;
}
float LiberaMathFCos(float x)
{
    if (!(x - x == 0.0f)) return LiberaMathNaN();
    float2 reduced = LiberaMathFReduce(x);
    return LiberaMathFKernelCos(reduced.x) * reduced.y;
}
float LiberaMathFTan(float x)
{
    if (!(x - x == 0.0f)) return LiberaMathNaN();
    float2 reduced = LiberaMathFReduce(x);
    return LiberaMathFKernelSin(reduced.x) / LiberaMathFKernelCos(reduced.x);
}
float LiberaMathFExpKernel(float x)
{
    int k = LiberaMathFloorInt(x * 1.44269504f + 0.5f);
    float n = float(k);
    float r = (x - n * 0.693359375f) - n * -2.12194440e-4f;
    float p = (1.0f + r) + (r * r) * (4.999920177e-01f + r * (1.666713329e-01f + r * (4.189449810e-02f + r * 8.312040658e-03f)));
    return LiberaMathScale(p, k);
}
float LiberaMathFExp(float x)
{
    if (x != x) return LiberaMathNaN();
    if (x > 88.7228394f) return LiberaMathInfinity();
    if (x < -103.972084f) return 0.0f;
    return LiberaMathFExpKernel(x);
}
// Exponent (integer, as float) and mantissa in [sqrt(0.5f), sqrt(2)) of a finite x > 0.
float2 LiberaMathSplit(float x)
{
    float value = x;
    int bias = 0;
    if (value < 1.17549435e-38f)
    {
        value = value * 8388608.0f;
        bias = -23;
    }
    uint word = asuint(value);
    int exponent = int(word >> 23u) - 127 + bias;
    float mantissa = asfloat((word & 0x007fffffu) | 0x3f800000u);
    if (mantissa > 1.41421356f)
    {
        mantissa = mantissa * 0.5f;
        exponent = exponent + 1;
    }
    return float2(float(exponent), mantissa);
}
float LiberaMathFLogKernel(float x)
{
    float2 split = LiberaMathSplit(x);
    float f = split.y - 1.0f;
    float s = f / (2.0f + f);
    float z = s * s;
    float twoS = 2.0f * s;
    float fraction = twoS + (twoS * z) * (3.333339152e-01f + z * (1.998831355e-01f + z * 1.494919857e-01f));
    return split.x * 0.693359375f + (split.x * -2.12194440e-4f + fraction);
}
float LiberaMathFLog(float x)
{
    if (x != x || x < 0.0f) return LiberaMathNaN();
    if (x == 0.0f) return -LiberaMathInfinity();
    if (!LiberaMathFinite(x)) return x;
    return LiberaMathFLogKernel(x);
}
float LiberaMathFAtanUnit(float t)
{
    float u = t;
    float base = 0.0f;
    if (u > 0.267949194f)
    {
        u = (u * 1.73205081f - 1.0f) / (u + 1.73205081f);
        base = 0.523598776f;
    }
    float z = u * u;
    return base + (u + (u * z) * (-3.330297064e-01f + z * 1.863118385e-01f));
}

// ---- Accurate ----------------------------------------------------------------------------------------------------

// pi/2 in three parts (Cody-Waite): n * part is exact for |n| < 2^16 (part 1 and 2 have 8 and 12 significant bits).
float2 LiberaMathReduce(float x)
{
    float y = x;
    y = LiberaMathWrapTwoPi(y);
    float n = floor(y * 0.636619772f + 0.5f);
    float r = ((y - n * 1.5703125f) - n * 4.83751296997e-4f) - n * 7.54978995489e-8f;
    float q = n - 4.0f * floor(n * 0.25f);
    return float2(r, q);
}
float LiberaMathKernelSin(float r)
{
    float z = r * r;
    return r + (r * z) * (-1.666665454e-01f + z * (8.332156058e-03f + z * -1.951463236e-04f));
}
float LiberaMathKernelCos(float r)
{
    float z = r * r;
    return (1.0f - 0.5f * z) + (z * z) * (4.166664555e-02f + z * (-1.388730984e-03f + z * 2.443241027e-05f));
}
float LiberaMathSin(float x)
{
    if (!LiberaMathFinite(x)) return LiberaMathNaN();
    if (x == 0.0f) return x;
    float2 reduced = LiberaMathReduce(x);
    uint q = uint(reduced.y);
    if (q == 0u) return LiberaMathKernelSin(reduced.x);
    if (q == 1u) return LiberaMathKernelCos(reduced.x);
    if (q == 2u) return -LiberaMathKernelSin(reduced.x);
    return -LiberaMathKernelCos(reduced.x);
}
float LiberaMathCos(float x)
{
    if (!LiberaMathFinite(x)) return LiberaMathNaN();
    float2 reduced = LiberaMathReduce(x);
    uint q = uint(reduced.y);
    if (q == 0u) return LiberaMathKernelCos(reduced.x);
    if (q == 1u) return -LiberaMathKernelSin(reduced.x);
    if (q == 2u) return -LiberaMathKernelCos(reduced.x);
    return LiberaMathKernelSin(reduced.x);
}
float LiberaMathTan(float x)
{
    if (!LiberaMathFinite(x)) return LiberaMathNaN();
    if (x == 0.0f) return x;
    float2 reduced = LiberaMathReduce(x);
    float s = LiberaMathKernelSin(reduced.x);
    float c = LiberaMathKernelCos(reduced.x);
    return (uint(reduced.y) & 1u) != 0u ? -c / s : s / c;
}
float2 LiberaMathSin2(float2 x) { return float2(LiberaMathSin(x.x), LiberaMathSin(x.y)); }
float2 LiberaMathCos2(float2 x) { return float2(LiberaMathCos(x.x), LiberaMathCos(x.y)); }
float3 LiberaMathSin3(float3 x) { return float3(LiberaMathSin(x.x), LiberaMathSin(x.y), LiberaMathSin(x.z)); }
float3 LiberaMathCos3(float3 x) { return float3(LiberaMathCos(x.x), LiberaMathCos(x.y), LiberaMathCos(x.z)); }
float LiberaMathExpKernel(float x)
{
    float n = floor(x * 1.44269504f + 0.5f);
    float r = (x - n * 0.693359375f) - n * -2.12194440e-4f;
    float p = (1.0f + r) + (r * r) * (4.999999305e-01f + r * (1.666651479e-01f + r * (4.166845693e-02f +
        r * (8.369419230e-03f + r * 1.381313600e-03f))));
    return LiberaMathScale(p, int(n));
}
float LiberaMathExp(float x)
{
    if (x != x) return LiberaMathNaN();
    if (x > 88.7228394f) return LiberaMathInfinity();
    if (x < -103.972084f) return 0.0f;
    return LiberaMathExpKernel(x);
}
float LiberaMathExp2(float x) { return LiberaMathExp(x * 0.693147181f); }
// y * log(x) for a finite x > 0, with the exponent term kept apart so large y keep their accuracy.
float LiberaMathLogPrecise(float x, float y)
{
    float2 split = LiberaMathSplit(x);
    float f = split.y - 1.0f;
    float s = f / (2.0f + f);
    float z = s * s;
    float twoS = 2.0f * s;
    float fraction = twoS + (twoS * z) * (3.333339152e-01f + z * (1.998831355e-01f + z * 1.494919857e-01f));
    return (y * split.x) * 0.693359375f + y * (split.x * -2.12194440e-4f + fraction);
}
float LiberaMathLog(float x)
{
    if (x != x || x < 0.0f) return LiberaMathNaN();
    if (x == 0.0f) return -LiberaMathInfinity();
    if (!LiberaMathFinite(x)) return x;
    return LiberaMathLogPrecise(x, 1.0f);
}
float LiberaMathLog2(float x) { return LiberaMathLog(x) * 1.44269504f; }
float LiberaMathAtanUnit(float t)
{
    float u = t;
    float base = 0.0f;
    if (u > 0.267949194f)
    {
        u = (u * 1.73205081f - 1.0f) / (u + 1.73205081f);
        base = 0.523598776f;
    }
    float z = u * u;
    return base + (u + (u * z) * (-3.333262388e-01f + z * (1.994038206e-01f + z * -1.284247724e-01f)));
}

// ---- Shared by both ------------------------------------------------------------------------------------------

float LiberaMathPowWith(float x, float y, bool fast)
{
    if (y == 0.0f || x == 1.0f) return 1.0f;
    if (x != x || y != y) return LiberaMathNaN();
    bool integral = floor(y) == y;
    bool odd = integral && floor(y * 0.5f) * 2.0f != y;
    float magnitude = x;
    float signValue = 1.0f;
    if (x < 0.0f || (x == 0.0f && LiberaMathNegative(x)))
    {
        if (!integral && x != 0.0f) return LiberaMathNaN();
        magnitude = -x;
        if (odd) signValue = -1.0f;
    }
    if (!LiberaMathFinite(y))
    {
        if (magnitude == 1.0f) return 1.0f;
        return (magnitude < 1.0f) == (y > 0.0f) ? 0.0f : LiberaMathInfinity();
    }
    if (magnitude == 0.0f) return y > 0.0f ? signValue * 0.0f : signValue * LiberaMathInfinity();
    if (!LiberaMathFinite(magnitude)) return y > 0.0f ? signValue * LiberaMathInfinity() : signValue * 0.0f;
    float exponent = fast ? y * LiberaMathFLogKernel(magnitude) : LiberaMathLogPrecise(magnitude, y);
    if (exponent > 88.7228394f) return signValue * LiberaMathInfinity();
    if (exponent < -103.972084f) return signValue * 0.0f;
    return signValue * (fast ? LiberaMathFExpKernel(exponent) : LiberaMathExpKernel(exponent));
}
float LiberaMathFPow(float x, float y) { return LiberaMathPowWith(x, y, true); }
float LiberaMathAtan2With(float y, float x, bool fast)
{
    if (x != x || y != y) return LiberaMathNaN();
    bool yNegative = LiberaMathNegative(y);
    bool xNegative = LiberaMathNegative(x);
    float ay = abs(y);
    float ax = abs(x);
    float angle = 0.0f;
    if (ay == 0.0f) angle = xNegative ? 3.14159265f : 0.0f;
    else if (!LiberaMathFinite(ax) && !LiberaMathFinite(ay)) angle = xNegative ? 2.35619449f : 0.785398163f;
    else if (!LiberaMathFinite(ax)) angle = xNegative ? 3.14159265f : 0.0f;
    else if (!LiberaMathFinite(ay) || ax == 0.0f) angle = 1.57079633f;
    else
    {
        float t = ay > ax ? ax / ay : ay / ax;
        float a = fast ? LiberaMathFAtanUnit(t) : LiberaMathAtanUnit(t);
        angle = ay > ax ? 1.57079633f - a : a;
        if (xNegative) angle = 3.14159265f - angle;
    }
    return yNegative ? -angle : angle;
}
float LiberaMathFAtan2(float y, float x) { return LiberaMathAtan2With(y, x, true); }
float LiberaMathPow(float x, float y) { return LiberaMathPowWith(x, y, false); }
float LiberaMathAtan2(float y, float x) { return LiberaMathAtan2With(y, x, false); }
float LiberaMathAtan(float x) { return LiberaMathAtan2(x, 1.0f); }
float LiberaMathAsin(float x) { return x < -1.0f || x > 1.0f ? LiberaMathNaN() : LiberaMathAtan2(x, sqrt((1.0f - x) * (1.0f + x))); }
float LiberaMathAcos(float x) { return x < -1.0f || x > 1.0f ? LiberaMathNaN() : LiberaMathAtan2(sqrt((1.0f - x) * (1.0f + x)), x); }
float3 LiberaMathPow3(float3 x, float3 y) { return float3(LiberaMathPow(x.x, y.x), LiberaMathPow(x.y, y.y), LiberaMathPow(x.z, y.z)); }
float4 LiberaMathPow4(float4 x, float4 y)
{
    return float4(LiberaMathPow(x.x, y.x), LiberaMathPow(x.y, y.y), LiberaMathPow(x.z, y.z), LiberaMathPow(x.w, y.w));
}
float4 LiberaMathSin4(float4 x) { return float4(LiberaMathSin(x.x), LiberaMathSin(x.y), LiberaMathSin(x.z), LiberaMathSin(x.w)); }
float4 LiberaMathCos4(float4 x) { return float4(LiberaMathCos(x.x), LiberaMathCos(x.y), LiberaMathCos(x.z), LiberaMathCos(x.w)); }

#undef LIBERA_INLINE
