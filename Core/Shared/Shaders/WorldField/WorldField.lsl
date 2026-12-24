// World Field sampling for GPU particles (#82 W6-1): the GPU twin of
// world_field::sample (Core/Source/Fields/LbWorldField.cpp), reading the bindings that
// world_field::pack laid out. Keep the two in step; the Unreal test
// Libera.Runtime.WorldField compares them.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

uint LiberaWorldFieldWord(uint index LIBERA_CONTEXT_PARAMS) { return LIBERA_LOAD(WorldFieldData, index); }
float LiberaWorldFieldFloat(uint index LIBERA_CONTEXT_PARAMS) { return asfloat(LIBERA_LOAD(WorldFieldData, index)); }
float3 LiberaWorldFieldFloat3(uint index LIBERA_CONTEXT_PARAMS)
{
    return float3(asfloat(LIBERA_LOAD(WorldFieldData, index)), asfloat(LIBERA_LOAD(WorldFieldData, index + 1u)), asfloat(LIBERA_LOAD(WorldFieldData, index + 2u)));
}
// Rows of a 3x4 matrix at word `base` (effect-to-world at 2, world-to-effect at 14).
float3 LiberaWorldFieldPoint(uint base, float3 v LIBERA_CONTEXT_PARAMS)
{
    float3 result = float3(0.0, 0.0, 0.0);
    result.x = dot(LiberaWorldFieldFloat3(base LIBERA_CONTEXT_ARGS), v) + LiberaWorldFieldFloat(base + 3u LIBERA_CONTEXT_ARGS);
    result.y = dot(LiberaWorldFieldFloat3(base + 4u LIBERA_CONTEXT_ARGS), v) + LiberaWorldFieldFloat(base + 7u LIBERA_CONTEXT_ARGS);
    result.z = dot(LiberaWorldFieldFloat3(base + 8u LIBERA_CONTEXT_ARGS), v) + LiberaWorldFieldFloat(base + 11u LIBERA_CONTEXT_ARGS);
    return result;
}
float3 LiberaWorldFieldVector(uint base, float3 v LIBERA_CONTEXT_PARAMS)
{
    return float3(dot(LiberaWorldFieldFloat3(base LIBERA_CONTEXT_ARGS), v),
        dot(LiberaWorldFieldFloat3(base + 4u LIBERA_CONTEXT_ARGS), v),
        dot(LiberaWorldFieldFloat3(base + 8u LIBERA_CONTEXT_ARGS), v));
}
float3 LiberaWorldFieldNormalize(float3 v)
{
    float magnitude = length(v);
    return magnitude > 0.0 ? v / magnitude : v;
}

// One Field's sample, world space (Composite Fields fold these). hasTangent is 0 or 1.
struct LiberaWorldFieldSample
{
    float influence;
    float density;
    float temperature;
    float inside;
    float distance;
    float count;
    float along;
    float captured;
    float sinceCaptured;
    float captureOrder;
    float hasTangent;
    float3 direction;
    float3 nearest;
    float3 force;
    float3 tangent;
    float3 velocity;
    float4 color;
    // #100: the nearest external shape's channels.
    float4 channels;
};

// An all-zero sample (the start value before the first evaluation in LiberaWorldFieldRead).
LiberaWorldFieldSample LiberaWorldFieldEmptySample()
{
    LiberaWorldFieldSample result;
    result.influence = 0.0;
    result.density = 0.0;
    result.temperature = 0.0;
    result.inside = 0.0;
    result.distance = 0.0;
    result.count = 0.0;
    result.along = 0.0;
    result.captured = 0.0;
    result.sinceCaptured = 0.0;
    result.captureOrder = 0.0;
    result.hasTangent = 0.0;
    result.direction = float3(0.0, 0.0, 0.0);
    result.nearest = float3(0.0, 0.0, 0.0);
    result.force = float3(0.0, 0.0, 0.0);
    result.tangent = float3(0.0, 0.0, 0.0);
    result.velocity = float3(0.0, 0.0, 0.0);
    result.color = float4(0.0, 0.0, 0.0, 0.0);
    result.channels = float4(0.0, 0.0, 0.0, 0.0);
    return result;
}

