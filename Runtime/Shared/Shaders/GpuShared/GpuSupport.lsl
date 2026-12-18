// GPU particle math and noise support (stable ABI: the CPU interpreter and the editor preview
// compute the same values; Gpu/LiberaGpu.Core.Tests holds the canonical references).
// Original engine-neutral algorithms, no bindings. Imported by the GPU particle modules, after Random.lsl.
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaGpuIsFinite(float a) { return (asuint(a) & 0x7f800000u) != 0x7f800000u; }
bool LiberaGpuIsFinite(float2 a) { return LiberaGpuIsFinite(a.x) && LiberaGpuIsFinite(a.y); }
bool LiberaGpuIsFinite(float3 a) { return LiberaGpuIsFinite(a.x) && LiberaGpuIsFinite(a.y) && LiberaGpuIsFinite(a.z); }
bool LiberaGpuIsFinite(float4 a) { return LiberaGpuIsFinite(a.x) && LiberaGpuIsFinite(a.y) && LiberaGpuIsFinite(a.z) && LiberaGpuIsFinite(a.w); }
float LiberaGpuFiniteOrZero(float a) { return LiberaGpuIsFinite(a) ? a : 0.0; }
float3 LiberaGpuFiniteOrZero(float3 a) { return LiberaGpuIsFinite(a) ? a : float3(0.0, 0.0, 0.0); }
int LiberaGpuDiv(int a, int b) { if (b == 0) return 0; if (a == (-2147483647 - 1) && b == -1) return (-2147483647 - 1); return a / b; }
uint LiberaGpuDiv(uint a, uint b) { return b == 0u ? 0u : a / b; }
float LiberaGpuDiv(float a, float b) { return b == 0.0 ? 0.0 : a / b; }
float2 LiberaGpuDiv(float2 a, float2 b) { return float2(LiberaGpuDiv(a.x, b.x), LiberaGpuDiv(a.y, b.y)); }
float3 LiberaGpuDiv(float3 a, float3 b) { return float3(LiberaGpuDiv(a.x, b.x), LiberaGpuDiv(a.y, b.y), LiberaGpuDiv(a.z, b.z)); }
float4 LiberaGpuDiv(float4 a, float4 b) { return float4(LiberaGpuDiv(a.x, b.x), LiberaGpuDiv(a.y, b.y), LiberaGpuDiv(a.z, b.z), LiberaGpuDiv(a.w, b.w)); }
float2 LiberaGpuNormalize(float2 a)
{
    if (!LiberaGpuIsFinite(a)) return float2(0.0, 0.0);
    float m = max(abs(a.x), abs(a.y));
    if (!(m > 0.0)) return float2(0.0, 0.0);
    float2 s = a / m;
    return s * rsqrt(dot(s, s));
}
float3 LiberaGpuNormalize(float3 a)
{
    if (!LiberaGpuIsFinite(a)) return float3(0.0, 0.0, 0.0);
    float m = max(max(abs(a.x), abs(a.y)), abs(a.z));
    if (!(m > 0.0)) return float3(0.0, 0.0, 0.0);
    float3 s = a / m;
    return s * rsqrt(dot(s, s));
}
float4 LiberaGpuNormalize(float4 a)
{
    if (!LiberaGpuIsFinite(a)) return float4(0.0, 0.0, 0.0, 0.0);
    float m = max(max(max(abs(a.x), abs(a.y)), abs(a.z)), abs(a.w));
    if (!(m > 0.0)) return float4(0.0, 0.0, 0.0, 0.0);
    float4 s = a / m;
    return s * rsqrt(dot(s, s));
}

