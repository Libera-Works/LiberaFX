// GPU particle math and noise support (stable ABI: the CPU interpreter and the editor preview
// compute the same values; Gpu/LiberaGpu.Core.Tests holds the canonical references).
// Original engine-neutral algorithms, no bindings. Imported by the GPU particle modules.
// Portable Libera shader source: see docs/design/shader-sdk.md.

uint LiberaGpuHash(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}
float LiberaGpuRandom(uint x) { return float(LiberaGpuHash(x) >> 8u) * (1.0 / 16777216.0); }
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
float LiberaGpuExp(float a) { return LiberaGpuIsFinite(a) ? LiberaGpuFiniteOrZero(exp(a)) : 0.0; }
float LiberaGpuLog(float a) { return LiberaGpuIsFinite(a) && a > 0.0 ? log(a) : 0.0; }
float LiberaGpuPow(float a, float b)
{
    if (!LiberaGpuIsFinite(a) || !LiberaGpuIsFinite(b)) return 0.0;
    if (a == 0.0) return b == 0.0 ? 1.0 : 0.0;
    if (a < 0.0 && b != floor(b)) return 0.0;
    float v = LiberaGpuFiniteOrZero(pow(abs(a), b));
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
    if (k == 1) return 1.0 - cos((x * pi) * 0.5);
    if (k == 2) return sin((x * pi) * 0.5);
    if (k == 3) return -(cos(pi * x) - 1.0) * 0.5;
    if (k == 4) return x * x;
    if (k == 5) return 1.0 - (1.0 - x) * (1.0 - x);
    if (k == 6) return x < 0.5 ? 2.0 * x * x : 1.0 - pow(-2.0 * x + 2.0, 2.0) * 0.5;
    if (k == 7) return x * x * x;
    if (k == 8) return 1.0 - pow(1.0 - x, 3.0);
    if (k == 9) return x < 0.5 ? 4.0 * x * x * x : 1.0 - pow(-2.0 * x + 2.0, 3.0) * 0.5;
    if (k == 10) return x * x * x * x;
    if (k == 11) return 1.0 - pow(1.0 - x, 4.0);
    if (k == 12) return x < 0.5 ? 8.0 * x * x * x * x : 1.0 - pow(-2.0 * x + 2.0, 4.0) * 0.5;
    if (k == 13) return x * x * x * x * x;
    if (k == 14) return 1.0 - pow(1.0 - x, 5.0);
    if (k == 15) return x < 0.5 ? 16.0 * x * x * x * x * x : 1.0 - pow(-2.0 * x + 2.0, 5.0) * 0.5;
    if (k == 16) return x == 0.0 ? 0.0 : pow(2.0, 10.0 * x - 10.0);
    if (k == 17) return x == 1.0 ? 1.0 : 1.0 - pow(2.0, -10.0 * x);
    if (k == 18) return x == 0.0 ? 0.0 : (x == 1.0 ? 1.0 : (x < 0.5 ? pow(2.0, 20.0 * x - 10.0) * 0.5 : (2.0 - pow(2.0, -20.0 * x + 10.0)) * 0.5));
    if (k == 19) return 1.0 - sqrt(max(0.0, 1.0 - x * x));
    if (k == 20) return sqrt(max(0.0, 1.0 - pow(x - 1.0, 2.0)));
    if (k == 21) return x < 0.5 ? (1.0 - sqrt(max(0.0, 1.0 - pow(2.0 * x, 2.0)))) * 0.5 : (sqrt(max(0.0, 1.0 - pow(-2.0 * x + 2.0, 2.0))) + 1.0) * 0.5;
    if (k == 22) return c3 * x * x * x - c1 * x * x;
    if (k == 23) return 1.0 + c3 * pow(x - 1.0, 3.0) + c1 * pow(x - 1.0, 2.0);
    if (k == 24) return x < 0.5 ? (pow(2.0 * x, 2.0) * ((c2 + 1.0) * 2.0 * x - c2)) * 0.5 : (pow(2.0 * x - 2.0, 2.0) * ((c2 + 1.0) * (x * 2.0 - 2.0) + c2) + 2.0) * 0.5;
    if (k == 25) return x == 0.0 ? 0.0 : (x == 1.0 ? 1.0 : -pow(2.0, 10.0 * x - 10.0) * sin((x * 10.0 - 10.75) * c4));
    if (k == 26) return x == 0.0 ? 0.0 : (x == 1.0 ? 1.0 : pow(2.0, -10.0 * x) * sin((x * 10.0 - 0.75) * c4) + 1.0);
    if (k == 27) return x == 0.0 ? 0.0 : (x == 1.0 ? 1.0 : (x < 0.5 ? -(pow(2.0, 20.0 * x - 10.0) * sin((20.0 * x - 11.125) * c5)) * 0.5 : (pow(2.0, -20.0 * x + 10.0) * sin((20.0 * x - 11.125) * c5)) * 0.5 + 1.0));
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
float3 LiberaGpuCurlNoise(float3 p, uint seed, int octaves, float gain)
{
    if (!LiberaGpuFractalDomain(p, octaves, gain)) return float3(0.0, 0.0, 0.0);
    float3 dx = LiberaGpuFbmDerivative3D(p, LiberaGpuHash(seed ^ 0xa511e9b3u), octaves, gain).yzw;
    float3 dy = LiberaGpuFbmDerivative3D(p, LiberaGpuHash(seed ^ 0x63d83595u), octaves, gain).yzw;
    float3 dz = LiberaGpuFbmDerivative3D(p, LiberaGpuHash(seed ^ 0xb8d4c729u), octaves, gain).yzw;
    float weight = 0.0;
    float frequencyWeight = 0.0;
    float amplitude = 1.0;
    float frequency = 1.0;
    LIBERA_LOOP for (int octave = 0; octave < octaves; octave++)
    {
        weight += amplitude;
        frequencyWeight += amplitude * frequency * amplitude * frequency;
        amplitude *= gain;
        frequency *= 2.0;
    }
    // Octave gradients add incoherently, so the raw curl's RMS grows like sqrt(sum (amplitude*frequency)^2)/weight.
    // Dividing by that keeps the RMS magnitude near 0.5 (components rarely beyond 1.2) for every octave count and
    // gain. The scale depends only on the parameters, so div(curl) = 0 is preserved.
    return float3(dz.y - dy.z, dx.z - dz.x, dy.x - dx.y) * (0.4 * weight / sqrt(frequencyWeight));
}