// Procedural Field noise: GpuSupport.lsl's gradient / FBM / curl noise, copied so the Fluid shaders (which import
// this file alone) have it too. The CPU twin is Core/Source/Fields/LbFieldNoise.h.
uint LiberaWorldFieldHash(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}
float3 LiberaWorldFieldLatticeGradient(int3 c, uint seed)
{
    uint h = LiberaWorldFieldHash(uint(c.x) ^ LiberaWorldFieldHash(uint(c.y) ^ 0x9e3779b9u) ^ LiberaWorldFieldHash(uint(c.z) ^ 0x85ebca6bu) ^
        LiberaWorldFieldHash(seed));
    uint direction = h % 6u;
    float signValue = (direction & 1u) == 0u ? 1.0 : -1.0;
    if (direction < 2u) return float3(signValue, 0.0, 0.0);
    if (direction < 4u) return float3(0.0, signValue, 0.0);
    return float3(0.0, 0.0, signValue);
}
bool LiberaWorldFieldNoiseDomain(float3 p)
{
    // NaN fails every comparison, and infinity is beyond the bound.
    return abs(p.x) <= 1048576.0 && abs(p.y) <= 1048576.0 && abs(p.z) <= 1048576.0;
}
float4 LiberaWorldFieldNoiseDerivative(float3 p, uint seed)
{
    if (!LiberaWorldFieldNoiseDomain(p)) return float4(0.0, 0.0, 0.0, 0.0);
    float3 baseCell = floor(p);
    float3 f = p - baseCell;
    int3 c = int3(baseCell);
    float3 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float3 dt = 30.0 * f * f * (f - 1.0) * (f - 1.0);
    float value = 0.0;
    float3 gradient = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int corner = 0; corner < 8; corner++)
    {
        int3 o = int3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
        float3 w = float3(o.x != 0 ? t.x : 1.0 - t.x, o.y != 0 ? t.y : 1.0 - t.y, o.z != 0 ? t.z : 1.0 - t.z);
        float3 dw = float3(o.x != 0 ? dt.x : -dt.x, o.y != 0 ? dt.y : -dt.y, o.z != 0 ? dt.z : -dt.z);
        float3 g = LiberaWorldFieldLatticeGradient(c + o, seed);
        float v = dot(g, f - float3(o));
        float weight = w.x * w.y * w.z;
        value += weight * v;
        gradient += weight * g + v * float3(dw.x * w.y * w.z, w.x * dw.y * w.z, w.x * w.y * dw.z);
    }
    return float4(value, gradient);
}
bool LiberaWorldFieldFractalDomain(float3 p, int octaves, float gain)
{
    if (octaves < 1 || octaves > 8 || !(gain >= 0.0) || gain > 1.0 || !LiberaWorldFieldNoiseDomain(p)) return false;
    float highestFrequency = float(1u << uint(octaves - 1));
    return max(max(abs(p.x), abs(p.y)), abs(p.z)) <= 1048576.0 / highestFrequency;
}
float4 LiberaWorldFieldFbmDerivative(float3 p, uint seed, int octaves, float gain)
{
    if (!LiberaWorldFieldFractalDomain(p, octaves, gain)) return float4(0.0, 0.0, 0.0, 0.0);
    float value = 0.0;
    float amplitude = 1.0;
    float frequency = 1.0;
    float weight = 0.0;
    float3 gradient = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int octave = 0; octave < octaves; octave++)
    {
        float4 n = LiberaWorldFieldNoiseDerivative(p * frequency, LiberaWorldFieldHash(seed ^ uint(octave)));
        value += amplitude * n.x;
        gradient += amplitude * frequency * n.yzw;
        weight += amplitude;
        amplitude *= gain;
        frequency *= 2.0;
    }
    return float4(value / weight, gradient / weight);
}
float LiberaWorldFieldFbm(float3 p, uint seed, int octaves, float gain)
{
    return clamp(LiberaWorldFieldFbmDerivative(p, seed, octaves, gain).x, -1.0, 1.0);
}
// #270: one corner of LiberaWorldFieldNoiseDerivative for one seed (h: the LiberaWorldFieldLatticeGradient word).
void LiberaWorldFieldCurlCorner(uint h, float3 f, int3 o, float weight, float3 weightDerivatives, inout float4 n)
{
    uint direction = h % 6u;
    float signValue = (direction & 1u) == 0u ? 1.0 : -1.0;
    float3 g = direction < 2u ? float3(signValue, 0.0, 0.0) : (direction < 4u ? float3(0.0, signValue, 0.0) : float3(0.0, 0.0, signValue));
    float v = dot(g, f - float3(o));
    n.x += weight * v;
    n.yzw += weight * g + v * weightDerivatives;
}
// #270: LiberaWorldFieldNoiseDerivative for three seeds in one lattice walk, each seed's sums in their own order.
void LiberaWorldFieldNoiseDerivativeTriple(float3 p, uint3 seeds, inout float4 n0, inout float4 n1, inout float4 n2)
{
    n0 = float4(0.0, 0.0, 0.0, 0.0);
    n1 = n0;
    n2 = n0;
    if (!LiberaWorldFieldNoiseDomain(p)) return;
    float3 baseCell = floor(p);
    float3 f = p - baseCell;
    int3 c = int3(baseCell);
    float3 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float3 dt = 30.0 * f * f * (f - 1.0) * (f - 1.0);
    uint hy0 = LiberaWorldFieldHash(uint(c.y) ^ 0x9e3779b9u);
    uint hy1 = LiberaWorldFieldHash(uint(c.y + 1) ^ 0x9e3779b9u);
    uint hz0 = LiberaWorldFieldHash(uint(c.z) ^ 0x85ebca6bu);
    uint hz1 = LiberaWorldFieldHash(uint(c.z + 1) ^ 0x85ebca6bu);
    uint3 hs = uint3(LiberaWorldFieldHash(seeds.x), LiberaWorldFieldHash(seeds.y), LiberaWorldFieldHash(seeds.z));
    LIBERA_LOOP for (int corner = 0; corner < 8; corner++)
    {
        int3 o = int3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
        float3 w = float3(o.x != 0 ? t.x : 1.0 - t.x, o.y != 0 ? t.y : 1.0 - t.y, o.z != 0 ? t.z : 1.0 - t.z);
        float3 dw = float3(o.x != 0 ? dt.x : -dt.x, o.y != 0 ? dt.y : -dt.y, o.z != 0 ? dt.z : -dt.z);
        float weight = w.x * w.y * w.z;
        float3 weightDerivatives = float3(dw.x * w.y * w.z, w.x * dw.y * w.z, w.x * w.y * dw.z);
        uint cornerHash = uint(c.x + o.x) ^ (o.y != 0 ? hy1 : hy0) ^ (o.z != 0 ? hz1 : hz0);
        LiberaWorldFieldCurlCorner(LiberaWorldFieldHash(cornerHash ^ hs.x), f, o, weight, weightDerivatives, n0);
        LiberaWorldFieldCurlCorner(LiberaWorldFieldHash(cornerHash ^ hs.y), f, o, weight, weightDerivatives, n1);
        LiberaWorldFieldCurlCorner(LiberaWorldFieldHash(cornerHash ^ hs.z), f, o, weight, weightDerivatives, n2);
    }
}
float3 LiberaWorldFieldCurl(float3 p, uint seed, int octaves, float gain)
{
    if (!LiberaWorldFieldFractalDomain(p, octaves, gain)) return float3(0.0, 0.0, 0.0);
    // The three potentials octave by octave in one lattice walk (#270), from one call site (#195).
    uint3 seeds = uint3(LiberaWorldFieldHash(seed ^ 0xa511e9b3u), LiberaWorldFieldHash(seed ^ 0x63d83595u),
        LiberaWorldFieldHash(seed ^ 0xb8d4c729u));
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
        LiberaWorldFieldNoiseDerivativeTriple(p * frequency, uint3(LiberaWorldFieldHash(seeds.x ^ uint(octave)),
            LiberaWorldFieldHash(seeds.y ^ uint(octave)), LiberaWorldFieldHash(seeds.z ^ uint(octave))), n0, n1, n2);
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
    return float3(dz.y - dy.z, dx.z - dz.x, dy.x - dx.y) * (0.4 * weight / sqrt(frequencyWeight));
}

// Trilinear lookup of a lingering wind block (origin.xyz, cell, dims.xyz, 0, then xyz0 per cell) at a world position.
float3 LiberaWorldFieldGrid(uint block, float3 p LIBERA_CONTEXT_PARAMS)
{
    float3 sum = float3(0.0, 0.0, 0.0);
    float3 lingerOrigin = LiberaWorldFieldFloat3(block LIBERA_CONTEXT_ARGS);
    float lingerCell = LiberaWorldFieldFloat(block + 3u LIBERA_CONTEXT_ARGS);
    int3 lingerDims = int3(int(LiberaWorldFieldWord(block + 4u LIBERA_CONTEXT_ARGS)), int(LiberaWorldFieldWord(block + 5u LIBERA_CONTEXT_ARGS)),
        int(LiberaWorldFieldWord(block + 6u LIBERA_CONTEXT_ARGS)));
    float3 u = (p - lingerOrigin) / lingerCell - 0.5;
    if (u.x > -1.0 && u.y > -1.0 && u.z > -1.0 && u.x < float(lingerDims.x) && u.y < float(lingerDims.y) && u.z < float(lingerDims.z))
    {
        int3 i0 = int3(floor(u));
        float3 f = u - float3(i0);
        for (uint corner = 0u; corner < 8u; ++corner)
        {
            int3 c = i0 + int3(int(corner & 1u), int((corner >> 1u) & 1u), int((corner >> 2u) & 1u));
            float3 w3 = float3((corner & 1u) != 0u ? f.x : 1.0 - f.x, (corner & 2u) != 0u ? f.y : 1.0 - f.y,
                (corner & 4u) != 0u ? f.z : 1.0 - f.z);
            if (c.x < 0 || c.y < 0 || c.z < 0 || c.x >= lingerDims.x || c.y >= lingerDims.y || c.z >= lingerDims.z) continue;
            uint cellIndex = uint((c.z * lingerDims.y + c.y) * lingerDims.x + c.x);
            sum += LiberaWorldFieldFloat3(block + 8u + cellIndex * 4u LIBERA_CONTEXT_ARGS) * (w3.x * w3.y * w3.z);
        }
    }
    return sum;
}

// Density and temperature of a fluid's coarse cell in one float (liberafx::gpu::packFluidCell): 15 bits each.
uint LiberaWorldFieldPackPart(float value)
{
    return value >= 0.000030517578125 ? (asuint(min(value, 65504.0)) + 0x1000u - 0x38000000u) >> 13u : 0u;
}

float LiberaWorldFieldPackDensity(float density, float temperature)
{
    return asfloat(0x40000000u | (LiberaWorldFieldPackPart(density) << 15u) | LiberaWorldFieldPackPart(temperature));
}

float2 LiberaWorldFieldUnpackDensity(uint word)
{
    uint density = (word >> 15u) & 0x7fffu;
    uint temperature = word & 0x7fffu;
    return float2(density == 0u ? 0.0 : asfloat((density << 13u) + 0x38000000u),
        temperature == 0u ? 0.0 : asfloat((temperature << 13u) + 0x38000000u));
}