float LiberaGpuAbs(float a) { return LiberaGpuIsFinite(a) ? abs(a) : 0.0; }
int LiberaGpuAbs(int a) { return a == (-2147483647 - 1) ? a : abs(a); }
uint LiberaGpuAbs(uint a) { return a; }
float LiberaGpuFloor(float a) { return LiberaGpuIsFinite(a) ? floor(a) : 0.0; }
float LiberaGpuCeil(float a) { return LiberaGpuIsFinite(a) ? ceil(a) : 0.0; }
float LiberaGpuFrac(float a) { return LiberaGpuIsFinite(a) ? a - floor(a) : 0.0; }
float LiberaGpuSign(float a) { return LiberaGpuIsFinite(a) ? (a > 0.0 ? 1.0 : (a < 0.0 ? -1.0 : 0.0)) : 0.0; }
int LiberaGpuSign(int a) { return a > 0 ? 1 : (a < 0 ? -1 : 0); }
uint LiberaGpuSign(uint a) { return a > 0u ? 1u : 0u; }
float LiberaGpuRound(float a)
{
    if (!LiberaGpuIsFinite(a)) return 0.0;
    float b = floor(abs(a));
    float f = abs(a) - b;
    if (f > 0.5 || (f == 0.5 && fmod(b, 2.0) != 0.0)) b += 1.0;
    return a < 0.0 ? -b : b;
}
int LiberaGpuMod(int a, int b) { if (b == 0 || (a == (-2147483647 - 1) && b == -1)) return 0; return a % b; }
uint LiberaGpuMod(uint a, uint b) { return b == 0u ? 0u : a % b; }
float LiberaGpuMod(float a, float b) { if (!LiberaGpuIsFinite(a) || !LiberaGpuIsFinite(b) || b == 0.0) return 0.0; return LiberaGpuFiniteOrZero(fmod(a, b)); }
float LiberaGpuSqrt(float a) { return LiberaGpuIsFinite(a) && a > 0.0 ? sqrt(a) : 0.0; }
float LiberaGpuExp(float a) { return LiberaGpuIsFinite(a) ? LiberaGpuFiniteOrZero(LiberaMathExp(a)) : 0.0; }
float LiberaGpuLog(float a) { return LiberaGpuIsFinite(a) && a > 0.0 ? LiberaMathLog(a) : 0.0; }
float LiberaGpuPow(float a, float b)
{
    if (!LiberaGpuIsFinite(a) || !LiberaGpuIsFinite(b)) return 0.0;
    if (a == 0.0) return b == 0.0 ? 1.0 : 0.0;
    if (a < 0.0 && b != floor(b)) return 0.0;
    float v = LiberaGpuFiniteOrZero(LiberaMathPow(abs(a), b));
    return a < 0.0 && fmod(abs(b), 2.0) == 1.0 ? -v : v;
}
float LiberaGpuLerp(float a, float b, float amount)
{
    if (!LiberaGpuIsFinite(a) || !LiberaGpuIsFinite(b) || !LiberaGpuIsFinite(amount)) return 0.0;
    return LiberaGpuFiniteOrZero(a + (b - a) * amount);
}
float LiberaGpuSaturate(float a) { return LiberaGpuIsFinite(a) ? clamp(a, 0.0, 1.0) : 0.0; }
float LiberaGpuSmoothstep(float edge0, float edge1, float a)
{
    if (!LiberaGpuIsFinite(edge0) || !LiberaGpuIsFinite(edge1) || !LiberaGpuIsFinite(a) || edge0 == edge1) return 0.0;
    float t = LiberaGpuSaturate(LiberaGpuFiniteOrZero(LiberaGpuDiv(a - edge0, edge1 - edge0)));
    return t * t * (3.0 - 2.0 * t);
}
float LiberaGpuEaseOutBounce(float v)
{
    float n1 = 7.5625;
    float d1 = 2.75;
    if (v < 1.0 / d1) return n1 * v * v;
    if (v < 2.0 / d1) { v -= 1.5 / d1; return n1 * v * v + 0.75; }
    if (v < 2.5 / d1) { v -= 2.25 / d1; return n1 * v * v + 0.9375; }
    v -= 2.625 / d1;
    return n1 * v * v + 0.984375;
}
float LiberaGpuEase(float t, float type)
{
    if (!LiberaGpuIsFinite(t) || !LiberaGpuIsFinite(type)) return 0.0;
    float x = clamp(t, 0.0, 1.0);
    int k = int(round(type));
    float pi = 3.14159265;
    float c1 = 1.70158;
    float c2 = c1 * 1.525;
    float c3 = c1 + 1.0;
    float c4 = (2.0 * pi) / 3.0;
    float c5 = (2.0 * pi) / 4.5;
    if (k == 1) return 1.0 - LiberaMathCos((x * pi) * 0.5);
    if (k == 2) return LiberaMathSin((x * pi) * 0.5);
    if (k == 3) return -(LiberaMathCos(pi * x) - 1.0) * 0.5;
    if (k == 4) return x * x;
    if (k == 5) return 1.0 - (1.0 - x) * (1.0 - x);
    if (k == 6) return x < 0.5 ? 2.0 * x * x : 1.0 - LiberaMathPow(-2.0 * x + 2.0, 2.0) * 0.5;
    if (k == 7) return x * x * x;
    if (k == 8) return 1.0 - LiberaMathPow(1.0 - x, 3.0);
    if (k == 9) return x < 0.5 ? 4.0 * x * x * x : 1.0 - LiberaMathPow(-2.0 * x + 2.0, 3.0) * 0.5;
    if (k == 10) return x * x * x * x;
    if (k == 11) return 1.0 - LiberaMathPow(1.0 - x, 4.0);
    if (k == 12) return x < 0.5 ? 8.0 * x * x * x * x : 1.0 - LiberaMathPow(-2.0 * x + 2.0, 4.0) * 0.5;
    if (k == 13) return x * x * x * x * x;
    if (k == 14) return 1.0 - LiberaMathPow(1.0 - x, 5.0);
    if (k == 15) return x < 0.5 ? 16.0 * x * x * x * x * x : 1.0 - LiberaMathPow(-2.0 * x + 2.0, 5.0) * 0.5;
    if (k == 16) return x == 0.0 ? 0.0 : LiberaMathPow(2.0, 10.0 * x - 10.0);
    if (k == 17) return x == 1.0 ? 1.0 : 1.0 - LiberaMathPow(2.0, -10.0 * x);
    if (k == 18) return x == 0.0 ? 0.0 : (x == 1.0 ? 1.0 : (x < 0.5 ? LiberaMathPow(2.0, 20.0 * x - 10.0) * 0.5 : (2.0 - LiberaMathPow(2.0, -20.0 * x + 10.0)) * 0.5));
    if (k == 19) return 1.0 - sqrt(max(0.0, 1.0 - x * x));
    if (k == 20) return sqrt(max(0.0, 1.0 - LiberaMathPow(x - 1.0, 2.0)));
    if (k == 21) return x < 0.5 ? (1.0 - sqrt(max(0.0, 1.0 - LiberaMathPow(2.0 * x, 2.0)))) * 0.5 : (sqrt(max(0.0, 1.0 - LiberaMathPow(-2.0 * x + 2.0, 2.0))) + 1.0) * 0.5;
    if (k == 22) return c3 * x * x * x - c1 * x * x;
    if (k == 23) return 1.0 + c3 * LiberaMathPow(x - 1.0, 3.0) + c1 * LiberaMathPow(x - 1.0, 2.0);
    if (k == 24) return x < 0.5 ? (LiberaMathPow(2.0 * x, 2.0) * ((c2 + 1.0) * 2.0 * x - c2)) * 0.5 : (LiberaMathPow(2.0 * x - 2.0, 2.0) * ((c2 + 1.0) * (x * 2.0 - 2.0) + c2) + 2.0) * 0.5;
    if (k == 25) return x == 0.0 ? 0.0 : (x == 1.0 ? 1.0 : -LiberaMathPow(2.0, 10.0 * x - 10.0) * LiberaMathSin((x * 10.0 - 10.75) * c4));
    if (k == 26) return x == 0.0 ? 0.0 : (x == 1.0 ? 1.0 : LiberaMathPow(2.0, -10.0 * x) * LiberaMathSin((x * 10.0 - 0.75) * c4) + 1.0);
    if (k == 27) return x == 0.0 ? 0.0 : (x == 1.0 ? 1.0 : (x < 0.5 ? -(LiberaMathPow(2.0, 20.0 * x - 10.0) * LiberaMathSin((20.0 * x - 11.125) * c5)) * 0.5 : (LiberaMathPow(2.0, -20.0 * x + 10.0) * LiberaMathSin((20.0 * x - 11.125) * c5)) * 0.5 + 1.0));
    if (k == 28) return 1.0 - LiberaGpuEaseOutBounce(1.0 - x);
    if (k == 29) return LiberaGpuEaseOutBounce(x);
    if (k == 30) return x < 0.5 ? (1.0 - LiberaGpuEaseOutBounce(1.0 - 2.0 * x)) * 0.5 : (1.0 + LiberaGpuEaseOutBounce(2.0 * x - 1.0)) * 0.5;
    return x;
}
float LiberaGpuRemap(float a, float2 sourceRange, float2 targetRange)
{
    if (!LiberaGpuIsFinite(a) || !LiberaGpuIsFinite(sourceRange) || !LiberaGpuIsFinite(targetRange) || sourceRange.x == sourceRange.y) return 0.0;
    float t = LiberaGpuDiv(a - sourceRange.x, sourceRange.y - sourceRange.x);
    return LiberaGpuFiniteOrZero(targetRange.x + t * (targetRange.y - targetRange.x));
}
float LiberaGpuDot(float2 a, float2 b) { return LiberaGpuIsFinite(a) && LiberaGpuIsFinite(b) ? LiberaGpuFiniteOrZero(dot(a, b)) : 0.0; }
float LiberaGpuDot(float3 a, float3 b) { return LiberaGpuIsFinite(a) && LiberaGpuIsFinite(b) ? LiberaGpuFiniteOrZero(dot(a, b)) : 0.0; }
float LiberaGpuDot(float4 a, float4 b) { return LiberaGpuIsFinite(a) && LiberaGpuIsFinite(b) ? LiberaGpuFiniteOrZero(dot(a, b)) : 0.0; }
float3 LiberaGpuCross(float3 a, float3 b) { return LiberaGpuIsFinite(a) && LiberaGpuIsFinite(b) ? LiberaGpuFiniteOrZero(cross(a, b)) : float3(0.0, 0.0, 0.0); }
float LiberaGpuDistance(float a, float b) { return LiberaGpuIsFinite(a) && LiberaGpuIsFinite(b) ? LiberaGpuFiniteOrZero(abs(a - b)) : 0.0; }
float LiberaGpuDistance(float2 a, float2 b) { return LiberaGpuIsFinite(a) && LiberaGpuIsFinite(b) ? LiberaGpuFiniteOrZero(length(a - b)) : 0.0; }
float LiberaGpuDistance(float3 a, float3 b) { return LiberaGpuIsFinite(a) && LiberaGpuIsFinite(b) ? LiberaGpuFiniteOrZero(length(a - b)) : 0.0; }
float LiberaGpuDistance(float4 a, float4 b) { return LiberaGpuIsFinite(a) && LiberaGpuIsFinite(b) ? LiberaGpuFiniteOrZero(length(a - b)) : 0.0; }

