// #144 deterministic shader math (docs/design/vm-typed-values.md, "GPU math" and "Fast math"). Every LIBERA FX shader
// calls these instead of the hardware sin/cos/tan/exp/log/pow/atan2, so the result no longer depends on the GPU vendor's
// transcendental approximations: only on IEEE float + - * / and floor, in the fixed order written here.
// LiberaMathF*: the Fast functions behind the FSin family of nodes, constant for constant the algorithm of Core's
// Runtime/Core/LbFastMath.cpp and the C# twin Gpu/LiberaGpu.Core/GpuFastMath.cs.
// LiberaMath* (no F): the accurate functions, float-only twins of Core's LbDeterministicMath.cpp (which evaluates in
// double): higher-degree polynomials and a three-part reduction, within the tolerance the design doc states.
// GPUs may flush subnormals and divide with a small error; the measured tolerance covers that.
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaMathFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }
bool LiberaMathNegative(float x) { return (asuint(x) & 0x80000000u) != 0u; }
float LiberaMathNaN() { return asfloat(0x7fc00000u); }
float LiberaMathInfinity() { return asfloat(0x7f800000u); }

// 2^n for n in [-252, 254] as two exact power-of-two factors.
float LiberaMathScale(float value, int n)
{
    int first = n / 2;
    int rest = n - first;
    return (value * asfloat(uint(first + 127) << 23u)) * asfloat(uint(rest + 127) << 23u);
}

// ---- Fast (FSin family) -----------------------------------------------------------------------------------------

float2 LiberaMathFReduce(float x)
{
    float y = x;
    // Large angles: wrap by 2 pi in float, a few times (each pass shrinks |y| by 2^-23 or more), so the result stays a
    // bounded, deterministic sine; only less accurate.
    for (int round = 0; round < 6; round++)
    {
        if (y > 65536.0 || y < -65536.0) y = y - 6.28318531 * floor(y * 0.159154943);
    }
    float n = floor(y * 0.636619772 + 0.5);
    float r = (y - n * 1.5703125) - n * 4.83826794897e-4;
    float q = n - 4.0 * floor(n * 0.25);
    return float2(r, q);
}
float LiberaMathFKernelSin(float r)
{
    float z = r * r;
    return r + (r * z) * (-1.666337740e-01 + z * 8.162947385e-03);
}
float LiberaMathFKernelCos(float r)
{
    float z = r * r;
    return (1.0 - 0.5 * z) + (z * z) * (4.166104861e-02 + z * -1.364823070e-03);
}
float LiberaMathFSin(float x)
{
    if (!LiberaMathFinite(x)) return LiberaMathNaN();
    if (x == 0.0) return x;
    float2 reduced = LiberaMathFReduce(x);
    uint q = uint(reduced.y);
    if (q == 0u) return LiberaMathFKernelSin(reduced.x);
    if (q == 1u) return LiberaMathFKernelCos(reduced.x);
    if (q == 2u) return -LiberaMathFKernelSin(reduced.x);
    return -LiberaMathFKernelCos(reduced.x);
}
float LiberaMathFCos(float x)
{
    if (!LiberaMathFinite(x)) return LiberaMathNaN();
    float2 reduced = LiberaMathFReduce(x);
    uint q = uint(reduced.y);
    if (q == 0u) return LiberaMathFKernelCos(reduced.x);
    if (q == 1u) return -LiberaMathFKernelSin(reduced.x);
    if (q == 2u) return -LiberaMathFKernelCos(reduced.x);
    return LiberaMathFKernelSin(reduced.x);
}
float LiberaMathFTan(float x)
{
    if (!LiberaMathFinite(x)) return LiberaMathNaN();
    if (x == 0.0) return x;
    float2 reduced = LiberaMathFReduce(x);
    float s = LiberaMathFKernelSin(reduced.x);
    float c = LiberaMathFKernelCos(reduced.x);
    return (uint(reduced.y) & 1u) != 0u ? -c / s : s / c;
}
float LiberaMathFExpKernel(float x)
{
    float n = floor(x * 1.44269504 + 0.5);
    float r = (x - n * 0.693359375) - n * -2.12194440e-4;
    float p = (1.0 + r) + (r * r) * (4.999920177e-01 + r * (1.666713329e-01 + r * (4.189449810e-02 + r * 8.312040658e-03)));
    return LiberaMathScale(p, int(n));
}
float LiberaMathFExp(float x)
{
    if (x != x) return LiberaMathNaN();
    if (x > 88.7228394) return LiberaMathInfinity();
    if (x < -103.972084) return 0.0;
    return LiberaMathFExpKernel(x);
}
// Exponent (integer, as float) and mantissa in [sqrt(0.5), sqrt(2)) of a finite x > 0.
float2 LiberaMathSplit(float x)
{
    float value = x;
    int bias = 0;
    if (value < 1.17549435e-38)
    {
        value = value * 8388608.0;
        bias = -23;
    }
    uint word = asuint(value);
    int exponent = int(word >> 23u) - 127 + bias;
    float mantissa = asfloat((word & 0x007fffffu) | 0x3f800000u);
    if (mantissa > 1.41421356)
    {
        mantissa = mantissa * 0.5;
        exponent = exponent + 1;
    }
    return float2(float(exponent), mantissa);
}
float LiberaMathFLogKernel(float x)
{
    float2 split = LiberaMathSplit(x);
    float f = split.y - 1.0;
    float s = f / (2.0 + f);
    float z = s * s;
    float twoS = 2.0 * s;
    float fraction = twoS + (twoS * z) * (3.333339152e-01 + z * (1.998831355e-01 + z * 1.494919857e-01));
    return split.x * 0.693359375 + (split.x * -2.12194440e-4 + fraction);
}
float LiberaMathFLog(float x)
{
    if (x != x || x < 0.0) return LiberaMathNaN();
    if (x == 0.0) return -LiberaMathInfinity();
    if (!LiberaMathFinite(x)) return x;
    return LiberaMathFLogKernel(x);
}
float LiberaMathFAtanUnit(float t)
{
    float u = t;
    float base = 0.0;
    if (u > 0.267949194)
    {
        u = (u * 1.73205081 - 1.0) / (u + 1.73205081);
        base = 0.523598776;
    }
    float z = u * u;
    return base + (u + (u * z) * (-3.330297064e-01 + z * 1.863118385e-01));
}
float LiberaMathFRsqrt(float x)
{
    if (x != x || x < 0.0) return LiberaMathNaN();
    if (x == 0.0) return LiberaMathNegative(x) ? -LiberaMathInfinity() : LiberaMathInfinity();
    if (!LiberaMathFinite(x)) return 0.0;
    float value = x;
    float factor = 1.0;
    if (value < 1.17549435e-38)
    {
        value = value * 16777216.0;
        factor = 4096.0;
    }
    float y = asfloat(0x5f375a86u - (asuint(value) >> 1u));
    float halfX = 0.5 * value;
    y = y * (1.5 - (halfX * y) * y);
    y = y * (1.5 - (halfX * y) * y);
    return y * factor;
}
float LiberaMathFSqrt(float x)
{
    if (x != x || x < 0.0) return LiberaMathNaN();
    if (x == 0.0 || !LiberaMathFinite(x)) return x;
    return x * LiberaMathFRsqrt(x);
}