// Fluid Field (field-kinds.md §7.1): one fluid's header (world-to-grid rows 0..2, dims, cells offset (0: it stands
// still), velocity-to-world rows 0..2 with a word behind each: the first says that density and temperature share a float)
// read trilinearly at a world position; xyz the world velocity, w the density (-1 outside its box). Adds its temperature.
float4 LiberaWorldFieldFluid(uint header, float3 p, inout float temperature LIBERA_CONTEXT_PARAMS)
{
    float4 r0 = float4(LiberaWorldFieldFloat3(header LIBERA_CONTEXT_ARGS), LiberaWorldFieldFloat(header + 3u LIBERA_CONTEXT_ARGS));
    float4 r1 = float4(LiberaWorldFieldFloat3(header + 4u LIBERA_CONTEXT_ARGS), LiberaWorldFieldFloat(header + 7u LIBERA_CONTEXT_ARGS));
    float4 r2 = float4(LiberaWorldFieldFloat3(header + 8u LIBERA_CONTEXT_ARGS), LiberaWorldFieldFloat(header + 11u LIBERA_CONTEXT_ARGS));
    int3 dims = int3(int(LiberaWorldFieldWord(header + 12u LIBERA_CONTEXT_ARGS)), int(LiberaWorldFieldWord(header + 13u LIBERA_CONTEXT_ARGS)),
        int(LiberaWorldFieldWord(header + 14u LIBERA_CONTEXT_ARGS)));
    uint cells = LiberaWorldFieldWord(header + 15u LIBERA_CONTEXT_ARGS);
    float4 h = float4(p, 1.0);
    float3 g = float3(dot(r0, h), dot(r1, h), dot(r2, h));
    float3 size = float3(dims);
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    if (!(g.x >= 0.0 && g.y >= 0.0 && g.z >= 0.0 && g.x <= size.x && g.y <= size.y && g.z <= size.z)) return float4(0.0, 0.0, 0.0, -1.0);
    if (cells == 0u) return sum;
    float3 u = clamp(g - 0.5, float3(0.0, 0.0, 0.0), size - 1.0);
    int3 i0 = min(int3(floor(u)), dims - 1);
    float3 f = u - float3(i0);
    bool packed = LiberaWorldFieldWord(header + 19u LIBERA_CONTEXT_ARGS) != 0u;
    float heat = 0.0;
    for (uint corner = 0u; corner < 8u; ++corner)
    {
        int3 c = min(i0 + int3(int(corner & 1u), int((corner >> 1u) & 1u), int((corner >> 2u) & 1u)), dims - 1);
        float3 w3 = float3((corner & 1u) != 0u ? f.x : 1.0 - f.x, (corner & 2u) != 0u ? f.y : 1.0 - f.y,
            (corner & 4u) != 0u ? f.z : 1.0 - f.z);
        uint cellIndex = uint((c.z * dims.y + c.y) * dims.x + c.x);
        uint at = cells + cellIndex * 4u;
        uint word = LiberaWorldFieldWord(at + 3u LIBERA_CONTEXT_ARGS);
        float2 state = packed ? LiberaWorldFieldUnpackDensity(word) : float2(asfloat(word), 0.0);
        float weight = w3.x * w3.y * w3.z;
        sum += float4(LiberaWorldFieldFloat3(at LIBERA_CONTEXT_ARGS), state.x) * weight;
        heat += state.y * weight;
    }
    temperature += heat;
    return float4(dot(LiberaWorldFieldFloat3(header + 16u LIBERA_CONTEXT_ARGS), sum.xyz),
        dot(LiberaWorldFieldFloat3(header + 20u LIBERA_CONTEXT_ARGS), sum.xyz),
        dot(LiberaWorldFieldFloat3(header + 24u LIBERA_CONTEXT_ARGS), sum.xyz), max(0.0, sum.w));
}

// SDF Field (#111, docs/design/sdf.md; world_field::detail in LbWorldFieldSdf.cpp): the signed distance in the
// Field's local space. data: world-to-local rows (12 floats), then 16 floats a shape (op, primitive, smooth, 0,
// centre, 0, quaternion, size, 0) or a grid (origin, cell, dims as floats, 0, then one float a cell).
float LiberaWorldFieldSdfPrimitive(uint primitive, float3 p, float3 size)
{
    if (primitive == 0u) return length(p) - size.x;
    if (primitive == 1u)
    {
        float3 q = abs(p) - size;
        return length(max(q, float3(0.0, 0.0, 0.0))) + min(max(q.x, max(q.y, q.z)), 0.0);
    }
    if (primitive == 2u) return length(float3(p.x, p.y - clamp(p.y, -size.y, size.y), p.z)) - size.x;
    if (primitive == 3u)
    {
        float ring = length(float2(p.x, p.z)) - size.x;
        return length(float2(ring, p.y)) - size.y;
    }
    return p.y;
}

float LiberaWorldFieldSdfFold(uint op, float a, float b, float k)
{
    if (op == 0u || (op == 3u && k <= 0.0)) return min(a, b);
    if (op == 1u || (op == 4u && k <= 0.0)) return max(a, -b);
    if (op == 2u || (op == 5u && k <= 0.0)) return max(a, b);
    if (op == 3u)
    {
        float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
        return b + (a - b) * h - k * h * (1.0 - h);
    }
    if (op == 4u)
    {
        float h = clamp(0.5 - 0.5 * (b + a) / k, 0.0, 1.0);
        return a + (-b - a) * h + k * h * (1.0 - h);
    }
    float h = clamp(0.5 - 0.5 * (b - a) / k, 0.0, 1.0);
    return b + (a - b) * h + k * h * (1.0 - h);
}

float LiberaWorldFieldSdfLocal(uint source, uint count, uint data, float3 q LIBERA_CONTEXT_PARAMS)
{
    uint at = data + 12u;
    if (source == 0u)
    {
        float distance = 1e30;
        LIBERA_LOOP for (uint i = 0u; i < count && i < 32u; ++i)
        {
            uint s = at + i * 16u;
            float4 rotation = float4(LiberaWorldFieldFloat3(s + 8u LIBERA_CONTEXT_ARGS), LiberaWorldFieldFloat(s + 11u LIBERA_CONTEXT_ARGS));
            float3 v = q - LiberaWorldFieldFloat3(s + 4u LIBERA_CONTEXT_ARGS);
            // v rotated by the quaternion's inverse.
            float3 axis = -rotation.xyz;
            float3 t = 2.0 * cross(axis, v);
            float3 local = v + rotation.w * t + cross(axis, t);
            float d = LiberaWorldFieldSdfPrimitive(uint(LiberaWorldFieldFloat(s + 1u LIBERA_CONTEXT_ARGS)), local,
                LiberaWorldFieldFloat3(s + 12u LIBERA_CONTEXT_ARGS));
            distance = i == 0u ? d : LiberaWorldFieldSdfFold(uint(LiberaWorldFieldFloat(s LIBERA_CONTEXT_ARGS)), distance, d,
                LiberaWorldFieldFloat(s + 2u LIBERA_CONTEXT_ARGS));
        }
        return distance;
    }
    // Baked grid: trilinear on cell centres; beyond the outer centres, the value there plus the distance to it.
    float3 low = LiberaWorldFieldFloat3(at LIBERA_CONTEXT_ARGS);
    float cell = LiberaWorldFieldFloat(at + 3u LIBERA_CONTEXT_ARGS);
    float3 size = LiberaWorldFieldFloat3(at + 4u LIBERA_CONTEXT_ARGS);
    int3 dims = int3(size);
    float3 clamped = clamp(q, low + 0.5 * cell, low + size * cell - 0.5 * cell);
    float3 u = clamp((clamped - low) / cell - 0.5, float3(0.0, 0.0, 0.0), size - 1.0);
    int3 i0 = min(int3(floor(u)), dims - 1);
    u -= float3(i0);
    float value = 0.0;
    LIBERA_LOOP for (uint corner = 0u; corner < 8u; ++corner)
    {
        int3 high = int3(int(corner & 1u), int((corner >> 1u) & 1u), int((corner >> 2u) & 1u));
        int3 c = min(i0 + high, dims - 1);
        float3 w3 = lerp(1.0 - u, u, float3(high));
        float weight = w3.x * w3.y * w3.z;
        if (weight != 0.0) value += LiberaWorldFieldFloat(at + 8u + uint((c.z * dims.y + c.y) * dims.x + c.x) LIBERA_CONTEXT_ARGS) * weight;
    }
    return value + length(q - clamped);
}

