// The 3D gradient noise of LIBERA FX in the shaders, once for all of them (#395): the noise instructions of the GPU VM and the noise of
// World Fields, in particles and in fluids. Core has the same algorithm for four numbers at a time (Core/Source/Fields/LbFieldNoise.h,
// for its speed); liberafx_gpu_reference_tests holds the two together. Imported after Random.lsl. No bindings.
// Portable Libera shader source: see docs/design/shader-sdk.md.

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
// NaN fails every comparison, and infinity is beyond the bound.
bool LiberaGpuNoiseDomain(float3 p) { return abs(p.x) <= 1048576.0 && abs(p.y) <= 1048576.0 && abs(p.z) <= 1048576.0; }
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
    if (octaves < 1 || octaves > 8 || !(gain >= 0.0) || gain > 1.0 || !LiberaGpuNoiseDomain(p)) return false;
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