// ---- Accurate ----------------------------------------------------------------------------------------------------

// pi/2 in three parts (Cody-Waite): n * part is exact for |n| < 2^16 (part 1 and 2 have 8 and 12 significant bits).
float2 LiberaMathReduce(float x)
{
    float y = x;
    // Large angles: wrap by 2 pi in float, a few times (each pass shrinks |y| by 2^-23 or more), so the result stays a
    // bounded, deterministic sine; only less accurate.
    for (int round = 0; round < 6; round++)
    {
        if (y > 65536.0 || y < -65536.0) y = y - 6.28318531 * floor(y * 0.159154943);
    }
    float n = floor(y * 0.636619772 + 0.5);
    float r = ((y - n * 1.5703125) - n * 4.83751296997e-4) - n * 7.54978995489e-8;
    float q = n - 4.0 * floor(n * 0.25);
    return float2(r, q);
}
float LiberaMathKernelSin(float r)
{
    float z = r * r;
    return r + (r * z) * (-1.666665454e-01 + z * (8.332156058e-03 + z * -1.951463236e-04));
}
float LiberaMathKernelCos(float r)
{
    float z = r * r;
    return (1.0 - 0.5 * z) + (z * z) * (4.166664555e-02 + z * (-1.388730984e-03 + z * 2.443241027e-05));
}
float LiberaMathSin(float x)
{
    if (!LiberaMathFinite(x)) return LiberaMathNaN();
    if (x == 0.0) return x;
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
    if (x == 0.0) return x;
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
    float n = floor(x * 1.44269504 + 0.5);
    float r = (x - n * 0.693359375) - n * -2.12194440e-4;
    float p = (1.0 + r) + (r * r) * (4.999999305e-01 + r * (1.666651479e-01 + r * (4.166845693e-02 +
        r * (8.369419230e-03 + r * 1.381313600e-03))));
    return LiberaMathScale(p, int(n));
}
float LiberaMathExp(float x)
{
    if (x != x) return LiberaMathNaN();
    if (x > 88.7228394) return LiberaMathInfinity();
    if (x < -103.972084) return 0.0;
    return LiberaMathExpKernel(x);
}
float LiberaMathExp2(float x) { return LiberaMathExp(x * 0.693147181); }
// y * log(x) for a finite x > 0, with the exponent term kept apart so large y keep their accuracy.
float LiberaMathLogPrecise(float x, float y)
{
    float2 split = LiberaMathSplit(x);
    float f = split.y - 1.0;
    float s = f / (2.0 + f);
    float z = s * s;
    float twoS = 2.0 * s;
    float fraction = twoS + (twoS * z) * (3.333339152e-01 + z * (1.998831355e-01 + z * 1.494919857e-01));
    return (y * split.x) * 0.693359375 + y * (split.x * -2.12194440e-4 + fraction);
}
float LiberaMathLog(float x)
{
    if (x != x || x < 0.0) return LiberaMathNaN();
    if (x == 0.0) return -LiberaMathInfinity();
    if (!LiberaMathFinite(x)) return x;
    return LiberaMathLogPrecise(x, 1.0);
}
float LiberaMathLog2(float x) { return LiberaMathLog(x) * 1.44269504; }
float LiberaMathAtanUnit(float t)
{
    float u = t;
    float base = 0.0;
    if (u > 0.267949194)
    {
        u = (u * 1.73205081 - 1.0) / (u + 1.73205081);
        base = 0.523598776;
    }
    float z = u * u;
    return base + (u + (u * z) * (-3.333262388e-01 + z * (1.994038206e-01 + z * -1.284247724e-01)));
}