// A Field's whole sample at a world position (no Composite: LiberaWorldFieldRead folds those), world space.
LiberaWorldFieldSample LiberaWorldFieldEvaluate(uint field, float3 p LIBERA_CONTEXT_PARAMS)
{
    uint d = 32u + field * 24u;
    uint kind = LiberaWorldFieldWord(d LIBERA_CONTEXT_ARGS);
    uint shape = LiberaWorldFieldWord(d + 1u LIBERA_CONTEXT_ARGS);
    uint flags = LiberaWorldFieldWord(d + 2u LIBERA_CONTEXT_ARGS);
    float radius = LiberaWorldFieldFloat(d + 3u LIBERA_CONTEXT_ARGS);
    uint count = LiberaWorldFieldWord(d + 4u LIBERA_CONTEXT_ARGS);
    uint data = LiberaWorldFieldWord(d + 5u LIBERA_CONTEXT_ARGS);
    uint cellStart = LiberaWorldFieldWord(d + 6u LIBERA_CONTEXT_ARGS);
    uint cellItems = LiberaWorldFieldWord(d + 7u LIBERA_CONTEXT_ARGS);
    float3 origin = LiberaWorldFieldFloat3(d + 8u LIBERA_CONTEXT_ARGS);
    float cell = LiberaWorldFieldFloat(d + 11u LIBERA_CONTEXT_ARGS);
    uint3 dims = uint3(LiberaWorldFieldWord(d + 12u LIBERA_CONTEXT_ARGS), LiberaWorldFieldWord(d + 13u LIBERA_CONTEXT_ARGS),
        LiberaWorldFieldWord(d + 14u LIBERA_CONTEXT_ARGS));

    float influence = 0.0;
    float fluidDensity = 0.0; // kind 8 only: not cut at 1
    float temperature = 0.0;  // kind 8 only
    float inside = 0.0;
    float distanceOut = radius;
    float found = 0.0;
    float along = 0.0;
    float captured = 0.0;
    float sinceCaptured = 0.0;
    float captureOrder = 0.0;
    float4 carried = float4(0.0, 0.0, 0.0, 0.0);
    float4 channels = float4(0.0, 0.0, 0.0, 0.0);
    float3 worldDirection = float3(0.0, 0.0, 0.0);
    float3 worldForce = float3(0.0, 0.0, 0.0);
    float3 worldNearest = p;
    float3 worldTangent = float3(0.0, 0.0, 0.0);
    float3 worldVelocity = float3(0.0, 0.0, 0.0);
    bool hasTangent = false;
    // Readers of published Fields / external shapes: 0 add, 1 strongest, 2 weakest.
    uint combine = LiberaWorldFieldWord(d + 18u LIBERA_CONTEXT_ARGS);
    float chosen = 0.0;
    bool any = false;

    if (kind == 1u && shape == 1u)
    {
        // Ribbon: nearest segment within radius, at most 4096 segments visited (over budget reads as outside).
        bool overlaps = count > 0u && radius > 0.0;
        uint3 lo = uint3(0u, 0u, 0u);
        uint3 hi = uint3(0u, 0u, 0u);
        LIBERA_UNROLL for (uint axis = 0u; axis < 3u; ++axis)
        {
            float a = (p[axis] - radius - origin[axis]) / cell;
            float b = (p[axis] + radius - origin[axis]) / cell;
            if (b < 0.0 || a > float(dims[axis])) overlaps = false;
            lo[axis] = uint(clamp(floor(a), 0.0, float(dims[axis]) - 1.0));
            hi[axis] = uint(clamp(floor(b), 0.0, float(dims[axis]) - 1.0));
        }
        float best = 3.402823e38;
        uint nearest = 0u;
        float nearestT = 0.0;
        uint visited = 0u;
        bool overBudget = false;
        if (overlaps)
        {
            LIBERA_LOOP for (uint z = lo.z; z <= hi.z; ++z)
            LIBERA_LOOP for (uint y = lo.y; y <= hi.y; ++y)
            LIBERA_LOOP for (uint x = lo.x; x <= hi.x; ++x)
            {
                uint c = (z * dims.y + y) * dims.x + x;
                uint end = LiberaWorldFieldWord(cellStart + c + 1u LIBERA_CONTEXT_ARGS);
                LIBERA_LOOP for (uint member = LiberaWorldFieldWord(cellStart + c LIBERA_CONTEXT_ARGS); member < end && !overBudget; ++member)
                {
                    visited += 1u;
                    if (visited > 4096u) { overBudget = true; break; }
                    uint segment = LiberaWorldFieldWord(cellItems + member LIBERA_CONTEXT_ARGS);
                    float3 sa = LiberaWorldFieldFloat3(data + segment * 8u LIBERA_CONTEXT_ARGS);
                    float3 ab = LiberaWorldFieldFloat3(data + segment * 8u + 4u LIBERA_CONTEXT_ARGS) - sa;
                    float denominator = dot(ab, ab);
                    float t = denominator > 0.0 ? clamp(dot(p - sa, ab) / denominator, 0.0, 1.0) : 0.0;
                    float gap = length(sa + ab * t - p);
                    if (gap < best) { best = gap; nearest = segment; nearestT = t; }
                }
            }
        }
        if (!overBudget && overlaps && best <= radius)
        {
            float3 sa = LiberaWorldFieldFloat3(data + nearest * 8u LIBERA_CONTEXT_ARGS);
            float3 ab = LiberaWorldFieldFloat3(data + nearest * 8u + 4u LIBERA_CONTEXT_ARGS) - sa;
            float segmentLength = length(ab);
            float total = LiberaWorldFieldFloat(d + 15u LIBERA_CONTEXT_ARGS);
            inside = 1.0;
            found = 1.0;
            influence = saturate(1.0 - best / radius);
            distanceOut = best;
            along = total > 0.0 ? (LiberaWorldFieldFloat(data + nearest * 8u + 3u LIBERA_CONTEXT_ARGS) + segmentLength * nearestT) / total : 0.0;
            worldDirection = best > 0.0 ? (sa + ab * nearestT - p) / best : float3(0.0, 0.0, 0.0);
            worldNearest = p + worldDirection * best;
            worldTangent = segmentLength > 0.0 ? ab / segmentLength : float3(0.0, 0.0, 0.0);
            hasTangent = true;
            if ((flags & 8u) != 0u)
            {
                // Line Velocity Field (#350): the velocities at the segment's two ends (word 23), mixed at the nearest place.
                uint ends = LiberaWorldFieldWord(d + 23u LIBERA_CONTEXT_ARGS) + nearest * 8u;
                worldVelocity = lerp(LiberaWorldFieldFloat3(ends LIBERA_CONTEXT_ARGS), LiberaWorldFieldFloat3(ends + 4u LIBERA_CONTEXT_ARGS), nearestT);
                worldForce = worldVelocity * LiberaWorldFieldFloat(d + 19u LIBERA_CONTEXT_ARGS);
            }
        }
    }
    else if (kind == 1u && count > 0u)
    {
        // Points: every point within radius in the overlapping cells; the nearest wins (later on ties).
        float best = radius * radius;
        bool hit = false;
        uint nearestIndex = 0u;
        bool overlaps = true;
        uint3 lo = uint3(0u, 0u, 0u);
        uint3 hi = uint3(0u, 0u, 0u);
        LIBERA_UNROLL for (uint axis = 0u; axis < 3u; ++axis)
        {
            float lowCell = floor((p[axis] - radius - origin[axis]) / cell);
            float highCell = floor((p[axis] + radius - origin[axis]) / cell);
            if (!(highCell >= 0.0) || !(lowCell <= float(dims[axis]) - 1.0)) overlaps = false;
            lo[axis] = uint(max(lowCell, 0.0));
            hi[axis] = uint(min(highCell, float(dims[axis]) - 1.0));
        }
        uint visited = 0u;
        if (overlaps)
        {
            LIBERA_LOOP for (uint z = lo.z; z <= hi.z; ++z)
            LIBERA_LOOP for (uint y = lo.y; y <= hi.y; ++y)
            LIBERA_LOOP for (uint x = lo.x; x <= hi.x; ++x)
            {
                uint c = (z * dims.y + y) * dims.x + x;
                uint end = LiberaWorldFieldWord(cellStart + c + 1u LIBERA_CONTEXT_ARGS);
                LIBERA_LOOP for (uint item = LiberaWorldFieldWord(cellStart + c LIBERA_CONTEXT_ARGS); item < end && visited < 65536u; ++item)
                {
                    visited += 1u;
                    uint index = LiberaWorldFieldWord(cellItems + item LIBERA_CONTEXT_ARGS);
                    float3 q = LiberaWorldFieldFloat3(data + index * 4u LIBERA_CONTEXT_ARGS);
                    float3 delta = q - p;
                    float squared = dot(delta, delta);
                    if (squared > radius * radius) continue;
                    found += 1.0;
                    if (squared <= best) { best = squared; hit = true; nearestIndex = index; worldNearest = q; }
                }
            }
        }
        if (hit)
        {
            float gap = sqrt(best);
            inside = 1.0;
            distanceOut = gap;
            influence = saturate(1.0 - gap / radius);
            uint packedColor = LiberaWorldFieldWord(data + nearestIndex * 4u + 3u LIBERA_CONTEXT_ARGS);
            carried = float4(float(packedColor & 255u), float((packedColor >> 8u) & 255u), float((packedColor >> 16u) & 255u),
                float(packedColor >> 24u)) / 255.0;
            uint capture = LiberaWorldFieldWord(d + 16u LIBERA_CONTEXT_ARGS);
            if ((flags & 1u) != 0u)
            {
                uint rank = LiberaWorldFieldWord(capture + nearestIndex * 2u LIBERA_CONTEXT_ARGS);
                if (rank != 0xffffffffu)
                {
                    captured = 1.0;
                    captureOrder = float(rank);
                    sinceCaptured = LiberaWorldFieldFloat(d + 17u LIBERA_CONTEXT_ARGS) - LiberaWorldFieldFloat(capture + nearestIndex * 2u + 1u LIBERA_CONTEXT_ARGS);
                }
            }
            if (gap > 0.0) worldDirection = (worldNearest - p) / gap;
        }
    }
    else if (kind == 2u || kind == 3u)
    {
        // Published Fields (24 floats each): core distance, nearest core point, combined force.
        LIBERA_LOOP for (uint i = 0u; i < count && i < 4096u; ++i)
        {
            uint a = data + i * 24u;
            float3 at = LiberaWorldFieldFloat3(a LIBERA_CONTEXT_ARGS);
            float reach = LiberaWorldFieldFloat(a + 3u LIBERA_CONTEXT_ARGS);
            float3 axis0 = LiberaWorldFieldFloat3(a + 4u LIBERA_CONTEXT_ARGS);
            float strength = LiberaWorldFieldFloat(a + 7u LIBERA_CONTEXT_ARGS);
            float3 axis1 = LiberaWorldFieldFloat3(a + 8u LIBERA_CONTEXT_ARGS);
            float coreShape = LiberaWorldFieldFloat(a + 11u LIBERA_CONTEXT_ARGS);
            float3 axis2 = LiberaWorldFieldFloat3(a + 12u LIBERA_CONTEXT_ARGS);
            float mode = LiberaWorldFieldFloat(a + 15u LIBERA_CONTEXT_ARGS);
            float3 extent = LiberaWorldFieldFloat3(a + 16u LIBERA_CONTEXT_ARGS);
            float shell = LiberaWorldFieldFloat(a + 19u LIBERA_CONTEXT_ARGS);
            float3 pushAxis = LiberaWorldFieldFloat3(a + 20u LIBERA_CONTEXT_ARGS);
            float3 core = at;
            float3 r = p - at;
            if (coreShape > 1.5) core += axis1 * clamp(dot(r, axis1), -extent.y, extent.y); // capsule: a segment along Y
            else if (coreShape > 0.5)
                core += axis0 * clamp(dot(r, axis0), -extent.x, extent.x) + axis1 * clamp(dot(r, axis1), -extent.y, extent.y) +
                    axis2 * clamp(dot(r, axis2), -extent.z, extent.z);
            float3 delta = core - p;
            float gap = length(delta);
            if (!(gap < reach)) continue;
            float weight = 1.0 - gap / reach;
            if (shell > 0.0 && shell < reach)
            {
                // A shell: strongest halfway through the band [reach - shell, reach].
                weight = 1.0 - abs(gap - (reach - shell * 0.5)) / (shell * 0.5);
                if (!(weight > 0.0)) continue;
            }
            float3 push = float3(0.0, 0.0, 0.0);
            if (mode > 1.5) push = LiberaWorldFieldNormalize(cross(pushAxis, p - at));
            else if (mode > 0.5) push = pushAxis;
            else if (gap > 0.0) push = delta / gap;
            else push = LiberaWorldFieldNormalize(at - p);
            push *= strength * weight;
            inside = 1.0;
            found += 1.0;
            if (gap < distanceOut || found == 1.0) { distanceOut = gap; worldNearest = core; }
            float measure = weight * abs(strength);
            if (combine == 0u) { influence = max(influence, weight); worldForce += push; }
            else if (!any || (combine == 1u ? measure > chosen : measure < chosen))
            {
                any = true;
                chosen = measure;
                influence = weight;
                worldForce = push;
            }
        }
        if (inside != 0.0 && distanceOut > 0.0) worldDirection = (worldNearest - p) / distanceOut;
        // Lingering wind (cornerHash grid): trilinear lookup of the block at word 20, added to Force.
        uint block = LiberaWorldFieldWord(d + 20u LIBERA_CONTEXT_ARGS);
        if (block != 0u) worldForce += LiberaWorldFieldGrid(block, p LIBERA_CONTEXT_ARGS);
    }
    else if (kind == 4u)
    {
        // External shapes (24 floats each, actor-field.md §2.5): signed distance to the nearest surface, outward
        // normal; the push goes out along the normal (word 21 = 0) or around the shape's axis (2), scaled by the
        // node's strength x the shape's (word 19 of the shape). The nearest shape gives Velocity and Channels.
        float nodeStrength = LiberaWorldFieldFloat(d + 19u LIBERA_CONTEXT_ARGS);
        bool around = LiberaWorldFieldWord(d + 21u LIBERA_CONTEXT_ARGS) == 2u;
        float best = 3.402823e38;
        LIBERA_LOOP for (uint i = 0u; i < count && i < 4096u; ++i)
        {
            uint e = data + i * 24u;
            float3 center = LiberaWorldFieldFloat3(e LIBERA_CONTEXT_ARGS);
            float type = LiberaWorldFieldFloat(e + 3u LIBERA_CONTEXT_ARGS);
            float3 axis0 = LiberaWorldFieldFloat3(e + 4u LIBERA_CONTEXT_ARGS);
            float3 axis1 = LiberaWorldFieldFloat3(e + 8u LIBERA_CONTEXT_ARGS);
            float3 axis2 = LiberaWorldFieldFloat3(e + 12u LIBERA_CONTEXT_ARGS);
            float3 extent = float3(LiberaWorldFieldFloat(e + 7u LIBERA_CONTEXT_ARGS), LiberaWorldFieldFloat(e + 11u LIBERA_CONTEXT_ARGS),
                LiberaWorldFieldFloat(e + 15u LIBERA_CONTEXT_ARGS));
            float3 r = p - center;
            float3 l = float3(dot(r, axis0), dot(r, axis1), dot(r, axis2));
            float gap = 0.0;
            float3 normal = axis2;
            float3 surface = center;
            if (type > 1.5)
            {
                float3 q = clamp(l, -extent, extent);
                float3 outside = l - q;
                float outsideLength = length(outside);
                if (outsideLength > 0.0)
                {
                    float3 n = outside / outsideLength;
                    normal = axis0 * n.x + axis1 * n.y + axis2 * n.z;
                    surface = center + axis0 * q.x + axis1 * q.y + axis2 * q.z;
                    gap = outsideLength;
                }
                else
                {
                    // Nearest face, without dynamic vector indexing (D3D11 cannot keep the loop otherwise).
                    float3 room = extent - abs(l);
                    float3 pick = room.x <= room.y && room.x <= room.z ? float3(1.0, 0.0, 0.0)
                        : (room.y <= room.z ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0));
                    float3 n = pick * float3(l.x < 0.0 ? -1.0 : 1.0, l.y < 0.0 ? -1.0 : 1.0, l.z < 0.0 ? -1.0 : 1.0);
                    float3 s = l * (float3(1.0, 1.0, 1.0) - pick) + n * extent;
                    normal = axis0 * n.x + axis1 * n.y + axis2 * n.z;
                    surface = center + axis0 * s.x + axis1 * s.y + axis2 * s.z;
                    gap = -dot(room, pick);
                }
            }
            else
            {
                float3 core = center;
                if (type > 0.5) core += axis2 * clamp(l.z, -extent.z, extent.z);
                float3 offset = p - core;
                float outLength = length(offset);
                normal = outLength > 0.0 ? offset / outLength : axis2;
                surface = core + normal * extent.x;
                gap = outLength - extent.x;
            }
            if (!(gap < radius)) continue;
            float weight = gap <= 0.0 ? 1.0 : 1.0 - gap / radius;
            float strength = nodeStrength * LiberaWorldFieldFloat(e + 19u LIBERA_CONTEXT_ARGS);
            float3 pushDirection = normal;
            if (around)
            {
                float3 turn = cross(axis2, normal);
                float turnLength = length(turn);
                pushDirection = turnLength > 0.000001 ? turn / turnLength : float3(0.0, 0.0, 0.0);
            }
            float3 push = pushDirection * strength * weight;
            found += 1.0;
            if (gap < best)
            {
                best = gap;
                worldNearest = surface;
                worldDirection = normal;
                worldVelocity = LiberaWorldFieldFloat3(e + 16u LIBERA_CONTEXT_ARGS);
                channels = float4(LiberaWorldFieldFloat3(e + 20u LIBERA_CONTEXT_ARGS), LiberaWorldFieldFloat(e + 23u LIBERA_CONTEXT_ARGS));
            }
            float measure = weight * abs(strength);
            if (combine == 0u) { influence = max(influence, weight); worldForce += push; }
            else if (!any || (combine == 1u ? measure > chosen : measure < chosen))
            {
                any = true;
                chosen = measure;
                influence = weight;
                worldForce = push;
            }
        }
        if (found > 0.0)
        {
            distanceOut = best;
            inside = best <= 0.0 ? 1.0 : 0.0;
        }
    }
    else if (kind == 6u)
    {
        // Procedural (docs/design/field-kinds.md): shape = pattern; end at 4..6, origin at 8..10.
        float strength = LiberaWorldFieldFloat(d + 19u LIBERA_CONTEXT_ARGS);
        float3 endVector = LiberaWorldFieldFloat3(d + 4u LIBERA_CONTEXT_ARGS);
        float3 r = p - origin;
        if (shape == 0u)
        {
            float drift = LiberaWorldFieldFloat(d + 14u LIBERA_CONTEXT_ARGS) * LiberaWorldFieldFloat(d + 17u LIBERA_CONTEXT_ARGS);
            float3 q = r * cell + float3(drift, drift, drift); // word 11 = frequency
            int octaves = int(dims.x);                          // word 12
            uint seed = dims.y;                                 // word 13
            worldForce = LiberaWorldFieldCurl(q, seed, octaves, 0.5) * strength;
            worldDirection = LiberaWorldFieldNormalize(worldForce);
            influence = (LiberaWorldFieldFbm(q, LiberaWorldFieldHash(seed ^ 0x5bd1e995u), octaves, 0.5) + 1.0) * 0.5;
            inside = 1.0;
            found = 1.0;
            distanceOut = 0.0;
        }
        else if (shape == 1u)
        {
            float squared = dot(endVector, endVector);
            float raw = squared > 0.0 ? dot(r, endVector) / squared : 0.0;
            float t = clamp(raw, 0.0, 1.0);
            float endLength = sqrt(squared);
            worldNearest = origin + endVector * t;
            worldDirection = endLength > 0.0 ? endVector / endLength : float3(0.0, 0.0, 0.0);
            worldTangent = worldDirection;
            hasTangent = endLength > 0.0;
            worldForce = worldDirection * (strength * t);
            influence = t;
            along = t;
            inside = raw >= 0.0 && raw <= 1.0 ? 1.0 : 0.0;
            found = 1.0;
            distanceOut = length(p - worldNearest);
        }
        else
        {
            float gap = length(r);
            float weight = gap < radius ? LiberaMathPow(1.0 - gap / radius, LiberaWorldFieldFloat(d + 15u LIBERA_CONTEXT_ARGS)) : 0.0;
            worldDirection = gap > 0.0 ? r / gap : float3(0.0, 0.0, 0.0);
            worldForce = worldDirection * (strength * weight);
            worldNearest = origin;
            influence = weight;
            inside = gap <= radius ? 1.0 : 0.0;
            found = inside;
            distanceOut = gap;
        }
    }
    else if (kind == 7u)
    {
        // Simulation: the velocity grid the CPU stepped, packed as a lingering wind block at word 20.
        uint block = LiberaWorldFieldWord(d + 20u LIBERA_CONTEXT_ARGS);
        if (block != 0u)
        {
            worldVelocity = LiberaWorldFieldGrid(block, p LIBERA_CONTEXT_ARGS);
            float3 low = LiberaWorldFieldFloat3(block LIBERA_CONTEXT_ARGS);
            float3 size = float3(float(LiberaWorldFieldWord(block + 4u LIBERA_CONTEXT_ARGS)), float(LiberaWorldFieldWord(block + 5u LIBERA_CONTEXT_ARGS)),
                float(LiberaWorldFieldWord(block + 6u LIBERA_CONTEXT_ARGS))) * LiberaWorldFieldFloat(block + 3u LIBERA_CONTEXT_ARGS);
            float3 high = low + size;
            inside = p.x >= low.x && p.y >= low.y && p.z >= low.z && p.x <= high.x && p.y <= high.y && p.z <= high.z ? 1.0 : 0.0;
            found = inside;
            distanceOut = inside > 0.5 ? 0.0 : radius;
        }
        float speed = length(worldVelocity);
        worldForce = worldVelocity * LiberaWorldFieldFloat(d + 19u LIBERA_CONTEXT_ARGS);
        worldDirection = speed > 0.0 ? worldVelocity / speed : float3(0.0, 0.0, 0.0);
        influence = min(1.0, speed);
    }
    else if (kind == 9u)
    {
        // SDF Field: signed distance (world metres), outward normal, nearest surface point, force by mode.
        float3 q = LiberaWorldFieldPoint(data, p LIBERA_CONTEXT_ARGS);
        float step = shape == 1u ? 0.5 * LiberaWorldFieldFloat(data + 15u LIBERA_CONTEXT_ARGS) : 1e-3;
        // The distance and its six neighbours from one call site (#195): seven inlined copies of the SDF made every
        // shader that reads World Fields take minutes to compile. Sample 0 is q; 1-6 are +x, -x, +y, -y, +z, -z.
        float local = 0.0;
        float3 plus = float3(0.0, 0.0, 0.0);
        float3 minus = float3(0.0, 0.0, 0.0);
        LIBERA_LOOP for (uint probe = 0u; probe < 7u; ++probe)
        {
            uint axis = (probe - 1u) / 2u;
            float3 offset = axis == 0u ? float3(step, 0.0, 0.0) : axis == 1u ? float3(0.0, step, 0.0) : float3(0.0, 0.0, step);
            float3 at = probe == 0u ? q : (probe % 2u == 1u ? q + offset : q - offset);
            float value = LiberaWorldFieldSdfLocal(shape, count, data, at LIBERA_CONTEXT_ARGS);
            if (probe == 0u) local = value;
            else if (probe % 2u == 1u) plus = float3(axis == 0u ? value : plus.x, axis == 1u ? value : plus.y, axis == 2u ? value : plus.z);
            else minus = float3(axis == 0u ? value : minus.x, axis == 1u ? value : minus.y, axis == 2u ? value : minus.z);
        }
        float3 gradient = float3(plus.x - minus.x, plus.y - minus.y, plus.z - minus.z);
        // To world by the transpose of the world-to-local rows.
        float3 normal = LiberaWorldFieldFloat3(data LIBERA_CONTEXT_ARGS) * gradient.x + LiberaWorldFieldFloat3(data + 4u LIBERA_CONTEXT_ARGS) * gradient.y +
            LiberaWorldFieldFloat3(data + 8u LIBERA_CONTEXT_ARGS) * gradient.z;
        float normalLength = length(normal);
        normal = normalLength > 1e-12 ? normal / normalLength : float3(0.0, 1.0, 0.0);
        float signedDistance = local * LiberaWorldFieldFloat(d + 11u LIBERA_CONTEXT_ARGS);
        influence = signedDistance <= 0.0 ? 1.0 : max(0.0, 1.0 - signedDistance / radius);
        inside = signedDistance <= 0.0 ? 1.0 : 0.0;
        found = influence > 0.0 ? 1.0 : 0.0;
        distanceOut = signedDistance;
        worldDirection = normal;
        worldNearest = p - normal * signedDistance;
        uint mode = LiberaWorldFieldWord(d + 6u LIBERA_CONTEXT_ARGS);
        float3 push = float3(0.0, 0.0, 0.0);
        if (mode == 0u) push = normal;
        else if (mode == 1u) push = -normal * clamp((signedDistance - LiberaWorldFieldFloat(d + 7u LIBERA_CONTEXT_ARGS)) / radius, -1.0, 1.0);
        else if (mode == 2u)
        {
            float3 flowDirection = LiberaWorldFieldFloat3(d + 8u LIBERA_CONTEXT_ARGS);
            float3 tangent = flowDirection - normal * dot(flowDirection, normal);
            float tangentLength = length(tangent);
            push = tangentLength > 1e-9 ? tangent / tangentLength : float3(0.0, 0.0, 0.0);
        }
        worldForce = push * (LiberaWorldFieldFloat(d + 19u LIBERA_CONTEXT_ARGS) * influence);
    }
    else if (kind == 8u)
    {
        // Fluid Field: the engines' fluid grids; velocities and temperatures add, the strongest density is the influence.
        for (uint i = 0u; i < count; ++i)
        {
            float4 v = LiberaWorldFieldFluid(data + i * 28u, p, temperature LIBERA_CONTEXT_ARGS);
            if (v.w < 0.0) continue;
            worldVelocity += v.xyz;
            fluidDensity = max(fluidDensity, v.w);
            found += 1.0;
        }
        inside = found > 0.0 ? 1.0 : 0.0;
        distanceOut = inside > 0.5 ? 0.0 : radius;
        float speed = length(worldVelocity);
        worldForce = worldVelocity * LiberaWorldFieldFloat(d + 19u LIBERA_CONTEXT_ARGS);
        worldDirection = speed > 0.0 ? worldVelocity / speed : float3(0.0, 0.0, 0.0);
        influence = min(1.0, fluidDensity);
    }

    // A Derived Field (flag 4) pulls toward its nearest point / line; a Curve Field (#105) also flows along the line
    // (word 21) and swirls around it (word 22).
    if (kind == 1u && (flags & 4u) != 0u)
    {
        float3 lineTangent = hasTangent ? worldTangent : float3(0.0, 0.0, 0.0);
        worldForce = (worldDirection * LiberaWorldFieldFloat(d + 19u LIBERA_CONTEXT_ARGS) +
            lineTangent * LiberaWorldFieldFloat(d + 21u LIBERA_CONTEXT_ARGS) +
            cross(lineTangent, worldDirection) * LiberaWorldFieldFloat(d + 22u LIBERA_CONTEXT_ARGS)) * influence;
    }
    LiberaWorldFieldSample result;
    result.influence = influence;
    result.inside = inside;
    result.distance = distanceOut;
    result.count = found;
    result.along = along;
    result.captured = captured;
    result.sinceCaptured = sinceCaptured;
    result.captureOrder = captureOrder;
    result.hasTangent = hasTangent ? 1.0 : 0.0;
    result.direction = worldDirection;
    result.nearest = worldNearest;
    result.force = worldForce;
    result.tangent = worldTangent;
    result.velocity = worldVelocity;
    result.density = kind == 8u ? fluidDensity : influence;
    result.temperature = temperature;
    result.color = carried;
    result.channels = channels;
    return result;
}