// Gradient lattice uses six unit axis directions; convex interpolation bounds value to [-1,1].
// Quintic interpolation and its exact derivative give a C2 scalar potential. Octave loops stay
// loops: an interpreter inlines many noise opcodes in one shader, and unrolling overwhelms FXC.
float3 LiberaGpuLatticeGradient(int3 cell, uint seed)
{
    uint h = LiberaGpuHash(uint(cell.x) ^ LiberaGpuHash(uint(cell.y) ^ 0x9e3779b9u) ^ LiberaGpuHash(uint(cell.z) ^ 0x85ebca6bu) ^ LiberaGpuHash(seed));
    uint direction = h % 6u;
    float signValue = (direction & 1u) == 0u ? 1.0 : -1.0;
    if (direction < 2u) return float3(signValue, 0.0, 0.0);
    if (direction < 4u) return float3(0.0, signValue, 0.0);
    return float3(0.0, 0.0, signValue);
}
bool LiberaGpuNoiseDomain(float3 p) { return LiberaGpuIsFinite(p) && max(max(abs(p.x), abs(p.y)), abs(p.z)) <= 1048576.0; }
float4 LiberaGpuGradientNoiseDerivative3D(float3 p, uint seed)
{
    if (!LiberaGpuNoiseDomain(p)) return float4(0.0, 0.0, 0.0, 0.0);
    float3 baseCell = floor(p);
    float3 f = p - baseCell;
    int3 cell = int3(baseCell);
    float3 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float3 dt = 30.0 * f * f * (f - 1.0) * (f - 1.0);
    float value = 0.0;
    float3 gradient = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int corner = 0; corner < 8; corner++)
    {
        int3 offset = int3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
        float3 weights = float3(offset.x != 0 ? t.x : 1.0 - t.x, offset.y != 0 ? t.y : 1.0 - t.y, offset.z != 0 ? t.z : 1.0 - t.z);
        float3 derivatives = float3(offset.x != 0 ? dt.x : -dt.x, offset.y != 0 ? dt.y : -dt.y, offset.z != 0 ? dt.z : -dt.z);
        float3 g = LiberaGpuLatticeGradient(cell + offset, seed);
        float v = dot(g, f - float3(offset));
        float w = weights.x * weights.y * weights.z;
        value += w * v;
        gradient += w * g + v * float3(derivatives.x * weights.y * weights.z, weights.x * derivatives.y * weights.z, weights.x * weights.y * derivatives.z);
    }
    return float4(value, gradient);
}
float LiberaGpuGradientNoise3D(float3 p, uint seed) { return clamp(LiberaGpuGradientNoiseDerivative3D(p, seed).x, -1.0, 1.0); }
bool LiberaGpuFractalDomain(float3 p, int octaves, float gain)
{
    if (octaves < 1 || octaves > 8 || !LiberaGpuIsFinite(gain) || gain < 0.0 || gain > 1.0 || !LiberaGpuNoiseDomain(p)) return false;
    float highestFrequency = float(1u << uint(octaves - 1));
    return max(max(abs(p.x), abs(p.y)), abs(p.z)) <= 1048576.0 / highestFrequency;
}
float4 LiberaGpuFbmDerivative3D(float3 p, uint seed, int octaves, float gain)
{
    if (!LiberaGpuFractalDomain(p, octaves, gain)) return float4(0.0, 0.0, 0.0, 0.0);
    float value = 0.0;
    float amplitude = 1.0;
    float frequency = 1.0;
    float weight = 0.0;
    float3 gradient = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int octave = 0; octave < octaves; octave++)
    {
        float4 n = LiberaGpuGradientNoiseDerivative3D(p * frequency, LiberaGpuHash(seed ^ uint(octave)));
        value += amplitude * n.x;
        gradient += amplitude * frequency * n.yzw;
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0;
    }
    return float4(value / weight, gradient / weight);
}
float LiberaGpuFbm(float3 p, uint seed, int octaves, float gain) { return clamp(LiberaGpuFbmDerivative3D(p, seed, octaves, gain).x, -1.0, 1.0); }
float LiberaGpuTurbulence(float3 p, uint seed, int octaves, float gain)
{
    if (!LiberaGpuFractalDomain(p, octaves, gain)) return 0.0;
    float value = 0.0;
    float amplitude = 1.0;
    float frequency = 1.0;
    float weight = 0.0;
    LIBERA_LOOP for (int octave = 0; octave < octaves; octave++)
    {
        value += amplitude * abs(LiberaGpuGradientNoiseDerivative3D(p * frequency, LiberaGpuHash(seed ^ uint(octave))).x);
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0;
    }
    return clamp(value / weight, 0.0, 1.0);
}
// #270: one lattice corner of LiberaGpuGradientNoiseDerivative3D for one seed (h: the corner's hash, the
// LiberaGpuLatticeGradient word), the same expressions in the same order.
void LiberaGpuCurlCorner(uint h, float3 f, int3 offset, float w, float3 weightDerivatives, inout float4 n)
{
    uint direction = h % 6u;
    float signValue = (direction & 1u) == 0u ? 1.0 : -1.0;
    float3 g = direction < 2u ? float3(signValue, 0.0, 0.0) : (direction < 4u ? float3(0.0, signValue, 0.0) : float3(0.0, 0.0, signValue));
    float v = dot(g, f - float3(offset));
    n.x += w * v;
    n.yzw += w * g + v * weightDerivatives;
}
// #270: LiberaGpuGradientNoiseDerivative3D for three seeds at one point in one lattice walk (curl's three potentials):
// the cell, the fade weights and the hashes of y, z and the seeds are computed once; each seed's sums keep their
// expressions and order, so n0, n1 and n2 equal three separate calls.
void LiberaGpuGradientNoiseDerivative3DTriple(float3 p, uint3 seeds, inout float4 n0, inout float4 n1, inout float4 n2)
{
    n0 = float4(0.0, 0.0, 0.0, 0.0);
    n1 = n0;
    n2 = n0;
    if (!LiberaGpuNoiseDomain(p)) return;
    float3 baseCell = floor(p);
    float3 f = p - baseCell;
    int3 cell = int3(baseCell);
    float3 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float3 dt = 30.0 * f * f * (f - 1.0) * (f - 1.0);
    uint hy0 = LiberaGpuHash(uint(cell.y) ^ 0x9e3779b9u);
    uint hy1 = LiberaGpuHash(uint(cell.y + 1) ^ 0x9e3779b9u);
    uint hz0 = LiberaGpuHash(uint(cell.z) ^ 0x85ebca6bu);
    uint hz1 = LiberaGpuHash(uint(cell.z + 1) ^ 0x85ebca6bu);
    uint3 hs = uint3(LiberaGpuHash(seeds.x), LiberaGpuHash(seeds.y), LiberaGpuHash(seeds.z));
    LIBERA_LOOP for (int corner = 0; corner < 8; corner++)
    {
        int3 offset = int3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
        float3 weights = float3(offset.x != 0 ? t.x : 1.0 - t.x, offset.y != 0 ? t.y : 1.0 - t.y, offset.z != 0 ? t.z : 1.0 - t.z);
        float3 derivatives = float3(offset.x != 0 ? dt.x : -dt.x, offset.y != 0 ? dt.y : -dt.y, offset.z != 0 ? dt.z : -dt.z);
        float w = weights.x * weights.y * weights.z;
        float3 weightDerivatives = float3(derivatives.x * weights.y * weights.z, weights.x * derivatives.y * weights.z, weights.x * weights.y * derivatives.z);
        uint cornerHash = uint(cell.x + offset.x) ^ (offset.y != 0 ? hy1 : hy0) ^ (offset.z != 0 ? hz1 : hz0);
        LiberaGpuCurlCorner(LiberaGpuHash(cornerHash ^ hs.x), f, offset, w, weightDerivatives, n0);
        LiberaGpuCurlCorner(LiberaGpuHash(cornerHash ^ hs.y), f, offset, w, weightDerivatives, n1);
        LiberaGpuCurlCorner(LiberaGpuHash(cornerHash ^ hs.z), f, offset, w, weightDerivatives, n2);
    }
}
float3 LiberaGpuCurlNoise(float3 p, uint seed, int octaves, float gain)
{
    if (!LiberaGpuFractalDomain(p, octaves, gain)) return float3(0.0, 0.0, 0.0);
    // The three potentials (LiberaGpuFbmDerivative3D with three seeds) octave by octave in one lattice walk (#270),
    // from one call site (#195).
    uint3 seeds = uint3(LiberaGpuHash(seed ^ 0xa511e9b3u), LiberaGpuHash(seed ^ 0x63d83595u), LiberaGpuHash(seed ^ 0xb8d4c729u));
    float4 sumX = float4(0.0, 0.0, 0.0, 0.0);
    float4 sumY = sumX;
    float4 sumZ = sumX;
    float weight = 0.0;
    float frequencyWeight = 0.0;
    float amplitude = 1.0;
    float frequency = 1.0;
    LIBERA_LOOP for (int octave = 0; octave < octaves; octave++)
    {
        float4 n0 = float4(0.0, 0.0, 0.0, 0.0);
        float4 n1 = n0;
        float4 n2 = n0;
        LiberaGpuGradientNoiseDerivative3DTriple(p * frequency,
            uint3(LiberaGpuHash(seeds.x ^ uint(octave)), LiberaGpuHash(seeds.y ^ uint(octave)), LiberaGpuHash(seeds.z ^ uint(octave))), n0, n1, n2);
        sumX.x += amplitude * n0.x;
        sumX.yzw += amplitude * frequency * n0.yzw;
        sumY.x += amplitude * n1.x;
        sumY.yzw += amplitude * frequency * n1.yzw;
        sumZ.x += amplitude * n2.x;
        sumZ.yzw += amplitude * frequency * n2.yzw;
        weight += amplitude;
        frequencyWeight += amplitude * frequency * amplitude * frequency;
        amplitude *= gain;
        frequency *= 2.0;
    }
    float3 dx = sumX.yzw / weight;
    float3 dy = sumY.yzw / weight;
    float3 dz = sumZ.yzw / weight;
    // Octave gradients add incoherently, so the raw curl's RMS grows like sqrt(sum (amplitude*frequency)^2)/weight.
    // Dividing by that keeps the RMS magnitude near 0.5 (components rarely beyond 1.2) for every octave count and
    // gain. The scale depends only on the parameters, so div(curl) = 0 is preserved.
    return float3(dz.y - dy.z, dx.z - dz.x, dy.x - dx.y) * (0.4 * weight / sqrt(frequencyWeight));
}

