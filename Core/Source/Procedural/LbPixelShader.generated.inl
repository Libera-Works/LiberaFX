// Generated from Core/Shared/Shaders by Core/Source/Procedural/PixelShaderCpp.cmake. DO NOT EDIT.

// ==== GpuShared/LiberaMath.lsl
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
float LiberaMathWrapTwoPi(float x)
{
    float y = x;
    for (int round = 0; abs(y) > 65536.0f && round < 24; round++)
    {
        float m = asfloat(asuint(floor(y * 0.159154943f)) & 0xffff0000u);
        y = (y - m * 6.283203125f) - m * -1.7817598e-05f;
    }
    return y;
}

// ---- Fast (FSin family) -----------------------------------------------------------------------------------------

// One reduction by pi: x = n pi + r, |r| <= pi/2. Returns r and the sign (-1)^n (a multiply by it is exact).
float2 LiberaMathFReduce(float x)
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

// ==== GpuShared/Random.lsl
// The one random rule of LIBERA FX (#213, docs/design/shared-random.md), for the GPU and the CPU: LbRandom.generated.h is this
// text as C++ (#395). After a change run cmake -P Core/Source/Math/RandomCpp.cmake and the same with
// Core/Source/Procedural/PixelShaderCpp.cmake. The tools read it from Core (libera_random_*). Integer operations only.
// Imported before GpuSupport.lsl by the modules that use it. No bindings.
// Portable Libera shader source: see docs/design/shader-sdk.md.

uint LiberaGpuHash(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}
// word(seed, sample, stream); unit = (word >> 8) * 2^-24, exact in binary32.
uint LiberaRandomWord(uint seed, uint sampleIndex, uint stream)
{
    return LiberaGpuHash(seed ^ LiberaGpuHash(sampleIndex + 0x9e3779b9u) ^ LiberaGpuHash(stream + 0x85ebca6bu));
}
float LiberaRandomUnit(uint seed, uint sampleIndex, uint stream)
{
    return float(LiberaRandomWord(seed, sampleIndex, stream) >> 8u) * (1.0f / 16777216.0f);
}
// A whole number from one to the other, both included, each as likely as the next: 2^32 words do not go evenly into every count, so the
// first few are refused and the next stream is asked. At worst every other word is refused, so 64 are enough.
int LiberaRandomInteger(uint seed, uint sampleIndex, uint stream, int one, int other)
{
    uint low = uint(one < other ? one : other);
    uint count = uint(one < other ? other : one) - low + 1u;
    uint word = LiberaRandomWord(seed, sampleIndex, stream);
    if (count == 0u) return int(word);
    uint refused = (0u - count) % count;
    for (uint next = 1u; next < 64u && word < refused; ++next)
        word = LiberaRandomWord(seed, sampleIndex, stream + next);
    return int(low + word % count);
}
// An instance's system Seed: the program Seed mixed with the instance seed (EmitterSeed), as the CPU's
// instanceSystemSeed.
uint LiberaInstanceSystemSeed(uint systemSeed, uint instanceSeed) { return LiberaRandomWord(systemSeed, instanceSeed, 0x494e5354u); }
// A particle's Seed (24 bits) from the system Seed and its id, the 1-based order of its birth (high word 0).
uint LiberaParticleSeed(uint systemSeed, uint id) { return LiberaRandomWord(systemSeed, id, 0x53454544u) >> 8u; }
// #562: a particle's id as the Float of the Particle ID pin: the nearest one, a tie to the even one, as the CPU rounds (exact up to
// 16,777,216). Both parts are exact, so only the sum rounds; a graphics card may round one large conversion another way.
float LiberaParticleIdValue(uint id) { return float(id & 0xffff0000u) + float(id & 0xffffu); }
// Reserved Sample Indices of the built-in draws (kLbRandom*Sample): 0xffffff01 emitter shape, 0xffffff02 Point Set
// sample, 0xffffff03 the particle's random value (Particle Points UV0.y, material value, Render Particle Seed).
float LiberaParticleRandom(uint seed) { return LiberaRandomUnit(seed, 0xffffff03u, 0u); }

// ==== GpuShared/VmFormulas.generated.lsl
// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// LiberaGpuNAME is the GPU VM's rule for errors around the formula: 0 for an input that is not allowed and for a result that is not finite.
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }
bool LiberaFinite(float3 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z); }
bool LiberaFinite(float4 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z) && LiberaFinite(v.w); }

float LiberaFormulaAdd(float x, float y) { return x + y; }

float LiberaFormulaSub(float x, float y) { return x - y; }

float LiberaFormulaMul(float x, float y) { return x * y; }

float LiberaFormulaDiv(float x, float y) { return x / y; }

float LiberaFormulaAbs(float x) { return abs(x); }
float LiberaGpuAbs(float x)
{
    return LiberaFinite(x) ? LiberaFormulaAbs(x) : 0.0f;
}

float LiberaFormulaSign(float x) { return (x > 0.0f ? 1.0f : 0.0f) - (x < 0.0f ? 1.0f : 0.0f); }
float LiberaGpuSign(float x)
{
    return LiberaFinite(x) ? LiberaFormulaSign(x) : 0.0f;
}