// One Composite fold (world_field::detail::combine): a = op(a, b), Blend at t, Multiply with the mask t.
// op: 0 Add, 1 Multiply, 2 Blend, 3 Max, 4 Min (by influence).
LiberaWorldFieldSample LiberaWorldFieldCombine(LiberaWorldFieldSample a, LiberaWorldFieldSample b, uint op, float t)
{
    LiberaWorldFieldSample result = a;
    if (op == 0u)
    {
        if (b.distance < a.distance) result = b;
        result.force = a.force + b.force;
        result.velocity = a.velocity + b.velocity;
        result.influence = max(a.influence, b.influence);
        result.density = max(a.density, b.density);
        result.temperature = a.temperature + b.temperature;
        result.inside = max(a.inside, b.inside);
        result.count = a.count + b.count;
        result.distance = min(a.distance, b.distance);
    }
    else if (op == 1u)
    {
        result.force = a.force * t;
        result.velocity = a.velocity * t;
        result.influence = a.influence * t;
        result.density = a.density * t;
        result.temperature = a.temperature * t;
        result.inside = min(a.inside, b.inside);
    }
    else if (op == 2u)
    {
        t = clamp(t, 0.0, 1.0);
        if (t >= 0.5) result = b;
        result.force = lerp(a.force, b.force, t);
        result.velocity = lerp(a.velocity, b.velocity, t);
        result.influence = lerp(a.influence, b.influence, t);
        result.density = lerp(a.density, b.density, t);
        result.temperature = lerp(a.temperature, b.temperature, t);
        result.inside = lerp(a.inside, b.inside, t);
        result.count = lerp(a.count, b.count, t);
        result.distance = lerp(a.distance, b.distance, t);
        result.along = lerp(a.along, b.along, t);
        result.color = lerp(a.color, b.color, t);
        result.channels = lerp(a.channels, b.channels, t);
    }
    else if (op == 3u) { if (b.influence > a.influence) result = b; }
    else if (op == 4u) { if (b.influence < a.influence) result = b; }
    return result;
}