// #182 Decompose Transform (interpreter opcode 66): the CPU Decompose Transform (Runtime/Core/LbTypedRotation.cpp
// decompose, then quaternionFromEuler) on a matrix given as its rows (column vectors, translation in w). The columns are
// scaled by a power of two, each must be longer than 2^-20 of the longest, the axes orthogonal within 2^-12 and the
// determinant +-1; a reflection goes onto the X scale; the angles must rebuild the matrix. selector: 0 position,
// 1 rotation (degrees: X roll, Y pitch, Z yaw), 2 quaternion (x, y, z, w), 3 scale, 4 valid. A failure reads zero
// (the quaternion identity). The tools read this function compiled into Core (libera_gpu_pure_operation, #291).
float LiberaGpuWrapDegrees(float radians)
{
    float degrees = radians * 57.29577951308232;
    return degrees >= 180.0 ? degrees - 360.0 : degrees;
}
float4 LiberaGpuQuaternionMultiply(float4 a, float4 b)
{
    return float4(((a.w * b.x + a.x * b.w) + a.y * b.z) - a.z * b.y,
        ((a.w * b.y - a.x * b.z) + a.y * b.w) + a.z * b.x,
        ((a.w * b.z + a.x * b.y) - a.y * b.x) + a.z * b.w,
        ((a.w * b.w - a.x * b.x) - a.y * b.y) - a.z * b.z);
}
float4 LiberaGpuDecompose(float4 row0, float4 row1, float4 row2, float4 row3, uint selector)
{
    float4 failure = selector == 4u ? float4(0.0, 0.0, 0.0, 1.0) : float4(0.0, 0.0, 0.0, 0.0);
    if (!LiberaGpuIsFinite(row0) || !LiberaGpuIsFinite(row1) || !LiberaGpuIsFinite(row2) ||
        row3.x != 0.0 || row3.y != 0.0 || row3.z != 0.0 || row3.w != 1.0) return failure;
    float3 c0 = float3(row0.x, row1.x, row2.x);
    float3 c1 = float3(row0.y, row1.y, row2.y);
    float3 c2 = float3(row0.z, row1.z, row2.z);
    float largest = max(max(max(abs(c0.x), abs(c0.y)), max(abs(c0.z), abs(c1.x))),
        max(max(abs(c1.y), abs(c1.z)), max(max(abs(c2.x), abs(c2.y)), abs(c2.z))));
    uint bits = (asuint(largest) >> 23u) & 0xffu;
    if (bits == 0u) return failure;
    // largest = m * 2^exponent with m in [0.5, 1) (frexp); scaling by powers of two is exact.
    int exponent = int(bits) - 126;
    float down = asfloat(uint(clamp(127 - exponent, 1, 254)) << 23u);
    float up = asfloat(uint(clamp(127 + exponent, 1, 254)) << 23u);
    c0 = c0 * down;
    c1 = c1 * down;
    c2 = c2 * down;
    float m0 = sqrt((c0.x * c0.x + c0.y * c0.y) + c0.z * c0.z);
    float m1 = sqrt((c1.x * c1.x + c1.y * c1.y) + c1.z * c1.z);
    float m2 = sqrt((c2.x * c2.x + c2.y * c2.y) + c2.z * c2.z);
    float shortest = (1.0 / 1048576.0) * max(max(m0, m1), m2);
    if (!(m0 > shortest) || !(m1 > shortest) || !(m2 > shortest)) return failure;
    float3 a0 = c0 / m0;
    float3 a1 = c1 / m1;
    float3 a2 = c2 / m2;
    float shear = 1.0 / 4096.0;
    if (abs((a0.x * a1.x + a0.y * a1.y) + a0.z * a1.z) > shear || abs((a0.x * a2.x + a0.y * a2.y) + a0.z * a2.z) > shear ||
        abs((a1.x * a2.x + a1.y * a2.y) + a1.z * a2.z) > shear) return failure;
    float determinant = (a0.x * (a1.y * a2.z - a2.y * a1.z) - a1.x * (a0.y * a2.z - a2.y * a0.z)) +
        a2.x * (a0.y * a1.z - a1.y * a0.z);
    if (abs(abs(determinant) - 1.0) > 4.0 * shear) return failure;
    if (determinant < 0.0)
    {
        m0 = -m0;
        a0 = -a0;
    }
    float sinPitch = clamp(a0.z, -1.0, 1.0);
    float cosPitch = sqrt(a0.x * a0.x + a0.y * a0.y);
    float3 rotation = float3(0.0, sinPitch < 0.0 ? -90.0 : 90.0, LiberaGpuWrapDegrees(LiberaMathAtan2(-a1.x, a1.y)));
    if (cosPitch > shear)
        rotation = float3(LiberaGpuWrapDegrees(LiberaMathAtan2(-a1.z, a2.z)), LiberaMathAtan2(sinPitch, cosPitch) * 57.29577951308232,
            LiberaGpuWrapDegrees(LiberaMathAtan2(a0.y, a0.x)));
    float3 scale = float3(m0, m1, m2) * up;
    if (!LiberaGpuIsFinite(scale)) return failure;
    // The angles must rebuild the matrix (Rz(yaw) Ry(-pitch) Rx(-roll), then the scale per column).
    float3 angles = rotation * 0.017453292519943295;
    float sr = LiberaMathSin(angles.x);
    float cr = LiberaMathCos(angles.x);
    float sp = LiberaMathSin(angles.y);
    float cp = LiberaMathCos(angles.y);
    float sy = LiberaMathSin(angles.z);
    float cy = LiberaMathCos(angles.z);
    float3 r0 = float3(cy * cp, (cy * sp) * sr - sy * cr, (-cy * sp) * cr - sy * sr) * scale;
    float3 r1 = float3(sy * cp, (sy * sp) * sr + cy * cr, (-sy * sp) * cr + cy * sr) * scale;
    float3 r2 = float3(sp, -cp * sr, cp * cr) * scale;
    float3 allowed = shear * abs(scale);
    float3 d0 = abs(r0 - row0.xyz);
    float3 d1 = abs(r1 - row1.xyz);
    float3 d2 = abs(r2 - row2.xyz);
    if (!(d0.x <= allowed.x) || !(d0.y <= allowed.y) || !(d0.z <= allowed.z) ||
        !(d1.x <= allowed.x) || !(d1.y <= allowed.y) || !(d1.z <= allowed.z) ||
        !(d2.x <= allowed.x) || !(d2.y <= allowed.y) || !(d2.z <= allowed.z)) return failure;
    if (selector == 0u) return float4(row0.w, row1.w, row2.w, 0.0);
    if (selector == 1u) return float4(rotation, 0.0);
    if (selector == 2u) return float4(scale, 0.0);
    if (selector == 3u) return float4(1.0, 0.0, 0.0, 0.0);
    float3 halfAngles = rotation * (0.5 * 0.017453292519943295);
    float4 qx = float4(LiberaMathSin(-halfAngles.x), 0.0, 0.0, LiberaMathCos(-halfAngles.x));
    float4 qy = float4(0.0, LiberaMathSin(-halfAngles.y), 0.0, LiberaMathCos(-halfAngles.y));
    float4 qz = float4(0.0, 0.0, LiberaMathSin(halfAngles.z), LiberaMathCos(halfAngles.z));
    return LiberaGpuQuaternionMultiply(qz, LiberaGpuQuaternionMultiply(qy, qx));
}