float LiberaFormulaFloor(float x, float size) { return floor(x / size) * size; }
float LiberaGpuFloor(float x)
{
    float size = 1.0f;
    float value = LiberaFinite(x) && size != 0.0f ? LiberaFormulaFloor(x, size) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

float LiberaFormulaRound(float x)
{
    float whole = trunc(x);
    float rest = x - whole;
    return whole + trunc(rest + rest);
}
float LiberaGpuRound(float x)
{
    return LiberaFinite(x) ? LiberaFormulaRound(x) : 0.0f;
}

float LiberaFormulaSqrt(float x) { return sqrt(x); }
float LiberaGpuSqrt(float x)
{
    return LiberaFinite(x) && x >= 0.0f ? LiberaFormulaSqrt(x) : 0.0f;
}

float LiberaFormulaMin(float x, float y) { return y < x ? y : x; }
float LiberaGpuMin(float x, float y)
{
    return LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaMin(x, y) : 0.0f;
}

float LiberaFormulaMax(float x, float y) { return x < y ? y : x; }
float LiberaGpuMax(float x, float y)
{
    return LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaMax(x, y) : 0.0f;
}

float LiberaFormulaClamp(float x, float low, float high)
{
    x = low < x ? x : low;
    return high < x ? high : x;
}
float LiberaGpuClamp(float x, float low, float high)
{
    return LiberaFinite(x) && LiberaFinite(low) && LiberaFinite(high) ? LiberaFormulaClamp(x, low, high) : 0.0f;
}

float LiberaFormulaLerp(float x, float y, float t) { return x * (1.0f - t) + y * t; }
float LiberaGpuLerp(float x, float y, float t)
{
    float value = LiberaFinite(x) && LiberaFinite(y) && LiberaFinite(t) ? LiberaFormulaLerp(x, y, t) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

float LiberaFormulaFrac(float x) { return x - floor(x); }
float LiberaGpuFrac(float x)
{
    return LiberaFinite(x) ? LiberaFormulaFrac(x) : 0.0f;
}

float LiberaFormulaCeil(float x) { return ceil(x); }
float LiberaGpuCeil(float x)
{
    return LiberaFinite(x) ? LiberaFormulaCeil(x) : 0.0f;
}

float LiberaFormulaSmoothstep(float x, float low, float high)
{
    float t = (x - low) / (high - low);
    t = t > 0.0f ? (t < 1.0f ? t : 1.0f) : 0.0f;
    return t * t * (3.0f - 2.0f * t);
}
float LiberaGpuSmoothstep(float low, float high, float x)
{
    return LiberaFinite(low) && LiberaFinite(high) && LiberaFinite(x) && low != high && abs(high - low) <= 8.0e37f ? LiberaFormulaSmoothstep(x, low, high) : 0.0f;
}

float LiberaFormulaEaseSpeeds(float t, float start, float end)
{
    t = t > 0.0f ? (t < 1.0f ? t : 1.0f) : 0.0f;
    float rest = 1.0f - t;
    return t * t * (3.0f - 2.0f * t) + start * (t * rest * rest) - end * (t * t * rest);
}
float LiberaGpuEaseSpeeds(float t, float start, float end)
{
    float value = LiberaFinite(t) && LiberaFinite(start) && LiberaFinite(end) ? LiberaFormulaEaseSpeeds(t, start, end) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

float LiberaFormulaSaturate(float x) { return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f; }
float LiberaGpuSaturate(float x)
{
    return LiberaFinite(x) ? LiberaFormulaSaturate(x) : 0.0f;
}

float LiberaFormulaDot(float4 x, float4 y) { return dot(x, y); }
float LiberaGpuDot(float4 x, float4 y)
{
    float value = LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaDot(x, y) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

float3 LiberaFormulaCross(float3 x, float3 y) { return cross(x, y); }
float3 LiberaGpuCross(float3 x, float3 y)
{
    float3 value = LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaCross(x, y) : float3(0.0f, 0.0f, 0.0f);
    return LiberaFinite(value) ? value : float3(0.0f, 0.0f, 0.0f);
}

float LiberaFormulaLength(float4 v)
{
    float size = max(max(abs(v.x), abs(v.y)), max(abs(v.z), abs(v.w)));
    float4 part = v / (size > 0.0f ? size : 1.0f);
    return size * sqrt(dot(part, part));
}
float LiberaGpuLength(float4 v)
{
    float value = LiberaFinite(v) ? LiberaFormulaLength(v) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

float4 LiberaFormulaNormalize(float4 v)
{
    float size = max(max(abs(v.x), abs(v.y)), max(abs(v.z), abs(v.w)));
    float4 part = v / (size > 0.0f ? size : 1.0f);
    float root = sqrt(dot(part, part));
    return part / (root > 0.0f ? root : 1.0f);
}
float4 LiberaGpuNormalize(float4 v)
{
    return LiberaFinite(v) ? LiberaFormulaNormalize(v) : float4(0.0f, 0.0f, 0.0f, 0.0f);
}

float LiberaFormulaMod(float x, float y)
{
    uint size = asuint(x) & 0x7fffffffu;
    uint by = asuint(y) & 0x7fffffffu;
    if (size < by) return x;
    int exponent = int(size >> 23u);
    int last = int(by >> 23u);
    uint rest = size & 0x007fffffu;
    uint divisor = by & 0x007fffffu;
    if (exponent > 0) rest = rest | 0x00800000u;
    else exponent = 1;
    if (last > 0) divisor = divisor | 0x00800000u;
    else last = 1;
    rest = rest % divisor;
    for (int left = exponent - last; left > 0 && rest != 0u; left = left - 8)
        rest = (rest << uint(left < 8 ? left : 8)) % divisor;
    int power = last - 150;
    int part = power / 2;
    float value = float(rest) * asfloat(uint(part + 127) << 23u) * asfloat(uint(power - part + 127) << 23u);
    return (asuint(x) & 0x80000000u) != 0u ? -value : value;
}
float LiberaGpuMod(float x, float y)
{
    return LiberaFinite(x) && LiberaFinite(y) && y != 0.0f ? LiberaFormulaMod(x, y) : 0.0f;
}

float LiberaFormulaSin(float x) { return LiberaMathSin(x); }
float LiberaGpuSin(float x)
{
    return LiberaFinite(x) ? LiberaFormulaSin(x) : 0.0f;
}

float LiberaFormulaCos(float x) { return LiberaMathCos(x); }
float LiberaGpuCos(float x)
{
    return LiberaFinite(x) ? LiberaFormulaCos(x) : 0.0f;
}

float LiberaFormulaExp(float x) { return LiberaMathExp(x); }
float LiberaGpuExp(float x)
{
    float value = LiberaFinite(x) ? LiberaFormulaExp(x) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

float LiberaFormulaLog(float x) { return LiberaMathLog(x); }
float LiberaGpuLog(float x)
{
    return LiberaFinite(x) && x > 0.0f ? LiberaFormulaLog(x) : 0.0f;
}

float LiberaFormulaPow(float x, float y) { return LiberaMathPow(x, y); }
float LiberaGpuPow(float x, float y)
{
    float value = LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaPow(x, y) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

float LiberaFormulaEase(float t, float type)
{
    float x = t;
    x = clamp(x, 0.0f, 1.0f);
    float kind = LiberaFormulaRound(type);
    kind = clamp(kind, 0.0f, 32.0f);
    int k = int(kind);
    float pi = 3.14159265358979323846f;
    bool first = x < 0.5f;
    float back = -2.0f * x + 2.0f;
    if (k == 0 || k == 32) return x;
    if (k == 31) return x * x * (3.0f - 2.0f * x);
    if (k == 2) return LiberaMathSin((x * pi) * 0.5f);
    if (k < 4)
    {
        float wave = LiberaMathCos(k == 1 ? (x * pi) * 0.5f : pi * x);
        return k == 1 ? 1.0f - wave : -(wave - 1.0f) * 0.5f;
    }
    if (k < 16)
    {
        int power = k < 7 ? 2 : (k < 10 ? 3 : (k < 13 ? 4 : 5));
        int side = k - (power * 3 - 2);
        float base = side == 0 ? x : (side == 1 ? 1.0f - x : (first ? x : back));
        float value = base * base;
        float size = 2.0f;
        if (power > 2) { value = value * base; size = 4.0f; }
        if (power > 3) { value = value * base; size = 8.0f; }
        if (power > 4) { value = value * base; size = 16.0f; }
        return side == 0 ? value : (side == 1 ? 1.0f - value : (first ? size * value : 1.0f - value * 0.5f));
    }
    if (k < 19 || (k > 24 && k < 28))
    {
        if (x == 0.0f || x == 1.0f) return x;
        int side = k < 19 ? k - 16 : k - 25;
        float value = LiberaMathPow(2.0f, side == 0 ? 10.0f * x - 10.0f : (side == 1 ? -10.0f * x : (first ? 20.0f * x - 10.0f : -20.0f * x + 10.0f)));
        if (k < 19) return side == 0 ? value : (side == 1 ? 1.0f - value : (first ? value * 0.5f : (2.0f - value) * 0.5f));
        float turn = (2.0f * pi) / 3.0f;
        float halfTurn = (2.0f * pi) / 4.5f;
        value = value * LiberaMathSin(side == 0 ? (x * 10.0f - 10.75f) * turn : (side == 1 ? (x * 10.0f - 0.75f) * turn : (20.0f * x - 11.125f) * halfTurn));
        return side == 0 ? -value : (side == 1 ? value + 1.0f : (first ? -value * 0.5f : value * 0.5f + 1.0f));
    }
    if (k < 22)
    {
        // The square root of 1 - b * b, from the distance 1 - b: a float keeps all its digits near the end of the circle.
        float rest = k == 19 ? 1.0f - x : (k == 20 ? x : (first ? 1.0f - 2.0f * x : 2.0f * x - 1.0f));
        float root = sqrt(rest * (2.0f - rest));
        return k == 19 ? 1.0f - root : (k == 20 ? root : (first ? (1.0f - root) * 0.5f : (root + 1.0f) * 0.5f));
    }
    if (k < 25)
    {
        float over = 1.70158f;
        float more = over * 1.525f;
        float base = k == 23 ? x - 1.0f : (first ? 2.0f * x : 2.0f * x - 2.0f);
        if (k == 22) return (over + 1.0f) * x * x * x - over * x * x;
        if (k == 23) return 1.0f + (over + 1.0f) * (base * base * base) + over * (base * base);
        return first ? ((base * base) * ((more + 1.0f) * 2.0f * x - more)) * 0.5f
            : ((base * base) * ((more + 1.0f) * (x * 2.0f - 2.0f) + more) + 2.0f) * 0.5f;
    }
    float place = k == 28 ? 1.0f - x : (k == 29 ? x : (first ? 1.0f - 2.0f * x : 2.0f * x - 1.0f));
    float rise = 0.0f;
    if (place >= 2.5f / 2.75f) { place = place - 2.625f / 2.75f; rise = 0.984375f; }
    else if (place >= 2.0f / 2.75f) { place = place - 2.25f / 2.75f; rise = 0.9375f; }
    else if (place >= 1.0f / 2.75f) { place = place - 1.5f / 2.75f; rise = 0.75f; }
    float value = 7.5625f * place * place + rise;
    return k == 28 ? 1.0f - value : (k == 29 ? value : (first ? (1.0f - value) * 0.5f : (1.0f + value) * 0.5f));
}
float LiberaGpuEase(float t, float type)
{
    return LiberaFinite(t) && LiberaFinite(type) ? LiberaFormulaEase(t, type) : 0.0f;
}

float LiberaFormulaRemap(float x, float low, float high, float toLow, float toHigh) { return toLow + (x - low) / (high - low) * (toHigh - toLow); }
float LiberaGpuRemap(float x, float2 lowToHigh, float2 toLowToToHigh)
{
    float low = lowToHigh.x;
    float high = lowToHigh.y;
    float toLow = toLowToToHigh.x;
    float toHigh = toLowToToHigh.y;
    float value = LiberaFinite(x) && LiberaFinite(low) && LiberaFinite(high) && LiberaFinite(toLow) && LiberaFinite(toHigh) && low != high ? LiberaFormulaRemap(x, low, high, toLow, toHigh) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

float LiberaFormulaMad(float x, float y, float z) { return x * y + z; }
float LiberaGpuMad(float x, float y, float z)
{
    float value = LiberaFinite(x) && LiberaFinite(y) && LiberaFinite(z) ? LiberaFormulaMad(x, y, z) : 0.0f;
    return LiberaFinite(value) ? value : 0.0f;
}

// ==== Distortion/Distortion.lsl
// Distortion: the shock-wave ring of builtin:distortion-ring (a Procedural Material operation, imported by the
// Procedural module) and the screen offset of one fragment of a distortion quad.
// Portable Libera shader source: see docs/design/shader-sdk.md and docs/design/post-process.md section 1.4f.

// A unit 2D direction, or the fallback when the projected axis has (almost) no length on screen
// (a quad seen edge-on).
float2 LiberaDistortionAxis(float2 axis, float2 fallback)
{
    float len = length(axis);
    return len > 0.000001f ? axis / len : fallback;
}

// The shock-wave ring at one quad UV (0..1, top-left origin): the offset direction and amount in the quad's
// Right / Up basis (x along Right, y along Up), pushing outwards from the quad centre with a smooth bump at
// ringRadius (a fraction of the quad's half size) of half width ringWidth, faded out at the quad's edge.
float2 LiberaDistortionRing(float2 quadUv, float ringRadius, float ringWidth)
{
    float2 p = float2(quadUv.x * 2.0f - 1.0f, 1.0f - quadUv.y * 2.0f);
    float r = length(p);
    float width = max(ringWidth, 0.0001f);
    float bump = 1.0f - smoothstep(0.0f, width, abs(r - ringRadius));
    float edge = 1.0f - smoothstep(1.0f - 0.5f * width, 1.0f, r);
    return r > 0.000001f ? p * (bump * edge / r) : float2(0.0f, 0.0f);
}

// The UV offset (fraction of the view's width and height, signed) of one fragment of a distortion quad,
// added into the distortion target (additive blending, cleared to 0 each view).
//   quadUv       0..1 across the quad with a top-left origin, as sprite UVs: u along Right, v against Up.
//   screenRight  the quad's Right axis projected to screen UV (any length; normalized here).
//   screenUp     the quad's Up axis projected to screen UV (screen v grows downwards, so a world-up axis
//                usually has a negative y here).
//   normalRG     the RG of the material's Normal texture as stored (0..1; 0.5f, 0.5f is flat). Engines whose
//                normal-map sampling already returns -1..1 pass rg * 0.5f + 0.5f.
//   hasNormal    true when the card's Engine Material has a Normal texture; false draws the built-in
//                shock-wave ring.
//   strength     the card's Strength (UV units) and alpha the Render Graph colour's alpha.
//   ringRadius   the ring's radius as a fraction of the quad's half size (0..1) and ringWidth its half
//                width in the same units (> 0).
// The ring pushes outwards from the quad centre with a smooth bump at ringRadius; the composite samples
// the scene at uv - offset, so the scene behind the ring appears pushed outwards. A normal map's RG
// (* 2 - 1) gives the offset direction in the quad's Right / Up basis; a flat texel gives no offset.
float2 LiberaDistortionOffset(float2 quadUv, float2 screenRight, float2 screenUp, float2 normalRG, bool hasNormal,
    float strength, float alpha, float ringRadius, float ringWidth)
{
    float2 right = LiberaDistortionAxis(screenRight, float2(1.0f, 0.0f));
    float2 up = LiberaDistortionAxis(screenUp, float2(0.0f, -1.0f));
    float2 local = float2(0.0f, 0.0f);
    if (hasNormal)
    {
        local = normalRG * 2.0f - float2(1.0f, 1.0f);
    }
    else
    {
        local = LiberaDistortionRing(quadUv, ringRadius, ringWidth);
    }
    return (right * local.x + up * local.y) * (strength * saturate(alpha));
}

// ==== Exposure/Exposure.lsl
// Light that does not depend on the camera's exposure (#284, docs/design/fluid-3d.md, "exposure compensation"): the one formula of every
// exposure compensation in a material. light x a mix of 1 and 1 / exposure, by compensation: 0 follows the exposure, 1 looks the same
// at every exposure. exposure is what the engine multiplies this view's light by; 0 or less is a view that has none, as 1.
// Portable Libera shader source: see docs/design/shader-sdk.md.
float3 LiberaExposureCompensation(float3 light, float exposure, float compensation)
{
    float cancel = exposure > 0.0f ? 1.0f / exposure : 1.0f;
    return light * (1.0f + (cancel - 1.0f) * clamp(compensation, 0.0f, 1.0f));
}

// ==== Procedural/PixelNoise.lsl
// The noises of the image nodes (docs/design/procedural-textures-2.md, section 3), by their usual definitions. Every
// kind tiles: the hash wraps its cell at the scale, for each axis. All numbers that move a cell are whole or a short
// binary fraction, so both edges of a picture give the same bits. Hash values are divided by powers of two only: compilers
// turn a division by a constant into a multiplication, which is exact for those. No hardware sine or integer remainder.
// Needs GpuShared/LiberaMath.lsl and Random.lsl. Compiled as C++ by liberafx_pixel_noise_tests.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// Kinds: 0 White, 1 Value, 2 Perlin, 3 Simplex, 4 Worley F1 (its cell value is Voronoi cells), 5 Worley F2, 6 Worley
// F2 - F1, 7 Voronoi borders, 8 Gabor, 9 fBm, 10 Turbulence, 11 Ridged multifractal.
// Distances of the Worley kinds: 0 Euclidean, 1 Manhattan, 2 Chebyshev. Voronoi borders are always Euclidean.

// A cell is given as whole floats. The half keeps the floor right on GPUs whose division is not exact.
uint LiberaNoiseHash(float2 cell, float2 period, uint seed)
{
    float2 wrapped = cell - floor((cell + 0.5f) / period) * period;
    return LiberaGpuHash((uint(wrapped.x) * 0x8da6b343u) ^ (uint(wrapped.y) * 0xd8163841u) ^ (seed * 0x9e3779b9u));
}
float LiberaNoiseUnit(uint h) { return float(h >> 8u) / 16777216.0f; }
float2 LiberaNoisePair(uint h) { return float2(float(h & 65535u), float(h >> 16u)) / 65536.0f; }
float2 LiberaNoiseFade(float2 t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
// offset along a direction of any angle: half a turn from the upper bits, the other half by the sign.
float LiberaNoiseGradient(uint h, float2 offset)
{
    float angle = (float(h >> 8u) / 16777216.0f - 0.5f) * 3.14159265f;
    float along = LiberaMathFKernelCos(angle) * offset.x + LiberaMathFKernelSin(angle) * offset.y;
    return (h & 1u) != 0u ? -along : along;
}

float LiberaNoiseWhite(float2 p, float2 period, uint seed) { return LiberaNoiseUnit(LiberaNoiseHash(floor(p), period, seed)); }

float LiberaNoiseValue(float2 p, float2 period, uint seed)
{
    float2 cell = floor(p);
    float2 t = LiberaNoiseFade(p - cell);
    float a = LiberaNoiseUnit(LiberaNoiseHash(cell, period, seed));
    float b = LiberaNoiseUnit(LiberaNoiseHash(cell + float2(1.0f, 0.0f), period, seed));
    float c = LiberaNoiseUnit(LiberaNoiseHash(cell + float2(0.0f, 1.0f), period, seed));
    float d = LiberaNoiseUnit(LiberaNoiseHash(cell + float2(1.0f, 1.0f), period, seed));
    return lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y);
}

// -1 to 1.
float LiberaNoisePerlin(float2 p, float2 period, uint seed)
{
    float2 cell = floor(p);
    float2 f = p - cell;
    float2 t = LiberaNoiseFade(f);
    float a = LiberaNoiseGradient(LiberaNoiseHash(cell, period, seed), f);
    float b = LiberaNoiseGradient(LiberaNoiseHash(cell + float2(1.0f, 0.0f), period, seed), f - float2(1.0f, 0.0f));
    float c = LiberaNoiseGradient(LiberaNoiseHash(cell + float2(0.0f, 1.0f), period, seed), f - float2(0.0f, 1.0f));
    float d = LiberaNoiseGradient(LiberaNoiseHash(cell + float2(1.0f, 1.0f), period, seed), f - float2(1.0f, 1.0f));
    return lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y) * 1.41421356f;
}

// One corner of Simplex. Rows of corners are one apart, and each row is half a corner further than the one below.
float LiberaNoiseSimplexCorner(float2 corner, float2 p, float2 period, uint seed)
{
    float2 offset = p - float2(corner.x + corner.y * 0.5f, corner.y);
    float weight = max(0.75f - dot(offset, offset), 0.0f);
    weight = weight * weight;
    uint h = LiberaNoiseHash(float2(corner.x * 2.0f + corner.y, corner.y), float2(period.x * 2.0f, period.y), seed);
    return weight * weight * LiberaNoiseGradient(h, offset);
}
// About -1 to 1. Tiles when period.y is even.
float LiberaNoiseSimplex(float2 p, float2 period, uint seed)
{
    float2 skewed = float2(p.x - p.y * 0.5f, p.y);
    float2 cell = floor(skewed);
    float2 f = skewed - cell;
    float upper = f.x + f.y > 1.0f ? 1.0f : 0.0f;
    return (LiberaNoiseSimplexCorner(cell + float2(1.0f, 0.0f), p, period, seed) +
        LiberaNoiseSimplexCorner(cell + float2(0.0f, 1.0f), p, period, seed) +
        LiberaNoiseSimplexCorner(cell + float2(upper, upper), p, period, seed)) * 15.0f;
}

float LiberaNoiseDistance(float2 offset, uint metric)
{
    float x = abs(offset.x);
    float y = abs(offset.y);
    if (metric == 1u) return x + y;
    if (metric == 2u) return max(x, y);
    return sqrt(x * x + y * y);
}
// One point in each cell. Returns the distance in cells (result 0: nearest, 1: second, 2: their difference, 3: the
// border between the two nearest cells), the nearest cell's random value, and its point, in cells and not wrapped.
// The rings around the 3 x 3 cells are searched only where they can hold a nearer point.
float4 LiberaNoiseCells(float2 p, float2 period, uint seed, uint metric, uint result)
{
    float2 cell = floor(p);
    float2 f = p - cell;
    float side = min(min(f.x, 1.0f - f.x), min(f.y, 1.0f - f.y));
    float first = 1000.0f;
    float second = 1000.0f;
    float2 nearest = float2(0.0f, 0.0f);
    float2 nearestCell = float2(0.0f, 0.0f);
    for (int ring = 1; ring <= 3; ring++)
    {
        if (ring == 1 || second > float(ring - 1) + side)
        {
            for (int y = -ring; y <= ring; y++)
            {
                for (int x = -ring; x <= ring; x++)
                {
                    if (ring == 1 || max(abs(x), abs(y)) == ring)
                    {
                        float2 place = float2(float(x), float(y));
                        float2 offset = place + LiberaNoisePair(LiberaNoiseHash(cell + place, period, seed)) - f;
                        float d = LiberaNoiseDistance(offset, metric);
                        if (d < first)
                        {
                            second = first;
                            first = d;
                            nearest = offset;
                            nearestCell = place;
                        }
                        else second = min(second, d);
                    }
                }
            }
        }
    }
    float away = result == 0u ? first : result == 1u ? second : second - first;
    if (result == 3u)
    {
        away = 1000.0f;
        for (int borderRing = 1; borderRing <= 3; borderRing++)
        {
            if (borderRing == 1 || away * 2.0f > float(borderRing - 1) + side - first)
            {
                for (int v = -borderRing; v <= borderRing; v++)
                {
                    for (int u = -borderRing; u <= borderRing; u++)
                    {
                        if (borderRing == 1 || max(abs(u), abs(v)) == borderRing)
                        {
                            float2 other = float2(float(u), float(v));
                            other = other + LiberaNoisePair(LiberaNoiseHash(cell + other, period, seed)) - f;
                            float2 between = other - nearest;
                            float apart = dot(between, between);
                            if (apart > 0.0f) away = min(away, dot(other + nearest, between) * 0.5f / sqrt(apart));
                        }
                    }
                }
            }
        }
    }
    return float4(away, LiberaNoiseUnit(LiberaNoiseHash(cell + nearestCell, period, seed ^ 0x68bc21ebu)), cell.x + (f.x + nearest.x), cell.y + (f.y + nearest.y));
}

// Four waves in each cell, each within one cell's width of its point. shape = (angle in radians, waves in a cell,
// how much the angle varies in radians). About -1 to 1.
float LiberaNoiseGabor(float2 p, float2 period, uint seed, float3 shape)
{
    float2 cell = floor(p);
    float2 f = p - cell;
    float sum = 0.0f;
    for (uint i = 0u; i < 36u; i++)
    {
        uint column = i / 4u;
        float2 place = float2(float(column - (column / 3u) * 3u) - 1.0f, float(column / 3u) - 1.0f);
        uint salt = seed + (i - column * 4u) * 0x3c6ef372u;
        float2 offset = f - place - LiberaNoisePair(LiberaNoiseHash(cell + place, period, salt));
        float inside = max(1.0f - dot(offset, offset), 0.0f);
        if (inside > 0.0f)
        {
            uint h = LiberaNoiseHash(cell + place, period, salt ^ 0x68bc21ebu);
            float angle = shape.x + (float(h & 1023u) / 1024.0f - 0.5f) * shape.z;
            float along = LiberaMathFCos(angle) * offset.x + LiberaMathFSin(angle) * offset.y;
            float wave = LiberaMathFCos((along * shape.y + float((h >> 10u) & 2047u) / 2048.0f) * 6.28318531f);
            inside = inside * inside;
            sum = sum + (float(h >> 21u) / 1024.0f - 1.0f) * inside * inside * wave;
        }
    }
    return sum;
}

// Layers of Perlin noise. mode 0 fBm, 1 Turbulence, 2 Ridged multifractal; the contrast stays about the same with any
// number of octaves. Turned layers follow the whole-number matrix (2, -1; 1, 2), which tiles only when both periods are
// equal; the others are doubled.
float LiberaNoiseOctaves(float2 p, float2 period, uint seed, uint octaves, float gain, uint mode)
{
    bool turned = period.x == period.y;
    float2 at = p;
    float2 size = period;
    float sum = 0.0f;
    float weight = 1.0f;
    float squares = 0.0f;
    float carried = 1.0f;
    for (uint i = 0u; i < octaves; i++)
    {
        float n = LiberaNoisePerlin(at, size, seed + i * 7u);
        if (mode == 1u) n = abs(n);
        if (mode == 2u)
        {
            n = max(1.0f - abs(n) * 1.3f, 0.0f);
            n = n * n * carried;
            carried = min(n * 2.0f, 1.0f);
        }
        sum = sum + n * weight;
        squares = squares + weight * weight;
        weight = weight * gain;
        if (turned) at = float2(at.x * 2.0f - at.y, at.x + at.y * 2.0f);
        else
        {
            at = at * 2.0f;
            size = size * 2.0f;
        }
        at = at + float2(17.375f, 9.125f);
    }
    return sum / sqrt(squares);
}

// A noise at uv, 0 to 1 in x. The Worley kinds and borders also give the cell's value in y and its point in UV in zw;
// the others repeat x. scale is whole and 1 or more; Simplex raises an odd scale to the next even one.
float4 LiberaNoise(float2 uv, uint kind, float2 scale, uint seed, uint metric, uint octaves, float gain, float3 shape)
{
    float2 period = scale;
    if (kind == 3u && floor(period.y * 0.5f) * 2.0f != period.y)
    {
        if (period.x == period.y) period.x = period.x + 1.0f;
        period.y = period.y + 1.0f;
    }
    float2 p = uv * period;
    float4 result = float4(0.0f, 0.0f, 0.0f, 1.0f);
    if (kind >= 4u && kind <= 7u)
    {
        result = LiberaNoiseCells(p, period, seed, kind == 7u ? 0u : metric, kind - 4u);
        float size = kind == 7u ? 2.0f : kind == 5u ? 0.75f : 1.0f;
        if (metric == 1u && kind != 7u) size = size * 0.75f;
        result = float4(saturate(result.x * size), result.y, result.z / period.x, result.w / period.y);
    }
    else
    {
        float value = 0.0f;
        if (kind == 0u) value = LiberaNoiseWhite(p, period, seed);
        else if (kind == 1u) value = LiberaNoiseValue(p, period, seed);
        else if (kind == 3u) value = 0.5f + 0.5f * LiberaNoiseSimplex(p, period, seed);
        else if (kind == 8u) value = 0.5f + 0.35f * LiberaNoiseGabor(p, period, seed, shape);
        else
        {
            uint mode = kind < 10u ? 0u : kind - 9u;
            value = LiberaNoiseOctaves(p, period, seed, kind == 2u ? 1u : octaves, gain, mode);
            if (kind == 2u) value = 0.5f + 0.5f * value;
            else if (kind == 9u) value = 0.5f + 0.7f * value;
            else if (kind == 11u) value = value * 0.68f;
        }
        value = saturate(value);
        result = float4(value, value, value, value);
    }
    return result;
}

// ==== Procedural/PixelTiles.lsl
// Tiles and shapes of the image nodes (#348, docs/design/procedural-textures-2.md, section 5). Every tiling meets itself at the
// edges of the picture when its repeats are whole, and the number of rows is even for the kinds whose rows are shifted.
// Distances are measured in the picture, so a line is equally wide on every side of a stretched tile.
// Needs GpuShared/LiberaMath.lsl and PixelNoise.lsl. Compiled as C++ by liberafx_pixel_tile_tests.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// Tiles: 0 Hexagons, 1 Bricks, 2 Triangles, 3 Rhombuses. repeat.x is the number of tiles in a row, repeat.y the number of rows.

// How far the middle of a tile is from its nearest edge, in the picture's width: the distance that counts as 1.
float LiberaTileRadius(uint kind, float2 repeat)
{
    if (kind == 1u) return 0.5f / max(repeat.x, repeat.y);
    if (kind == 2u) return 1.0f / (repeat.y + 2.0f * length(float2(repeat.x, repeat.y * 0.5f)));
    if (kind == 3u) return 0.5f / length(repeat);
    return 0.5f / max(repeat.x, length(float2(repeat.x * 0.5f, repeat.y * 0.75f)));
}
// Whole rows with an odd number are shifted by `shift` tiles.
float LiberaTileShift(float row, float shift) { return row - floor(row * 0.5f) * 2.0f >= 0.5f ? shift : 0.0f; }

// (distance to the edge: 0 at the edge, 1 in the middle; the tile's random value; its middle in UV, not wrapped).
// shift: how far every second row of bricks is moved, in bricks. turned: the rows run upwards.
float4 LiberaTiles(float2 uv, uint kind, float2 repeat, uint seed, float shift, bool turned)
{
    float2 p = (turned ? float2(uv.y, uv.x) : uv) * repeat;
    float2 middle = float2(0.0f, 0.0f);
    float2 cell = float2(0.0f, 0.0f);
    float2 period = float2(repeat.x * 2.0f, repeat.y);
    float edge = 0.0f;
    if (kind == 1u)
    {
        float row = floor(p.y);
        float moved = LiberaTileShift(row, shift);
        float column = floor(p.x - moved);
        middle = float2(column + moved + 0.5f, row + 0.5f);
        cell = float2(column * 2.0f, row);
        float2 away = float2(abs(p.x - middle.x), abs(p.y - middle.y));
        edge = min((0.5f - away.x) / repeat.x, (0.5f - away.y) / repeat.y);
    }
    else if (kind == 2u)
    {
        float row = floor(p.y);
        float up = p.y - row;
        float moved = LiberaTileShift(row, 0.5f);
        float skewed = p.x - moved - up * 0.5f;
        float column = floor(skewed);
        float right = skewed - column;
        // The three edges as parts of the tile's height above each of them.
        bool down = right + up >= 1.0f;
        float3 heights = down ? float3(1.0f - up, 1.0f - right, right + up - 1.0f) : float3(up, right, 1.0f - right - up);
        float slope = length(float2(repeat.x, repeat.y * 0.5f));
        edge = min(heights.x / repeat.y, min(heights.y, heights.z) / slope);
        // The place that is equally far from all three edges.
        float above = LiberaTileRadius(kind, repeat) * repeat.y;
        middle = float2(column + moved + (down ? 1.0f : 0.5f), row + (down ? 1.0f - above : above));
        cell = float2(column * 2.0f + (down ? 1.0f : 0.0f), row);
    }
    else if (kind == 3u)
    {
        float a = floor(p.x + p.y + 0.5f);
        float b = floor(p.x - p.y + 0.5f);
        middle = float2((a + b) * 0.5f, (a - b) * 0.5f);
        cell = middle * 2.0f;
        period.y = repeat.y * 2.0f;
        float2 away = float2(abs(p.x - middle.x), abs(p.y - middle.y));
        edge = (0.5f - away.x - away.y) / length(repeat);
    }
    else
    {
        // The nearer of the nearest middles in the two rows around the place.
        float low = floor(p.y);
        float lowMoved = LiberaTileShift(low, 0.5f);
        float highMoved = 0.5f - lowMoved;
        float2 lower = float2(floor(p.x - lowMoved + 0.5f) + lowMoved, low);
        float2 upper = float2(floor(p.x - highMoved + 0.5f) + highMoved, low + 1.0f);
        float2 toLower = p - lower;
        float2 toUpper = p - upper;
        bool first = toLower.x * toLower.x + toLower.y * toLower.y * 0.75f <= toUpper.x * toUpper.x + toUpper.y * toUpper.y * 0.75f;
        middle = first ? lower : upper;
        cell = float2(middle.x * 2.0f, middle.y);
        float2 away = float2(abs(p.x - middle.x), abs(p.y - middle.y));
        edge = min((0.5f - away.x) / repeat.x, (0.5f - away.x * 0.5f - away.y * 0.75f) / length(float2(repeat.x * 0.5f, repeat.y * 0.75f)));
    }
    float value = LiberaNoiseUnit(LiberaNoiseHash(cell, period, seed ^ 0x68bc21ebu));
    middle = middle / repeat;
    if (turned) middle = float2(middle.y, middle.x);
    return float4(saturate(edge / LiberaTileRadius(kind, repeat)), value, middle.x, middle.y);
}

// A polygon, or a star whose corners between the tips lie at `dent` of its size. (distance to the edge: 1 in the middle, 0 at the
// edge, negative outside; how long 1 is, in UV; 0; 0). size: from the middle to a corner. A polygon stands on a flat side, whatever
// the number of its corners; a star has a tip above. turn: in radians, clockwise. roundness 0 to 1: at 1 the shape is a circle.
float4 LiberaShape(float2 uv, bool star, float2 middle, float size, float turn, float corners, float dent, float roundness)
{
    float2 p = uv - middle;
    float halfSide = 3.14159265f / corners;
    float angle = LiberaMathAtan2(p.x, -p.y) - turn - (star ? 0.0f : 3.14159265f + halfSide);
    // Every half side is the same one, mirrored and turned.
    angle = abs(angle - floor(angle / (halfSide * 2.0f) + 0.5f) * halfSide * 2.0f);
    float2 place = float2(LiberaMathCos(angle), LiberaMathSin(angle)) * length(p);
    float2 tip = float2(size, 0.0f);
    float2 between = float2(LiberaMathCos(halfSide), LiberaMathSin(halfSide)) * (star ? size * dent : size * LiberaMathCos(halfSide));
    float2 side = between - tip;
    float straight = tip.x * between.y / length(side);
    // A smaller shape with a round border around it. The straight sides stay where they were.
    tip = tip * (1.0f - roundness);
    side = side * (1.0f - roundness);
    float border = roundness * straight;
    float squared = dot(side, side);
    float2 from = place - tip;
    float away = length(from - side * saturate(dot(from, side) / squared));
    if (side.x * from.y - side.y * from.x < 0.0f) away = -away;
    float deepest = length(tip + side * saturate(-dot(tip, side) / squared)) + border;
    return float4((away + border) / deepest, deepest, 0.0f, 0.0f);
}

// The edge of a tile or shape as a line or a filled area, 0 to 1. what: 0 to 3 the lines of that kind of tiles, 4 the outline of a
// shape, 5 a filled shape, 6 the lines of a sphere's cells (repeat.x: the cells around it). row is the result of LiberaTiles or LiberaShape. width and softness are in its distance. A line that is thinner than
// a pixel gets weaker instead of flickering, and tiles smaller than a pixel become their mean.
float LiberaEdge(uint what, float4 row, float2 repeat, float width, float softness, float2 pixelSize)
{
    bool tiled = what < 4u || what == 6u;
    float unit = what < 4u ? LiberaTileRadius(what, repeat) : max(row.y, 0.000001f);
    if (what == 6u)
    {
        // In radians: half the way between two middles, and how much of the sphere a pixel is at the middle of this cell.
        unit = 2.7678718f / repeat.x;
        pixelSize = float2(pixelSize.x * 6.28318531f * LiberaMathSin(3.14159265f * row.w), pixelSize.y * 3.14159265f);
    }
    float pixel = max(max(pixelSize.x, pixelSize.y) / unit, 0.000001f);
    if (what == 5u)
    {
        float t = saturate((row.x + pixel * 0.5f) / (pixel + softness));
        return saturate(t * t * (3.0f - 2.0f * t));
    }
    float low = max(width - pixel * 0.5f, 0.0f);
    float high = width + pixel * 0.5f + softness;
    float s = saturate((abs(row.x) - low) / (high - low));
    float result = (1.0f - s * s * (3.0f - 2.0f * s)) * saturate((width * 2.0f + softness) / pixel);
    if (tiled && pixel > 0.5f)
    {
        float inside = 1.0f - saturate(width + softness * 0.5f);
        result = lerp(result, 1.0f - inside * inside, saturate(pixel - 0.5f));
    }
    return saturate(result);
}

// (angle around the middle as a part of a whole turn, 0 up and clockwise; distance from the middle times scale).
float2 LiberaPolar(float2 uv, float2 middle, float turn, float scale)
{
    float2 p = uv - middle;
    float part = (p.x == 0.0f && p.y == 0.0f ? 0.0f : LiberaMathAtan2(p.x, -p.y)) * 0.159154943f - turn;
    return float2(part - floor(part), length(p) * scale);
}

// ---- A sphere, whose UV goes once around it (u) and from the lower pole to the upper one (v), as the Sphere of a Procedural Model has it.

// The arc sine of one weight of a face, times the sine of the angle between two corners.
float LiberaSphereArc(float weight)
{
    float x = saturate(weight * 0.894427191f);
    return LiberaMathAtan2(x, sqrt(max(1.0f - x * x, 0.0f)));
}
// Hexagons on a sphere: the places nearest to the points of a triangle grid on an icosahedron, one of whose 12 corners is at
// each pole. The cells at the corners have five sides, as no sphere has hexagons alone. parts: how many cells an edge of the icosahedron
// has; there are 5 * parts cells around the middle and 10 * parts * parts + 2 in all. The result is as that of LiberaTiles, with the
// middle in UV and near the place, also over the seam. The sphere is folded to a tenth: half of one of the five sectors, above the equator.
float4 LiberaSphereTiles(float2 uv, float parts, uint seed)
{
    float height = -LiberaMathCos(3.14159265f * saturate(uv.y));
    float reach = sqrt(max(1.0f - height * height, 0.0f));
    // The lower half is the upper one, mirrored and turned by half a sector.
    bool low = height < 0.0f;
    float around = uv.x - floor(uv.x) + (low ? 0.1f : 0.0f);
    float sector = floor(around * 5.0f);
    float inside = around * 5.0f - sector - 0.5f;
    float side = inside < 0.0f ? -1.0f : 1.0f;
    float turn = abs(inside) * 1.25663706f;
    float3 place = float3(reach * LiberaMathCos(turn), abs(height), reach * LiberaMathSin(turn));
    // The face, and the weights of its three corners: that at the pole, the two between the equator and the pole, two below the equator.
    float3 weights = float3(place.y - 0.618033989f * place.x, 0.690983006f * place.x - 0.951056516f * place.z, 0.690983006f * place.x + 0.951056516f * place.z);
    float3 first = float3(0.0f, 1.0f, 0.0f);
    float3 second = float3(0.723606798f, 0.447213595f, -0.525731112f);
    float3 third = float3(0.723606798f, 0.447213595f, 0.525731112f);
    bool cap = weights.x >= 0.0f;
    bool pointsUp = false;
    if (!cap)
    {
        float both = 0.309016994f * place.x + 0.618033989f * place.y;
        weights = float3(both - 0.951056516f * place.z, both + 0.951056516f * place.z, 0.618033989f * place.x - place.y);
        pointsUp = weights.x < 0.0f;
        first = second;
        second = third;
        third = float3(0.894427191f, -0.447213595f, 0.0f);
        if (pointsUp)
        {
            weights = float3(0.5f * place.x + place.y + 0.363271264f * place.z, 0.809016994f * place.x - 0.618033989f * place.y - 0.587785252f * place.z,
                0.951056516f * place.z - 0.309016994f * place.x - 0.618033989f * place.y);
            first = second;
            second = third;
            third = float3(0.276393202f, -0.447213595f, 0.850650808f);
        }
    }
    // Arcs instead of straight lengths: the cells are nearly of one size.
    weights = float3(LiberaSphereArc(weights.x), LiberaSphereArc(weights.y), LiberaSphereArc(weights.z));
    weights = weights * (parts / (weights.x + weights.y + weights.z));
    // The nearest point of the grid: whole numbers whose sum is parts. The one that was rounded most makes up the sum.
    float3 whole = floor(weights + 0.5f);
    float3 rounded = abs(whole - weights);
    float left = parts - whole.x - whole.y - whole.z;
    if (rounded.x >= rounded.y && rounded.x >= rounded.z) whole.x = whole.x + left;
    else if (rounded.y >= rounded.z) whole.y = whole.y + left;
    else whole.z = whole.z + left;
    float3 off = weights - whole;
    float edge = 1.0f - max(abs(off.x - off.y), max(abs(off.y - off.z), abs(off.z - off.x)));
    // A whole number for each cell, the same from every face that has a part of it: the ring from the pole, and the place in the
    // ring in half cells.
    float ring = cap ? parts - whole.x : parts + whole.z + (pointsUp ? whole.y : 0.0f);
    float width = cap ? ring : parts;
    float beside = cap ? whole.z - whole.y : pointsUp ? whole.x + 2.0f * whole.z : whole.y - whole.x;
    float column = (2.0f * sector + 1.0f) * width + side * beside - (low ? width : 0.0f);
    float period = max(10.0f * width, 1.0f);
    column = column - floor(column / period) * period;
    if (low) ring = 3.0f * parts - ring;
    float value = LiberaNoiseUnit(LiberaNoiseHash(float2(column, ring), float2(10.0f * parts, 4.0f * parts), seed ^ 0x68bc21ebu));
    // The middle: the arcs of the grid's point back to a direction.
    float3 arcs = whole * (1.10714872f / parts);
    float3 middle = first * LiberaMathSin(arcs.x) + second * LiberaMathSin(arcs.y) + third * LiberaMathSin(arcs.z);
    float outward = length(float2(middle.x, middle.z));
    float middleU = (sector + 0.5f) * 0.2f - (low ? 0.1f : 0.0f);
    if (outward > 0.00001f) middleU = middleU + side * LiberaMathAtan2(middle.z, middle.x) * 0.159154943f;
    float middleV = LiberaMathAtan2(outward, -middle.y) * 0.318309886f;
    if (low) middleV = 1.0f - middleV;
    middleU = middleU - floor(middleU - uv.x + 0.5f);
    return float4(saturate(edge), value, middleU, middleV);
}

// What LiberaPolar is on a plane, along the surface of the sphere: (angle around the middle; distance from it, where 1 is the
// opposite side, times scale), or `asPlace` the place itself with the middle at 0.5f, x along u and y along v.
float2 LiberaSpherePolar(float2 uv, float2 middle, float turn, float scale, bool asPlace)
{
    float a = 3.14159265f * saturate(uv.y);
    float b = 3.14159265f * saturate(middle.y);
    float around = 6.28318531f * (uv.x - middle.x);
    float reachA = LiberaMathSin(a);
    float reachB = LiberaMathSin(b);
    float heightA = LiberaMathCos(a);
    float heightB = LiberaMathCos(b);
    float ahead = LiberaMathCos(around);
    float2 to = float2(reachA * LiberaMathSin(around), reachA * heightB * ahead - heightA * reachB);
    float sideways = length(to);
    float away = LiberaMathAtan2(sideways, heightA * heightB + reachA * reachB * ahead) * 0.318309886f * scale;
    if (asPlace) return to * (away / max(sideways, 0.0000001f)) + 0.5f;
    float part = (sideways == 0.0f ? 0.0f : LiberaMathAtan2(to.x, -to.y)) * 0.159154943f - turn;
    return float2(part - floor(part), away);
}

// ==== Procedural/PixelOperations.generated.lsl
// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
// The steps of a picture (LbPixelOperations.generated.h): `op` of a step. The numbers stand in packages; those below 1000 are the GPU's instructions.
#define LIBERA_STEP_ADD 3u
#define LIBERA_STEP_SUBTRACT 4u
#define LIBERA_STEP_MULTIPLY 5u
#define LIBERA_STEP_DIVIDE 6u
#define LIBERA_STEP_SIN 7u
#define LIBERA_STEP_COS 8u
#define LIBERA_STEP_CLAMP 9u
#define LIBERA_STEP_MIN 10u
#define LIBERA_STEP_MAX 11u
#define LIBERA_STEP_ABS 19u
#define LIBERA_STEP_FLOOR 20u
#define LIBERA_STEP_CEIL 21u
#define LIBERA_STEP_ROUND 22u
#define LIBERA_STEP_FRAC 23u
#define LIBERA_STEP_MOD 24u
#define LIBERA_STEP_SIGN 25u
#define LIBERA_STEP_POW 26u
#define LIBERA_STEP_SQRT 27u
#define LIBERA_STEP_EXP 28u
#define LIBERA_STEP_LOG 29u
#define LIBERA_STEP_LERP 30u
#define LIBERA_STEP_SMOOTHSTEP 31u
#define LIBERA_STEP_SATURATE 36u
#define LIBERA_STEP_GREATER_THAN 42u
#define LIBERA_STEP_LESS_THAN 43u
#define LIBERA_STEP_MULTIPLY_ADD 1000u
#define LIBERA_STEP_MULTIPLY_DIFFERENCE 1001u
#define LIBERA_STEP_PRODUCT3 1002u
#define LIBERA_STEP_PRODUCT4 1003u
#define LIBERA_STEP_SUM 1004u
#define LIBERA_STEP_MAXIMUM 1005u
#define LIBERA_STEP_POWER_POSITIVE 1006u
#define LIBERA_STEP_PIXEL_SIZE 1024u
#define LIBERA_STEP_TIME 1025u
#define LIBERA_STEP_TRANSFORM_UV 1026u
#define LIBERA_STEP_MOVE_UV 1027u
#define LIBERA_STEP_SCROLL_UV 1028u
#define LIBERA_STEP_FLIPBOOK_UV 1029u
#define LIBERA_STEP_LINEAR 1030u
#define LIBERA_STEP_RADIAL 1031u
#define LIBERA_STEP_RING 1032u
#define LIBERA_STEP_STRIPES 1033u
#define LIBERA_STEP_CHECKER 1034u
#define LIBERA_STEP_NOISE 1035u
#define LIBERA_STEP_CURL 1036u
#define LIBERA_STEP_DISTORTION_RING 1037u
#define LIBERA_STEP_TEXTURE_SAMPLE 1038u
#define LIBERA_STEP_COLOR_RAMP 1039u
#define LIBERA_STEP_CURVE_LUT 1040u
#define LIBERA_STEP_SWIZZLE 1041u
#define LIBERA_STEP_COMPOSE 1042u
#define LIBERA_STEP_ALPHA_MASK 1043u
#define LIBERA_STEP_NORMAL_FROM_HEIGHTS 1044u
#define LIBERA_STEP_OUTPUT_CHANNELS 1045u
#define LIBERA_STEP_PARTICLE 1046u
#define LIBERA_STEP_PARTICLE_PARAM 1047u
#define LIBERA_STEP_SPRITE_FLIPBOOK 1048u
#define LIBERA_STEP_SPRITE_FLIPBOOK_UV 1049u
#define LIBERA_STEP_SPRITE_TIME 1050u
#define LIBERA_STEP_DEPTH_FADE 1051u
#define LIBERA_STEP_CAMERA_FADE 1052u
#define LIBERA_STEP_TILES 1053u
#define LIBERA_STEP_SHAPE 1054u
#define LIBERA_STEP_EDGE 1055u
#define LIBERA_STEP_POLAR_UV 1056u
#define LIBERA_STEP_EXPOSURE_COMPENSATION 1057u
#define LIBERA_STEP_LINES 1058u
#define LIBERA_STEP_FRESNEL 1059u
#define LIBERA_STEP_SURFACE_NORMAL 1060u
#define LIBERA_STEP_BEND_NORMAL 1061u

// ==== Procedural/PixelInterpreter.lsl
// Trusted interpreter of a pixel program (docs/design/procedural-textures-2.md section 4). The rows of the program are data:
// this file contains no graph-supplied shader code. The form of the rows, and what every operation reads, is written down in
// Core/include/liberafx/engine/Procedural/LbPixelProgram.h; Core checks a program before any engine sees it.
// Core runs this same text as C++ (Core/Source/Procedural/LbPixelShader.generated.inl, written by PixelShaderCpp.cmake), so
// float literals have a digit on both sides of the point here.
// The formulas that it shares with the CPU VM and the GPU VM (LiberaFormula..., #395) are those of Core/Shared/Vm/Formulas.lsl.
// Needs GpuShared/LiberaMath.lsl, GpuShared/VmFormulas.generated.lsl, Distortion/Distortion.lsl, Exposure/Exposure.lsl, PixelNoise.lsl and PixelTiles.lsl.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS
LIBERA_INSERT(registers)
// What the engine multiplies this view's light by (#284). An engine's material defines it before; 1: no exposure.
#ifndef LIBERA_EXPOSURE
#define LIBERA_EXPOSURE 1.0f
#endif

struct ParticleMaterialValues
{
    float4 standard;
    float4 color;
    float4 custom0;
    float4 custom1;
    float4 custom2;
    float4 custom3;
    float index;
    // The sprite renderer's flipbook (sprite-materials.md channels 4-15): the current and next cell rects and
    // (blend, frame position, frame count, phase). Zero without sprite data: a cell is then the whole texture.
    float4 spriteCurrent;
    float4 spriteNext;
    float4 spriteTime;
    // The scene around the pixel (soft-particles.md), in metres: x how far the scene's depth lies behind the pixel
    // along the view axis, y the pixel's distance from the camera. 65504 (far) where unknown: nothing fades.
    // z is -1 where the material sees U from 0 to 1 in every repeat: a ribbon with Tile or Tile (World).
    float4 view;
    // The draw's LOD transition in this view (quality-lod.md 8.2f.9), as engines store it: 1 - fade, 1 - progress,
    // direction. Zero (nothing set) reads fully shown.
    float4 lodFade;
    // The surface at the pixel, for Fresnel (#410): its normal and the way to the camera (the view axis of an orthographic
    // one), both in one space and of any length. Zero: no surface, which counts as one that faces the camera.
    float3 normal;
    float3 toward;
    // For Surface Normal and the Normal slot (#490): LIBERA's axes of the world (X right, Y up, Z forward) in the space of `normal`. Zero: no surface.
    float3 axisX;
    float3 axisY;
    float3 axisZ;
    float3 cameraX; // the same of the camera that draws: right and up in the picture, and towards the viewer
    float3 cameraY;
    float3 cameraZ;
    float3 acrossX; // how the position changes to the next pixel in the two directions of the screen (ddx, ddy), in the space of `normal`
    float3 acrossY;
#ifdef LIBERA_INSTANCE_WORDS
    // Unreal's GPU sprites (#340): the instance's custom data holds the named rows of its particle. In groups of four floats, where
    // word 0 of the particle would be, and the words up to the last one held. No words: the attributes come from custom0 to custom3
    // and the extra texture.
    uint wordOffset;
    uint wordCount;
#endif
};
float ParticleCustomDecodeBits(uint bits, uint kind)
{
    if(kind==1u) return float(asint(bits));
    if(kind==2u) return float(bits);
    if(kind==3u) return bits!=0u?1.0f:0.0f;
    return asfloat(bits);
}
float ParticleCustomDecode(float raw, uint kind) { return ParticleCustomDecodeBits(asuint(raw),kind); }
float ParticleMaterialBuiltinCustom(ParticleMaterialValues particle, uint channel)
{
    if(channel>=16u) return 0.0f;
    float4 lanes=channel<4u?particle.custom0:channel<8u?particle.custom1:channel<12u?particle.custom2:particle.custom3;
    return lanes[channel%4u];
}
LIBERA_INSERT(customRead)
LIBERA_INSERT(spriteCell)
float ParticleMaterialLane(ParticleMaterialValues particle, uint channel, uint kind LIBERA_CONTEXT_PARAMS)
{
    if(channel<4u) return particle.standard[channel];
    if(channel<8u) return particle.color[channel-4u];
    return LIBERA_PARTICLE_CUSTOM_READ(particle,channel-8u,kind);
}
LIBERA_INSERT(pixelTexture)
float4 ParticleMaterialStandard(float age, float life, float seed)
{
    return float4(life>0.0f?saturate(age/life):0.0f,age,life,seed);
}

// ---- The surface
// The surface's normal in the space of `particle`, of length 1, on the side that is seen; 0 without a surface. The engines turn the normal of a
// back face by different rules, so the side comes from the plane of the triangle and not from the engine.
float3 PixelSeenNormal(ParticleMaterialValues particle)
{
    float3 plane = cross(particle.acrossX, particle.acrossY);
    // No plane outside a pixel shader: then the side is that of the camera.
    float side = dot(plane, plane) > 0.0f ? dot(plane, particle.toward) * dot(plane, particle.normal) : dot(particle.toward, particle.normal);
    float size = dot(particle.normal, particle.normal);
    return size > 0.0f ? particle.normal * ((side < 0.0f ? -1.0f : 1.0f) / sqrt(size)) : float3(0.0f, 0.0f, 0.0f);
}
// A direction in LIBERA's axes of the world, in the space of `particle`.
float3 PixelFromWorld(ParticleMaterialValues particle, float3 value)
{
    return particle.axisX * value.x + particle.axisY * value.y + particle.axisZ * value.z;
}
float3 PixelLengthOne(float3 value)
{
    float size = dot(value, value);
    return size > 0.0f ? value / sqrt(size) : float3(0.0f, 0.0f, 0.0f);
}
// The normal of the material (#490): what its Normal slot says, in LIBERA's axes of the world. slope: how the UV changes to the next pixel, x and y
// in one direction of the screen, z and w in the other, as acrossX and acrossY do for the place. All turns between spaces are here.
float4 PixelBendNormal(ParticleMaterialValues particle, float3 value, bool world, float4 slope)
{
    float3 surface = PixelSeenNormal(particle);
    float3 bent = surface;
    if (world) bent = PixelLengthOne(PixelFromWorld(particle, value));
    else
    {
        // The ways along U and along V on the surface. Whichever way the screen, the UV or the owner is turned round is in both changes, so it is
        // taken out here. Without a UV there is no way, and the surface stays as it is.
        float area = slope.x * slope.w - slope.y * slope.z;
        float turned = area > 0.0f ? 1.0f : (area < 0.0f ? -1.0f : 0.0f);
        float3 alongU = (particle.acrossX * slope.w - particle.acrossY * slope.y) * turned;
        float3 alongV = (particle.acrossY * slope.x - particle.acrossX * slope.z) * turned;
        alongU = PixelLengthOne(alongU - surface * dot(surface, alongU));
        alongV = PixelLengthOne(alongV - surface * dot(surface, alongV));
        float3 picture = value * 2.0f - 1.0f;
        bent = PixelLengthOne(surface * picture.z + alongU * picture.x + alongV * picture.y);
    }
    // A normal that points away from the camera cannot be seen: it stops at the rim.
    float away = dot(bent, particle.toward);
    if (away < 0.0f) bent = PixelLengthOne(bent - particle.toward * (away / dot(particle.toward, particle.toward)));
    if (dot(bent, bent) <= 0.0f) bent = surface;
    return float4(dot(bent, particle.axisX), dot(bent, particle.axisY), dot(bent, particle.axisZ), 1.0f);
}
// In LIBERA's axes of the world, or in those of the camera that draws. bent: the normal of the material, or 0 for the surface's own.
float4 PixelSurfaceNormal(ParticleMaterialValues particle, float3 bent, bool camera)
{
    float3 normal = dot(bent, bent) > 0.0f ? PixelFromWorld(particle, bent) : PixelSeenNormal(particle);
    if (camera) return float4(dot(normal, particle.cameraX), dot(normal, particle.cameraY), dot(normal, particle.cameraZ), 1.0f);
    return float4(dot(normal, particle.axisX), dot(normal, particle.axisY), dot(normal, particle.axisZ), 1.0f);
}
// 0 where the surface faces the camera and 1 at its rim; both sides of a surface give the same (#410).
float PixelFresnel(float3 normal, float3 toward, float exponent, bool middle)
{
    float size = dot(normal, normal) * dot(toward, toward);
    float rim = size > 0.0f ? saturate(1.0f - abs(dot(normal, toward)) / sqrt(size)) : 0.0f;
    rim = rim > 0.0f ? LiberaMathPow(rim, max(exponent, 0.01f)) : 0.0f;
    return middle ? 1.0f - rim : rim;
}

// ---- Lanes and values
bool PixelFinite(float4 value)
{
    uint4 bits = asuint(value);
    return (bits.x & 0x7f800000u) != 0x7f800000u && (bits.y & 0x7f800000u) != 0x7f800000u &&
        (bits.z & 0x7f800000u) != 0x7f800000u && (bits.w & 0x7f800000u) != 0x7f800000u;
}
// Lanes are read and written with selects: D3D11 cannot write a dynamic vector component inside a loop.
float PixelLane(float4 v, uint lane) { return lane == 0u ? v.x : lane == 1u ? v.y : lane == 2u ? v.z : v.w; }
float4 PixelWithLane(float4 v, uint lane, float value)
{
    return float4(lane == 0u ? value : v.x, lane == 1u ? value : v.y, lane == 2u ? value : v.z, lane == 3u ? value : v.w);
}
float PixelSmooth(float lo, float hi, float value)
{
    return hi == lo ? (value >= hi ? 1.0f : 0.0f) : LiberaFormulaSmoothstep(value, lo, hi);
}
float2 PixelDirection(float degrees)
{
    float angle = degrees * 0.0174532925199433f;
    return float2(LiberaMathCos(angle), LiberaMathSin(angle));
}

// The one-number forms of the shared operation table (GpuShared/GpuSupport.lsl has the same rules): a value that has no
// answer is 0. One call site runs them lane by lane.
float PixelScalar(uint op, float a, float b, float c)
{
    // Power of a positive base, in one step with its limit.
    if (op == LIBERA_STEP_POWER_POSITIVE)
    {
        a = max(a, 0.000001f);
        op = LIBERA_STEP_POW;
    }
    if (op == LIBERA_STEP_DIVIDE) return b == 0.0f ? 0.0f : LiberaFormulaDiv(a, b);
    if (op == LIBERA_STEP_SIN) return LiberaFormulaSin(a);
    if (op == LIBERA_STEP_COS) return LiberaFormulaCos(a);
    if (op == LIBERA_STEP_ROUND) return LiberaFormulaRound(a);
    if (op == LIBERA_STEP_MOD) return b == 0.0f ? 0.0f : LiberaFormulaMod(a, b);
    if (op == LIBERA_STEP_SIGN) return LiberaFormulaSign(a);
    if (op == LIBERA_STEP_POW) return LiberaFormulaPow(a, b);
    if (op == LIBERA_STEP_SQRT) return a > 0.0f ? LiberaFormulaSqrt(a) : 0.0f;
    if (op == LIBERA_STEP_EXP) return LiberaFormulaExp(a);
    if (op == LIBERA_STEP_LOG) return LiberaFormulaLog(a);
    if (op == LIBERA_STEP_SMOOTHSTEP) return a == b ? 0.0f : LiberaFormulaSmoothstep(c, a, b);
    if (op == LIBERA_STEP_GREATER_THAN) return a > b ? 1.0f : 0.0f;
    return a < b ? 1.0f : 0.0f; // LIBERA_STEP_LESS_THAN
}
// What a step writes is limited to the range of half-float storage.
float4 PixelLimit(float4 v) { return clamp(v, LIBERA_SPLAT4(-65504.0f), LIBERA_SPLAT4(65504.0f)); }
float4 PixelMaths(uint op, float4 a, float4 b, float4 c, float4 d)
{
    if (op == LIBERA_STEP_ADD) return a + b;
    if (op == LIBERA_STEP_SUBTRACT) return a - b;
    if (op == LIBERA_STEP_MULTIPLY) return a * b;
    if (op == LIBERA_STEP_CLAMP) return min(max(a, b), c);
    if (op == LIBERA_STEP_MIN) return min(a, b);
    if (op == LIBERA_STEP_MAX) return max(a, b);
    if (op == LIBERA_STEP_ABS) return abs(a);
    if (op == LIBERA_STEP_FLOOR) return floor(a);
    if (op == LIBERA_STEP_CEIL) return ceil(a);
    if (op == LIBERA_STEP_FRAC) return a - floor(a);
    if (op == LIBERA_STEP_LERP) return float4(LiberaFormulaLerp(a.x, b.x, c.x), LiberaFormulaLerp(a.y, b.y, c.y), LiberaFormulaLerp(a.z, b.z, c.z), LiberaFormulaLerp(a.w, b.w, c.w));
    if (op == LIBERA_STEP_SATURATE) return saturate(a);
    // Several steps in one (#357): the compiler makes them, no card has them. The inner limits are those of the separate steps,
    // so the result has the same bits.
    if (op == LIBERA_STEP_MULTIPLY_ADD) return PixelLimit(a * b) + c;
    if (op == LIBERA_STEP_MULTIPLY_DIFFERENCE) return a * PixelLimit(b - c);
    if (op == LIBERA_STEP_PRODUCT3) return PixelLimit(a * b) * c;
    if (op == LIBERA_STEP_PRODUCT4) return PixelLimit(PixelLimit(a * b) * c) * d;
    if (op == LIBERA_STEP_SUM) return PixelLimit(PixelLimit(a + b) + c) + d;
    if (op == LIBERA_STEP_MAXIMUM) return max(max(a, b), max(c, d));
    float4 r = float4(0.0f, 0.0f, 0.0f, 0.0f);
    for (uint lane = 0u; lane < 4u; ++lane)
    {
        float value = PixelScalar(op, PixelLane(a, lane), PixelLane(b, lane), PixelLane(c, lane));
        // A lane without an answer leaves the others.
        r = PixelWithLane(r, lane, LiberaMathFinite(value) ? value : 0.0f);
    }
    return r;
}

// ---- Rows and tables
float4 PixelRow(uint row LIBERA_CONTEXT_PARAMS) { return LIBERA_LOAD(Rows, row); }
// The constant row that an input names; an input that is not there is 0.
float4 PixelConstant(int source, uint firstConstant LIBERA_CONTEXT_PARAMS)
{
    if (source >= 0) return float4(0.0f, 0.0f, 0.0f, 0.0f);
    return PixelRow(firstConstant + uint(-1 - source) LIBERA_CONTEXT_ARGS);
}

// Any number of keys in order of their positions. mode 0 linear, 1 smooth, 2 step. Of keys at one place the last counts.
float4 PixelColorRamp(float position, uint table, uint mode LIBERA_CONTEXT_PARAMS)
{
    uint keys = uint(PixelRow(table LIBERA_CONTEXT_ARGS).x);
    uint positions = (keys + 3u) / 4u;
    uint passed = 0u;
    float before = 0.0f;
    float after = 0.0f;
    bool ended = false;
    for (uint i = 0u; i < positions; ++i)
    {
        if (!ended)
        {
            float4 four = PixelRow(table + 1u + i LIBERA_CONTEXT_ARGS);
            for (uint lane = 0u; lane < 4u; ++lane)
            {
                if (!ended && i * 4u + lane < keys)
                {
                    float key = PixelLane(four, lane);
                    if (key <= position)
                    {
                        before = key;
                        passed = passed + 1u;
                    }
                    else
                    {
                        after = key;
                        ended = true;
                    }
                }
            }
        }
    }
    uint colours = table + 1u + positions;
    float4 low = PixelRow(colours + (passed == 0u ? 0u : passed - 1u) LIBERA_CONTEXT_ARGS);
    if (passed == 0u || !ended || mode == 2u) return low;
    float t = (position - before) / (after - before);
    if (mode == 1u) t = t * t * (3.0f - 2.0f * t);
    return lerp(low, PixelRow(colours + passed LIBERA_CONTEXT_ARGS), t);
}

// One number through a curve table of #270 (docs/design/vm-speed.md): whole-number interpolation of 16-bit levels.
float PixelCurveAt(float position, float4 range, float4 levels, uint firstConstant LIBERA_CONTEXT_PARAMS)
{
    float last = (levels.x - 1.0f) * 256.0f;
    float q = (position - range.x) * range.y;
    if (levels.z >= 0.5f) q = q - floor(q / last) * last;
    q = q >= 0.0f ? q : 0.0f;
    q = q < last ? q : last;
    uint steps = uint(q);
    uint index = min(steps / 256u, uint(levels.x) - 2u);
    float fraction = float(steps - index * 256u);
    uint first = firstConstant + uint(levels.y);
    float4 row = PixelRow(first + index / 4u LIBERA_CONTEXT_ARGS);
    float low = PixelLane(row, index % 4u);
    if (index % 4u == 3u) row = PixelRow(first + (index + 1u) / 4u LIBERA_CONTEXT_ARGS);
    float high = PixelLane(row, (index + 1u) % 4u);
    if (low >= 65536.0f) // holds its value up to the next one
    {
        low = low - 65536.0f;
        if (fraction < 256.0f) fraction = 0.0f;
    }
    if (high >= 65536.0f) high = high - 65536.0f;
    return range.w + (low * (256.0f - fraction) + high * fraction) * range.z;
}
float4 PixelCurve(float4 a, uint table, uint firstConstant LIBERA_CONTEXT_PARAMS)
{
    float4 range = PixelRow(table LIBERA_CONTEXT_ARGS);
    float4 levels = PixelRow(table + 1u LIBERA_CONTEXT_ARGS);
    float4 result = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float value = 0.0f;
    float previous = 0.0f;
    for (uint lane = 0u; lane < 4u; ++lane)
    {
        float position = PixelLane(a, lane);
        // A pattern has one number in all lanes: read its levels once.
        if (lane == 0u || position != previous) value = PixelCurveAt(position, range, levels, firstConstant LIBERA_CONTEXT_ARGS);
        previous = position;
        result = PixelWithLane(result, lane, value);
    }
    return result;
}

// t (block, first lane, width, how it is read: 0 a Custom block, 1 linked channels, 2 nothing), sources, kinds.
float4 PixelParticleParam(ParticleMaterialValues particle, uint table LIBERA_CONTEXT_PARAMS)
{
    float4 how = PixelRow(table LIBERA_CONTEXT_ARGS);
    float4 sources = PixelRow(table + 1u LIBERA_CONTEXT_ARGS);
    float4 kinds = PixelRow(table + 2u LIBERA_CONTEXT_ARGS);
    float4 block = how.x < 0.5f ? particle.custom0 : how.x < 1.5f ? particle.custom1 : how.x < 2.5f ? particle.custom2 : particle.custom3;
    uint width = min(uint(how.z), 4u);
    float4 v = float4(0.0f, 0.0f, 0.0f, 0.0f);
    for (uint c = 0u; c < 4u; ++c)
    {
        if (how.w != 2.0f && (width == 1u || c < width))
        {
            uint component = width == 1u ? 0u : c;
            float value = 0.0f;
            if (how.w == 1.0f) value = ParticleMaterialLane(particle, uint(PixelLane(sources, component)), uint(PixelLane(kinds, component)) LIBERA_CONTEXT_ARGS);
            else value = PixelLane(block, min(uint(how.y) + component, 3u));
            v = PixelWithLane(v, c, value);
        }
    }
    return v;
}

// ---- The noises of PixelNoise.lsl, as the Noise and Curl operations read them
uint PixelNoiseSeed(float4 scale, float4 shape)
{
    uint seed = uint(clamp(scale.z, 0.0f, 65535.0f)) | (uint(clamp(scale.w, 0.0f, 65535.0f)) << 16u);
    // The extra seed, 0 to 1, is a particle's or an effect's own number; 0 leaves the seed.
    return seed ^ (uint(saturate(shape.w) * 65535.0f + 0.5f) * 0x9e3779b9u);
}
// A wired scale is rounded, so that every noise tiles (question 2 of the design).
float2 PixelNoiseScale(float4 scale) { return clamp(floor(scale.xy() + 0.5f), float2(1.0f, 1.0f), float2(4096.0f, 4096.0f)); }
float4 PixelNoise(float2 uv, uint kind, float4 scale, float4 shape, float4 waves)
{
    return LiberaNoise(uv, kind, PixelNoiseScale(scale), PixelNoiseSeed(scale, shape), uint(clamp(shape.z, 0.0f, 2.0f)),
        uint(clamp(shape.x, 1.0f, 16.0f)), clamp(shape.y, 0.0f, 1.0f),
        float3(waves.x * 0.0174532925199433f, waves.y, waves.z * 0.0174532925199433f));
}
// The flow around the hills of fBm: at right angles to its slope, per cell.
float4 PixelCurl(float2 uv, float4 scale, float4 shape)
{
    float2 period = PixelNoiseScale(scale);
    uint seed = PixelNoiseSeed(scale, shape);
    float4 around = float4(0.0f, 0.0f, 0.0f, 0.0f);
    for (uint i = 0u; i < 4u; ++i)
    {
        float2 offset = float2(i == 2u ? 0.015625f : i == 3u ? -0.015625f : 0.0f, i == 0u ? 0.015625f : i == 1u ? -0.015625f : 0.0f);
        around = PixelWithLane(around, i, LiberaNoiseOctaves(uv * period + offset, period, seed, uint(clamp(shape.x, 1.0f, 16.0f)),
            clamp(shape.y, 0.0f, 1.0f), 0u));
    }
    return float4((around.x - around.y) * 32.0f, (around.w - around.z) * 32.0f, 0.0f, 1.0f);
}

// ---- Distance to lines (#405), in a bake only: a material has no such operation, and its shader does not carry the code.
#ifdef LIBERA_PIXEL_BAKE
// The squared distance to a line from a to b, and where the nearest point is on it, 0 to 1.
float2 PixelLineNear(float2 p, float2 a, float2 b)
{
    float2 along = b - a;
    float2 from = p - a;
    float t = saturate(dot(from, along) / max(dot(along, along), 0.000000000001f));
    from = from - along * t;
    return float2(dot(from, from), t);
}
// Whether a ray to the right crosses the line. The lower end comes first, so two pieces that share an end agree to the bit: no gap between them.
bool PixelLineCrosses(float2 p, float2 a, float2 b)
{
    if ((a.y > p.y) == (b.y > p.y)) return false;
    float2 low = a.y < b.y ? a : b;
    float2 high = a.y < b.y ? b : a;
    return p.x < low.x + (p.y - low.y) * (high.x - low.x) / (high.y - low.y);
}
// A piece with round ends: the distance to its edge, positive inside, and where on the piece.
float2 PixelRoundPiece(float2 p, float2 a, float2 b, float radiusA, float radiusB)
{
    float2 along = b - a;
    float size = length(along);
    float narrower = radiusA - radiusB;
    float atA = radiusA - length(p - a);
    float atB = radiusB - length(p - b);
    // One end lies in the other one.
    if (size <= abs(narrower)) return narrower >= 0.0f ? float2(atA, 0.0f) : float2(atB, 1.0f);
    along = along / size;
    float2 from = p - a;
    float side = abs(from.x * along.y - from.y * along.x);
    float forward = dot(from, along);
    float lean = narrower / size;
    float straight = sqrt(1.0f - lean * lean);
    float place = (forward * straight - side * lean) / (straight * size);
    if (place <= 0.0f) return float2(atA, 0.0f);
    if (place >= 1.0f) return float2(atB, 1.0f);
    return float2(radiusA - side * straight - forward * lean, place);
}
// The four distances at a place. table: PixelOperation::Lines in LbPixelProgram.h. isRound: its ends and corners.
float4 PixelLines(float2 uv, uint table, bool isRound LIBERA_CONTEXT_PARAMS)
{
    float4 head = PixelRow(table LIBERA_CONTEXT_ARGS);
    uint cells = uint(head.x);
    float reach = head.y;
    // Beside the picture: from its border on, the distance grows as the way to it does.
    float2 p = clamp(uv, float2(0.0f, 0.0f), float2(1.0f, 1.0f));
    float beside = length(uv - p);
    float2 place = clamp(floor(p * head.x), float2(0.0f, 0.0f), float2(head.x - 1.0f, head.x - 1.0f));
    uint cell = uint(place.y) * cells + uint(place.x);
    float4 two = PixelRow(table + 1u + cell / 2u LIBERA_CONTEXT_ARGS);
    uint first = uint(cell % 2u == 0u ? two.x : two.z);
    uint count = uint(cell % 2u == 0u ? two.y : two.w);
    uint entries = table + 1u + (cells * cells + 1u) / 2u;
    uint pieces = entries + (uint(head.w) + 3u) / 4u;
    float4 result = LIBERA_SPLAT4(-reach);
    float4 four = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float inner = 65504.0f;
    float outer = 65504.0f;
    bool within = false;
    for (uint i = 0u; i < count; ++i)
    {
        uint at = first + i;
        if (i == 0u || at % 4u == 0u) four = PixelRow(entries + at / 4u LIBERA_CONTEXT_ARGS);
        uint entry = uint(PixelLane(four, at % 4u));
        uint piece = pieces + entry / 2u * 3u;
        float4 left = PixelRow(piece LIBERA_CONTEXT_ARGS);
        float4 right = PixelRow(piece + 1u LIBERA_CONTEXT_ARGS);
        float4 how = PixelRow(piece + 2u LIBERA_CONTEXT_ARGS);
        float value = -reach;
        bool ready = true;
        if (isRound)
        {
            float2 edge = PixelRoundPiece(p, left.xy(), left.zw(), right.x, right.y);
            value = edge.x < 0.0f ? edge.x * lerp(how.x, how.y, edge.y) : edge.x;
        }
        else
        {
            // Both sides, and an end only where the strip is open. A strip is one shape: its pieces are put together first. 4: no side is an edge (a tight corner).
            uint ends = uint(how.z);
            for (uint side = 0u; side < 4u; ++side)
            {
                if (side < 2u ? (ends & 4u) == 0u : (ends & (side == 2u ? 1u : 2u)) != 0u)
                {
                    float2 a = side == 0u ? left.xy() : side == 1u ? right.xy() : side == 2u ? left.xy() : left.zw();
                    float2 b = side == 0u ? left.zw() : side == 1u ? right.zw() : side == 2u ? right.xy() : right.zw();
                    float2 nearest = PixelLineNear(p, a, b);
                    float fall = side == 2u ? how.x : side == 3u ? how.y : lerp(how.x, how.y, nearest.y);
                    inner = min(inner, nearest.x);
                    outer = min(outer, nearest.x * fall * fall);
                }
            }
            bool odd = PixelLineCrosses(p, left.xy(), left.zw()) != PixelLineCrosses(p, right.xy(), right.zw());
            bool across = PixelLineCrosses(p, left.xy(), right.xy()) != PixelLineCrosses(p, left.zw(), right.zw());
            within = within || odd != across;
            ready = entry % 2u == 1u;
            if (ready)
            {
                value = within ? sqrt(inner) : -sqrt(outer);
                inner = 65504.0f;
                outer = 65504.0f;
                within = false;
            }
        }
        if (ready)
        {
            uint set = uint(how.w);
            result = PixelWithLane(result, set, max(PixelLane(result, set), value));
        }
    }
    return clamp(result - beside, LIBERA_SPLAT4(-reach), LIBERA_SPLAT4(reach));
}
#endif

// ---- Pictures of the project (#423): how a material reads one is in the program, beside the slot (EngineTextureWiring.Reading).
#ifndef LIBERA_NORMAL_TEXEL
#define LIBERA_NORMAL_TEXEL(value) float2((value).x, (value).y)
#endif
// The place from which no mipmap in use takes a texel of the other side: half a texel of the coarser one away from the edge. So the
// samplers of the engines can all repeat.
float2 PixelStopAtEdge(float2 place, float2 size, float4 slope)
{
    if (size.x <= 0.0f || size.y <= 0.0f) return float2(saturate(place.x), saturate(place.y)); // nobody knows it
    float change = max(abs(slope.x * size.x) + abs(slope.y * size.y), abs(slope.z * size.x) + abs(slope.w * size.y));
    float coarse = 1.0f;
    for (uint level = 0u; level < 15u; ++level)
        if (coarse < change) coarse *= 2.0f;
    float2 edge = float2(0.5f / max(floor(size.x / coarse), 1.0f), 0.5f / max(floor(size.y / coarse), 1.0f));
    return float2(clamp(place.x, edge.x, 1.0f - edge.x), clamp(place.y, edge.y, 1.0f - edge.y));
}
// The texel of a normal map as the Normal Map operation gives it: 0 to 1, red towards U = 1, green towards V = 1, so down. Two numbers are
// enough, and the formats for normal maps keep no more. No direction is a white picture, which stands for a missing one: straight.
float4 PixelNormalTexel(float2 texel, bool greenUp)
{
    float2 across = float2(texel.x * 2.0f - 1.0f, texel.y * 2.0f - 1.0f);
    if (greenUp) across.y = -across.y;
    if (dot(across, across) > 1.5f) across = float2(0.0f, 0.0f);
    return float4(across.x * 0.5f + 0.5f, across.y * 0.5f + 0.5f, sqrt(max(1.0f - dot(across, across), 0.0f)) * 0.5f + 0.5f, 1.0f);
}
// ---- The program
// Every operation with a number of its own; firstConstant + table is the first row of its table.
float4 PixelImage(uint op, uint variant, uint table, uint firstConstant, float4 a, float4 b, float4 c, float4 d,
    float2 pixelSize, float4 slope, ParticleMaterialValues particle LIBERA_CONTEXT_PARAMS)
{
    float4 v = a;
    // The operations that sample an image share one sampling: where, and how much of the second place.
    float2 place = a.xy();
    float2 nextPlace = a.xy();
    float blend = 0.0f;
    switch (op)
    {
    case LIBERA_STEP_PIXEL_SIZE: v = float4(pixelSize, 0.0f, 0.0f); break;
    case LIBERA_STEP_TIME: v = LIBERA_SPLAT4(LIBERA_CONST(LocalTime)); break;
    case LIBERA_STEP_TRANSFORM_UV:
    {
        float2 turn = PixelDirection(c.x);
        float2 p = (a.xy() - c.yz()) * b.xy();
        v = float4(turn.x * p.x - turn.y * p.y + c.y + b.z, turn.y * p.x + turn.x * p.y + c.z + b.w, a.z, a.w);
        break;
    }
    case LIBERA_STEP_MOVE_UV:
    {
        float2 move = (b.xy() - c.z) * (c.x * d.x);
        if (variant == 0u) move = PixelDirection(c.y) * move.x;
        v = float4(a.xy() + move, a.z, a.w);
        break;
    }
    case LIBERA_STEP_SCROLL_UV:
    {
        float turns = b.z > 0.0f ? LIBERA_CONST(LocalTime) / b.z : 0.0f;
        v = float4(a.xy() + b.xy() * (turns - floor(turns)), a.z, a.w);
        break;
    }
    case LIBERA_STEP_FLIPBOOK_UV:
    {
        float2 grid = max(floor(c.xy()), float2(1.0f, 1.0f));
        float cells = grid.x * grid.y;
        float frame = floor(b.x) + c.w;
        float cell = c.z >= 0.5f ? frame - floor(frame / cells) * cells : clamp(frame, 0.0f, cells - 1.0f);
        float row = floor(cell / grid.x);
        v = float4((a.x + cell - row * grid.x) / grid.x, (a.y + row) / grid.y, a.z, a.w);
        break;
    }
    case LIBERA_STEP_LINEAR: v = LIBERA_SPLAT4(dot(a.xy(), b.xy()) + b.z); break;
    case LIBERA_STEP_RADIAL: v = LIBERA_SPLAT4(length(a.xy() - b.xy()) * b.z); break;
    case LIBERA_STEP_RING: v = LIBERA_SPLAT4(1.0f - PixelSmooth(b.w, b.w + max(c.x, 0.000001f), abs(length(a.xy() - b.xy()) - b.z))); break;
    case LIBERA_STEP_STRIPES: v = LIBERA_SPLAT4(0.5f + 0.5f * LiberaMathSin((dot(a.xy(), b.xy()) + b.z) * 6.28318530718f)); break;
    case LIBERA_STEP_CHECKER: v = LIBERA_SPLAT4(fmod(abs(floor(a.x * b.x) + floor(a.y * b.y)), 2.0f)); break;
    case LIBERA_STEP_NOISE: v = PixelNoise(a.xy(), variant, b, c, d); break;
    case LIBERA_STEP_CURL: v = PixelCurl(a.xy(), b, c); break;
    case LIBERA_STEP_DISTORTION_RING:
    {
        // The ring's offset in the quad's UV directions (v grows against Up) times strength.
        float2 ring = LiberaDistortionRing(a.xy(), b.x, b.y);
        v = float4(ring.x * b.z, -ring.y * b.z, 0.0f, 0.0f);
        break;
    }
    case LIBERA_STEP_COLOR_RAMP: v = PixelColorRamp(a.x, firstConstant + table, variant LIBERA_CONTEXT_ARGS); break;
    case LIBERA_STEP_CURVE_LUT: v = PixelCurve(a, firstConstant + table, firstConstant LIBERA_CONTEXT_ARGS); break;
    case LIBERA_STEP_SWIZZLE:
    {
        float4 lanes = max(b, float4(0.0f, 0.0f, 0.0f, 0.0f));
        v = float4(PixelLane(a, uint(lanes.x)), PixelLane(a, uint(lanes.y)), PixelLane(a, uint(lanes.z)), PixelLane(a, uint(lanes.w)));
        break;
    }
    case LIBERA_STEP_COMPOSE: v = float4(a.x, b.x, c.x, d.x); break;
    case LIBERA_STEP_ALPHA_MASK: v = float4(a.x, a.y, a.z, a.w * b.x); break;
    case LIBERA_STEP_NORMAL_FROM_HEIGHTS:
    {
        float4 how = PixelRow(firstConstant + table LIBERA_CONTEXT_ARGS);
        float up = how.y >= 0.5f ? how.x : -how.x;
        v = float4(normalize(float3(-(b.x - a.x) * how.x, (d.x - c.x) * up, 1.0f)) * 0.5f + 0.5f, 1.0f);
        break;
    }
    case LIBERA_STEP_OUTPUT_CHANNELS:
    {
        float4 lanes = PixelRow(firstConstant + table LIBERA_CONTEXT_ARGS);
        v = PixelRow(firstConstant + table + 1u LIBERA_CONTEXT_ARGS);
        v = float4(lanes.x < 0.0f ? v.x : PixelLane(a, uint(max(lanes.x, 0.0f))), lanes.y < 0.0f ? v.y : PixelLane(b, uint(max(lanes.y, 0.0f))),
            lanes.z < 0.0f ? v.z : PixelLane(c, uint(max(lanes.z, 0.0f))), lanes.w < 0.0f ? v.w : PixelLane(d, uint(max(lanes.w, 0.0f))));
        break;
    }
    case LIBERA_STEP_PARTICLE:
    {
        if (variant == 0u) v = particle.standard;
        else if (variant == 1u) v = particle.color;
        else v = float4(1.0f - particle.lodFade.x, 1.0f - particle.lodFade.y, particle.lodFade.z, 0.0f);
        break;
    }
    case LIBERA_STEP_PARTICLE_PARAM: v = PixelParticleParam(particle, firstConstant + table LIBERA_CONTEXT_ARGS); break;
    case LIBERA_STEP_SPRITE_FLIPBOOK:
    {
        place = ParticleSpriteCellUv(a.xy(), particle.spriteCurrent);
        nextPlace = ParticleSpriteCellUv(a.xy(), particle.spriteNext);
        blend = saturate(particle.spriteTime.x);
        break;
    }
    case LIBERA_STEP_SPRITE_FLIPBOOK_UV:
    {
        float2 cellUv = ParticleSpriteCellUv(a.xy(), variant == 1u ? particle.spriteNext : particle.spriteCurrent);
        v = float4(cellUv, a.z, a.w);
        break;
    }
    case LIBERA_STEP_SPRITE_TIME: v = float4(particle.spriteTime.w, particle.spriteTime.y, particle.spriteTime.z, particle.spriteTime.x); break;
    // Soft particles (soft-particles.md): metres of scene depth behind the pixel, and metres from the camera.
    case LIBERA_STEP_DEPTH_FADE: v = LIBERA_SPLAT4(saturate(particle.view.x / max(b.x, 0.0001f))); break;
    case LIBERA_STEP_CAMERA_FADE: v = LIBERA_SPLAT4(saturate((particle.view.y - b.x) / max(b.y, 0.0001f))); break;
    case LIBERA_STEP_TILES:
        if (variant == 4u) v = LiberaSphereTiles(a.xy(), max(floor(PixelNoiseScale(b).x * 0.2f + 0.5f), 1.0f), PixelNoiseSeed(b, c));
        else v = LiberaTiles(a.xy(), variant, PixelNoiseScale(b), PixelNoiseSeed(b, c), clamp(c.x, 0.0f, 1.0f), c.y >= 0.5f);
        break;
    case LIBERA_STEP_SHAPE: v = LiberaShape(a.xy(), variant == 1u, b.xy(), max(b.z, 0.0001f), b.w * 0.0174532925199433f, clamp(floor(c.x + 0.5f), 3.0f, 256.0f), clamp(c.y, 0.01f, 1.0f), clamp(c.z, 0.0f, 0.999f)); break;
    case LIBERA_STEP_EDGE: v = LIBERA_SPLAT4(LiberaEdge(variant, a, PixelNoiseScale(b), max(c.x, 0.0f), max(c.y, 0.0f), pixelSize)); break;
    case LIBERA_STEP_POLAR_UV:
    {
        // Variant 1 is on a sphere, 2 the place on it around the middle.
        float2 polar = variant == 0u ? LiberaPolar(a.xy(), b.xy(), c.y / 360.0f, c.x) : LiberaSpherePolar(a.xy(), b.xy(), c.y / 360.0f, c.x, variant == 2u);
        v = variant == 2u ? float4(polar, 0.0f, 1.0f) : float4(polar, a.z, a.w);
        break;
    }
    case LIBERA_STEP_EXPOSURE_COMPENSATION: v = float4(LiberaExposureCompensation(a.xyz(), LIBERA_EXPOSURE, b.x), a.w); break;
    case LIBERA_STEP_FRESNEL: v = LIBERA_SPLAT4(PixelFresnel(dot(a.xyz(), a.xyz()) > 0.0f ? PixelFromWorld(particle, a.xyz()) : particle.normal, particle.toward, b.x, variant == 1u)); break;
    case LIBERA_STEP_SURFACE_NORMAL: v = PixelSurfaceNormal(particle, a.xyz(), variant == 1u); break;
    case LIBERA_STEP_BEND_NORMAL: v = PixelBendNormal(particle, a.xyz(), variant == 1u, slope); break;
#ifdef LIBERA_PIXEL_BAKE
    case LIBERA_STEP_LINES: v = PixelLines(a.xy(), firstConstant + table, variant == 1u LIBERA_CONTEXT_ARGS); break;
#endif
    default: break;
    }
    if (op == LIBERA_STEP_TEXTURE_SAMPLE || op == LIBERA_STEP_SPRITE_FLIPBOOK)
    {
        uint slot = uint(max(b.x, 0.0f)); // PixelTexture knows how many there are
        // #647: a picture with mipmaps is read as fine as the pixels of the surface are. A cell covers a part of its picture.
        uint reading = uint(max(b.y, 0.0f)); // 1 stops at the edge, 2 is a normal map, 4 with green up
        bool cells = op == LIBERA_STEP_SPRITE_FLIPBOOK;
        float4 placeSlope = cells ? ParticleSpriteCellSlope(slope, particle.spriteCurrent) : slope;
        float4 nextSlope = cells ? ParticleSpriteCellSlope(slope, particle.spriteNext) : slope;
        if ((reading & 1u) != 0u)
        {
            float2 size = PixelTextureSize(slot LIBERA_CONTEXT_ARGS);
            place = PixelStopAtEdge(place, size, placeSlope);
            nextPlace = PixelStopAtEdge(nextPlace, size, nextSlope);
        }
        v = PixelTexture(slot, place, placeSlope LIBERA_CONTEXT_ARGS);
        if (blend > 0.0f) v = lerp(v, PixelTexture(slot, nextPlace, nextSlope LIBERA_CONTEXT_ARGS), blend);
        if ((reading & 2u) != 0u) v = PixelNormalTexel(LIBERA_NORMAL_TEXEL(v), (reading & 4u) != 0u);
    }
    return v;
}
// ---- The registers, in one of two forms. LIBERA_PIXEL_ARRAY (the `registers` snippet of a profile) is the size of an array, or
// 0 for eight variables, which every graphics card reads faster. These three macros are all that differs: an operation never
// sees them. A material has the variables, and Core refuses a material that needs more (kPixelRegisters in LbPixelProgram.h).
#if LIBERA_PIXEL_ARRAY > 0
#define LIBERA_PIXEL_REGISTERS(uv) float4 regs[LIBERA_PIXEL_ARRAY]; regs[0] = float4(uv, 0.0f, 1.0f);
#define LIBERA_PIXEL_READ(to, at) if (at < LIBERA_PIXEL_ARRAY) to = regs[at];
#define LIBERA_PIXEL_WRITE(at, value) regs[min(at, uint(LIBERA_PIXEL_ARRAY - 1))] = value;
#else
#define LIBERA_PIXEL_REGISTERS(uv) float4 r0 = float4(uv, 0.0f, 1.0f); float4 r1 = zero; float4 r2 = zero; float4 r3 = zero; float4 r4 = zero; float4 r5 = zero; float4 r6 = zero; float4 r7 = zero;
#define LIBERA_PIXEL_READ(to, at) if (at < 8) to = at < 4 ? (at < 2 ? (at == 0 ? r0 : r1) : (at == 2 ? r2 : r3)) : (at < 6 ? (at == 4 ? r4 : r5) : (at == 6 ? r6 : r7));
#define LIBERA_PIXEL_WRITE(at, value) if (at == 0u) r0 = value; else if (at == 1u) r1 = value; else if (at == 2u) r2 = value; else if (at == 3u) r3 = value; else if (at == 4u) r4 = value; else if (at == 5u) r5 = value; else if (at == 6u) r6 = value; else if (at == 7u) r7 = value;
#endif
// A register, a constant row (negative), or what it was for an input that is not there. Most steps have two inputs or fewer, and
// the first question is what makes the others free: without it a step took up to 45 % longer (#357, measured with FXC on one GPU).
#define LIBERA_PIXEL_INPUT(to, source) { int at = source; if (at < 8388607) { if (at < 0) to = PixelConstant(at, firstConstant LIBERA_CONTEXT_ARGS); else LIBERA_PIXEL_READ(to, at) } }

float4 EvaluatePixel(float2 uv, ParticleMaterialValues particle LIBERA_CONTEXT_PARAMS)
{
    // Taken once, outside the loop: a pixel shader may only ask for it here.
    float2 pixelSize = LIBERA_PIXEL_SIZE(uv);
    float4 slope = LIBERA_PIXEL_SLOPE(uv);
    // After the slope: U jumps back at the end of a repeat, and a slope taken there would draw a line of the smallest mipmap.
    // -1 asks for it: above 0 the place holds the time of a particle that has its own (the sprites of Godot).
    uv = float2(particle.view.z < -0.5f ? uv.x - floor(uv.x) : uv.x, uv.y);
    float4 zero = float4(0.0f, 0.0f, 0.0f, 0.0f);
    LIBERA_PIXEL_REGISTERS(uv)
    uint steps = LIBERA_CONST(StepCount);
    // More steps than any program may have (kPixelMaximumSteps): a constant that nobody set, or one less than none. Without this
    // the loop would run for seconds and the system would take the graphics device away.
    if (steps > 32768u) return float4(0.0f, 0.0f, 0.0f, 0.0f);
    uint firstConstant = steps * 2u;
    // One call site for each large body (#195): inlined copies made every shader that includes this take minutes to compile.
    for (uint i = 0u; i < steps; ++i)
    {
        float4 first = PixelRow(i * 2u LIBERA_CONTEXT_ARGS);
        float4 second = PixelRow(i * 2u + 1u LIBERA_CONTEXT_ARGS);
        float4 a = zero;
        float4 b = zero;
        float4 c = zero;
        float4 d = zero;
        LIBERA_PIXEL_INPUT(a, int(first.z))
        LIBERA_PIXEL_INPUT(b, int(first.w))
        LIBERA_PIXEL_INPUT(c, int(second.x))
        LIBERA_PIXEL_INPUT(d, int(second.y))
        uint op = uint(first.x);
        float4 v = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (op < LIBERA_STEP_PIXEL_SIZE) v = PixelMaths(op, a, b, c, d);
        else v = PixelImage(op, uint(second.w), uint(second.z), firstConstant, a, b, c, d, pixelSize, slope, particle LIBERA_CONTEXT_ARGS);
        // Half-float storage has a finite range, even when intermediate arithmetic overflows.
        // 256 in the destination saturates the result: the same limit, with other numbers.
        uint to = uint(first.y);
        bool unit = to >= 256u;
        v = PixelFinite(v) ? clamp(v, LIBERA_SPLAT4(unit ? 0.0f : -65504.0f), LIBERA_SPLAT4(unit ? 1.0f : 65504.0f)) : zero;
        to = to & 255u;
        LIBERA_PIXEL_WRITE(to, v)
    }
    float4 result = zero;
    LIBERA_PIXEL_INPUT(result, LIBERA_CONST(ResultInput))
    return result;
}