// One output of Field `field` at an effect-space position. selector: 0 influence,
// 1 inside, 2 distance, 3 count, 4 direction, 7 nearest, 10 force, 13 along,
// 14 tangent, 17 captured, 18 since captured, 19 capture order, 20 velocity
// (external shapes, Simulation), 23 the nearest point's carried colour (RGBA8 in the point's
// fourth word, #103), 27 the nearest external shape's channels (#100), 31 density, 32 temperature. Scalars are in x.
float4 LiberaWorldFieldRead(uint field, uint selector, float3 effectPosition LIBERA_CONTEXT_PARAMS)
{
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    // Offsets come from the trusted native packer; only the header is checked here.
    if (LIBERA_CONST(WorldFieldWordCount) < 32u || LiberaWorldFieldWord(0u LIBERA_CONTEXT_ARGS) != 0x3146574Cu ||
        field >= LiberaWorldFieldWord(1u LIBERA_CONTEXT_ARGS)) return zero;
    float3 p = LiberaWorldFieldPoint(2u, effectPosition LIBERA_CONTEXT_ARGS);
    uint d = 32u + field * 24u;
    // Every evaluation goes through one call site (#195): LiberaWorldFieldEvaluate is large, and each inlined copy
    // added minutes to the compile of every shader that reads World Fields.
    // Composite: a list of readings: first, then up to 8 steps of 4 words (op + 256 * by, b, weight or 0xffffffff, blend). In
    // the order of the list, reading 0 is the first Field; step i has reading 1 + 2i, its weight Field (skipped for a fixed
    // blend), and 2 + 2i, its b.
    // Carry (step `carry` from 1; words 5, b, phase, seconds): everything before it is read twice, where the velocity of its b
    // has carried it from. So the order is: that velocity, the readings before the Carry at one place and again at the other,
    // the mix of both, and the readings after it.
    bool composite = LiberaWorldFieldWord(d LIBERA_CONTEXT_ARGS) == 5u;
    uint steps = composite ? min(LiberaWorldFieldWord(d + 4u LIBERA_CONTEXT_ARGS), 8u) : 0u;
    uint stepData = composite ? LiberaWorldFieldWord(d + 5u LIBERA_CONTEXT_ARGS) : 0u;
    uint carry = composite ? min(LiberaWorldFieldWord(d + 7u LIBERA_CONTEXT_ARGS), steps) : 0u;
    uint carryWord = carry > 0u ? stepData + (carry - 1u) * 4u : 0u;
    uint before = carry > 0u ? 2u * carry - 1u : 0u; // the readings before the Carry, once
    uint count = carry > 0u ? 2u * before + 2u * (steps - carry) + 2u : 1u + 2u * steps;
    float phase = carry > 0u ? LiberaWorldFieldFloat(carryWord + 2u LIBERA_CONTEXT_ARGS) : 0.0;
    float seconds = carry > 0u ? LiberaWorldFieldFloat(carryWord + 3u LIBERA_CONTEXT_ARGS) : 0.0;
    float3 flow = float3(0.0, 0.0, 0.0);
    LiberaWorldFieldSample s = LiberaWorldFieldEmptySample();
    LiberaWorldFieldSample early = s;
    float t = 0.0;
    LIBERA_LOOP for (uint e = 0u; e < count; ++e)
    {
        bool readsFlow = carry > 0u && e == 0u;
        bool mixes = carry > 0u && e == 2u * before + 1u;
        bool second = carry > 0u && e > before && !mixes;
        uint reading = readsFlow || mixes ? 0u : e; // its number in the order of the list
        float3 at = p;
        if (carry > 0u && !readsFlow && !mixes)
        {
            if (e > 2u * before) reading = e - before; // after the Carry, whose own two numbers the flow and the mix take
            else
            {
                reading = second ? e - 1u - before : e - 1u;
                float turn = second ? phase + 0.5 : phase;
                at = p - flow * ((turn - floor(turn)) * seconds);
            }
        }
        uint stepWord = reading > 0u ? stepData + ((reading - 1u) / 2u) * 4u : 0u;
        bool weightStep = reading > 0u && (reading - 1u) % 2u == 0u;
        uint target = field;
        if (readsFlow) target = LiberaWorldFieldWord(carryWord + 1u LIBERA_CONTEXT_ARGS);
        else if (reading > 0u) target = LiberaWorldFieldWord(stepWord + (weightStep ? 2u : 1u) LIBERA_CONTEXT_ARGS);
        else if (composite) target = LiberaWorldFieldWord(d + 6u LIBERA_CONTEXT_ARGS);
        if (weightStep && target == 0xffffffffu)
        {
            t = LiberaWorldFieldFloat(stepWord + 3u LIBERA_CONTEXT_ARGS);
            continue;
        }
        LiberaWorldFieldSample r = s;
        if (!mixes) r = LiberaWorldFieldEvaluate(target, at LIBERA_CONTEXT_ARGS);
        uint step = reading > 0u ? LiberaWorldFieldWord(stepWord LIBERA_CONTEXT_ARGS) : 0u;
        uint op = step & 255u;
        uint by = step >> 8u;
        float answer = by == 1u ? r.density : by == 2u ? r.temperature : r.influence;
        if (readsFlow) flow = r.velocity;
        else if (reading == 0u && !mixes)
        {
            early = s;
            s = r;
        }
        else if (weightStep) t = answer;
        else
        {
            if (mixes) { op = 2u; t = abs(2.0 * phase - 1.0); }
            else if (op == 1u) t = answer;
            LiberaWorldFieldSample onto = s;
            if (mixes) onto = early;
            s = LiberaWorldFieldCombine(onto, r, op, t);
        }
    }

    if (selector == 0u) return float4(s.influence, 0.0, 0.0, 0.0);
    if (selector == 1u) return float4(s.inside, 0.0, 0.0, 0.0);
    if (selector == 2u) return float4(s.distance, 0.0, 0.0, 0.0);
    if (selector == 3u) return float4(s.count, 0.0, 0.0, 0.0);
    if (selector == 4u) return float4(LiberaWorldFieldNormalize(LiberaWorldFieldVector(14u, s.direction LIBERA_CONTEXT_ARGS)), 0.0);
    if (selector == 7u) return float4(LiberaWorldFieldPoint(14u, s.nearest LIBERA_CONTEXT_ARGS), 0.0);
    if (selector == 10u) return float4(LiberaWorldFieldVector(14u, s.force LIBERA_CONTEXT_ARGS), 0.0);
    if (selector == 13u) return float4(s.along, 0.0, 0.0, 0.0);
    if (selector == 14u)
        return s.hasTangent > 0.5 ? float4(LiberaWorldFieldNormalize(LiberaWorldFieldVector(14u, s.tangent LIBERA_CONTEXT_ARGS)), 0.0) : zero;
    if (selector == 17u) return float4(s.captured, 0.0, 0.0, 0.0);
    if (selector == 18u) return float4(s.sinceCaptured, 0.0, 0.0, 0.0);
    if (selector == 19u) return float4(s.captureOrder, 0.0, 0.0, 0.0);
    if (selector == 20u) return float4(LiberaWorldFieldVector(14u, s.velocity LIBERA_CONTEXT_ARGS), 0.0);
    if (selector == 23u) return s.color;
    if (selector == 27u) return s.channels;
    if (selector == 31u) return float4(s.density, 0.0, 0.0, 0.0);
    if (selector == 32u) return float4(s.temperature, 0.0, 0.0, 0.0);
    return zero;
}