// ---- Shared by both ------------------------------------------------------------------------------------------

float LiberaMathPowWith(float x, float y, bool fast)
{
    if (y == 0.0 || x == 1.0) return 1.0;
    if (x != x || y != y) return LiberaMathNaN();
    bool integral = floor(y) == y;
    bool odd = integral && floor(y * 0.5) * 2.0 != y;
    float magnitude = x;
    float signValue = 1.0;
    if (x < 0.0 || (x == 0.0 && LiberaMathNegative(x)))
    {
        if (!integral && x != 0.0) return LiberaMathNaN();
        magnitude = -x;
        if (odd) signValue = -1.0;
    }
    if (!LiberaMathFinite(y))
    {
        if (magnitude == 1.0) return 1.0;
        return (magnitude < 1.0) == (y > 0.0) ? 0.0 : LiberaMathInfinity();
    }
    if (magnitude == 0.0) return y > 0.0 ? signValue * 0.0 : signValue * LiberaMathInfinity();
    if (!LiberaMathFinite(magnitude)) return y > 0.0 ? signValue * LiberaMathInfinity() : signValue * 0.0;
    float exponent = fast ? y * LiberaMathFLogKernel(magnitude) : LiberaMathLogPrecise(magnitude, y);
    if (exponent > 88.7228394) return signValue * LiberaMathInfinity();
    if (exponent < -103.972084) return signValue * 0.0;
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
    float angle = 0.0;
    if (ay == 0.0) angle = xNegative ? 3.14159265 : 0.0;
    else if (!LiberaMathFinite(ax) && !LiberaMathFinite(ay)) angle = xNegative ? 2.35619449 : 0.785398163;
    else if (!LiberaMathFinite(ax)) angle = xNegative ? 3.14159265 : 0.0;
    else if (!LiberaMathFinite(ay) || ax == 0.0) angle = 1.57079633;
    else
    {
        float t = ay > ax ? ax / ay : ay / ax;
        float a = fast ? LiberaMathFAtanUnit(t) : LiberaMathAtanUnit(t);
        angle = ay > ax ? 1.57079633 - a : a;
        if (xNegative) angle = 3.14159265 - angle;
    }
    return yNegative ? -angle : angle;
}
float LiberaMathFAtan2(float y, float x) { return LiberaMathAtan2With(y, x, true); }
float LiberaMathPow(float x, float y) { return LiberaMathPowWith(x, y, false); }
float LiberaMathAtan2(float y, float x) { return LiberaMathAtan2With(y, x, false); }
float LiberaMathAtan(float x) { return LiberaMathAtan2(x, 1.0); }
float LiberaMathAsin(float x) { return x < -1.0 || x > 1.0 ? LiberaMathNaN() : LiberaMathAtan2(x, sqrt((1.0 - x) * (1.0 + x))); }
float LiberaMathAcos(float x) { return x < -1.0 || x > 1.0 ? LiberaMathNaN() : LiberaMathAtan2(sqrt((1.0 - x) * (1.0 + x)), x); }
float3 LiberaMathPow3(float3 x, float3 y) { return float3(LiberaMathPow(x.x, y.x), LiberaMathPow(x.y, y.y), LiberaMathPow(x.z, y.z)); }
float4 LiberaMathPow4(float4 x, float4 y)
{
    return float4(LiberaMathPow(x.x, y.x), LiberaMathPow(x.y, y.y), LiberaMathPow(x.z, y.z), LiberaMathPow(x.w, y.w));
}
float4 LiberaMathSin4(float4 x) { return float4(LiberaMathSin(x.x), LiberaMathSin(x.y), LiberaMathSin(x.z), LiberaMathSin(x.w)); }
float4 LiberaMathCos4(float4 x) { return float4(LiberaMathCos(x.x), LiberaMathCos(x.y), LiberaMathCos(x.z), LiberaMathCos(x.w)); }
