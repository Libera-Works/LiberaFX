// Trusted interpreter of a pixel program (docs/design/procedural-textures-2.md section 4). The rows of the program are data:
// this file contains no graph-supplied shader code. The form of the rows, and what every operation reads, is written down in
// Core/include/liberafx/engine/Procedural/LbPixelProgram.h; Core checks a program before any engine sees it.
// Core runs this same text as C++ (Core/Source/Procedural/LbPixelShader.generated.inl, written by PixelShaderCpp.cmake), so
// float literals have a digit on both sides of the point here.
// Needs GpuShared/LiberaMath.lsl, Distortion/Distortion.lsl and PixelNoise.lsl.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS
LIBERA_INSERT(registers)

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
    float4 view;
    // The draw's LOD transition in this view (quality-lod.md 8.2.9), as engines store it: 1 - fade, 1 - progress,
    // direction. Zero (nothing set) reads fully shown.
    float4 lodFade;
#ifdef LIBERA_INSTANCE_WORDS
    // Unreal's GPU sprites (#340): where the instance's custom data holds its particle's attribute words, in groups of
    // four floats, and how many words. No words: the attributes come from custom0 to custom3 and the extra texture.
    uint wordOffset;
    uint wordCount;
#endif
};
float ParticleCustomDecodeBits(uint bits, uint kind)
{
    if(kind==1u) return float(asint(bits));
    if(kind==2u) return float(bits);
    if(kind==3u) return bits!=0u?1.0:0.0;
    return asfloat(bits);
}
float ParticleCustomDecode(float raw, uint kind) { return ParticleCustomDecodeBits(asuint(raw),kind); }
float ParticleMaterialBuiltinCustom(ParticleMaterialValues particle, uint channel)
{
    if(channel>=16u) return 0.0;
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
float4 PixelTexture(uint slot, float2 uv LIBERA_CONTEXT_PARAMS)
{
    if(slot==0u) return LIBERA_SAMPLE_LEVEL(Texture0,uv,0);
    if(slot==1u) return LIBERA_SAMPLE_LEVEL(Texture1,uv,0);
    if(slot==2u) return LIBERA_SAMPLE_LEVEL(Texture2,uv,0);
    return LIBERA_SAMPLE_LEVEL(Texture3,uv,0);
}
float4 ParticleMaterialStandard(float age, float life, float seed)
{
    return float4(life>0.0?saturate(age/life):0.0,age,life,seed);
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
    float t = hi == lo ? (value >= hi ? 1.0 : 0.0) : saturate((value - lo) / (hi - lo));
    return t * t * (3.0 - 2.0 * t);
}
float2 PixelDirection(float degrees)
{
    float angle = degrees * 0.0174532925199433;
    return float2(LiberaMathCos(angle), LiberaMathSin(angle));
}

// The one-number forms of the shared operation table (GpuShared/GpuSupport.lsl has the same rules): a value that has no
// answer is 0. One call site runs them lane by lane.
float PixelScalar(uint op, float a, float b, float c)
{
    // Power of a positive base, in one step with its limit.
    if (op == 1006u)
    {
        a = max(a, 0.000001);
        op = 26u;
    }
    if (op == 6u) return b == 0.0 ? 0.0 : a / b;
    if (op == 7u) return LiberaMathSin(a);
    if (op == 8u) return LiberaMathCos(a);
    if (op == 22u)
    {
        float whole = floor(abs(a));
        float rest = abs(a) - whole;
        if (rest > 0.5 || (rest == 0.5 && fmod(whole, 2.0) != 0.0)) whole = whole + 1.0;
        return a < 0.0 ? -whole : whole;
    }
    if (op == 24u) return b == 0.0 ? 0.0 : fmod(a, b);
    if (op == 25u) return a > 0.0 ? 1.0 : a < 0.0 ? -1.0 : 0.0;
    if (op == 26u)
    {
        if (a == 0.0) return b == 0.0 ? 1.0 : 0.0;
        if (a < 0.0 && b != floor(b)) return 0.0;
        float v = LiberaMathPow(abs(a), b);
        return a < 0.0 && fmod(abs(b), 2.0) == 1.0 ? -v : v;
    }
    if (op == 27u) return a > 0.0 ? sqrt(a) : 0.0;
    if (op == 28u) return LiberaMathExp(a);
    if (op == 29u) return a > 0.0 ? LiberaMathLog(a) : 0.0;
    if (op == 31u)
    {
        if (a == b) return 0.0;
        float t = saturate((c - a) / (b - a));
        return t * t * (3.0 - 2.0 * t);
    }
    if (op == 42u) return a > b ? 1.0 : 0.0;
    return a < b ? 1.0 : 0.0; // 43
}
// What a step writes is limited to the range of half-float storage.
float4 PixelLimit(float4 v) { return clamp(v, LIBERA_SPLAT4(-65504.0), LIBERA_SPLAT4(65504.0)); }
float4 PixelMaths(uint op, float4 a, float4 b, float4 c, float4 d)
{
    if (op == 3u) return a + b;
    if (op == 4u) return a - b;
    if (op == 5u) return a * b;
    if (op == 9u) return min(max(a, b), c);
    if (op == 10u) return min(a, b);
    if (op == 11u) return max(a, b);
    if (op == 19u) return abs(a);
    if (op == 20u) return floor(a);
    if (op == 21u) return ceil(a);
    if (op == 23u) return a - floor(a);
    if (op == 30u) return a + (b - a) * c;
    if (op == 36u) return saturate(a);
    // Several steps in one (#357): the compiler makes them, no card has them. The inner limits are those of the separate steps,
    // so the result has the same bits.
    if (op == 1000u) return PixelLimit(a * b) + c;
    if (op == 1001u) return a * PixelLimit(b - c);
    if (op == 1002u) return PixelLimit(a * b) * c;
    if (op == 1003u) return PixelLimit(PixelLimit(a * b) * c) * d;
    if (op == 1004u) return PixelLimit(PixelLimit(a + b) + c) + d;
    if (op == 1005u) return max(max(a, b), max(c, d));
    float4 r = float4(0.0, 0.0, 0.0, 0.0);
    LIBERA_LOOP for (uint lane = 0u; lane < 4u; ++lane)
    {
        float value = PixelScalar(op, PixelLane(a, lane), PixelLane(b, lane), PixelLane(c, lane));
        // A lane without an answer leaves the others.
        r = PixelWithLane(r, lane, LiberaMathFinite(value) ? value : 0.0);
    }
    return r;
}

// ---- Rows and tables
float4 PixelRow(uint row LIBERA_CONTEXT_PARAMS) { return LIBERA_LOAD(Rows, row); }
// The constant row that an input names; an input that is not there is 0.
float4 PixelConstant(int source, uint firstConstant LIBERA_CONTEXT_PARAMS)
{
    if (source >= 0) return float4(0.0, 0.0, 0.0, 0.0);
    return PixelRow(firstConstant + uint(-1 - source) LIBERA_CONTEXT_ARGS);
}

// Any number of keys in order of their positions. mode 0 linear, 1 smooth, 2 step. Of keys at one place the last counts.
float4 PixelColorRamp(float position, uint table, uint mode LIBERA_CONTEXT_PARAMS)
{
    uint keys = uint(PixelRow(table LIBERA_CONTEXT_ARGS).x);
    uint positions = (keys + 3u) / 4u;
    uint passed = 0u;
    float before = 0.0;
    float after = 0.0;
    bool ended = false;
    LIBERA_LOOP for (uint i = 0u; i < positions; ++i)
    {
        if (!ended)
        {
            float4 four = PixelRow(table + 1u + i LIBERA_CONTEXT_ARGS);
            LIBERA_LOOP for (uint lane = 0u; lane < 4u; ++lane)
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
    if (mode == 1u) t = t * t * (3.0 - 2.0 * t);
    return lerp(low, PixelRow(colours + passed LIBERA_CONTEXT_ARGS), t);
}

// One number through a curve table of #270 (docs/design/vm-speed.md): whole-number interpolation of 16-bit levels.
float PixelCurveAt(float position, float4 range, float4 levels, uint firstConstant LIBERA_CONTEXT_PARAMS)
{
    float last = (levels.x - 1.0) * 256.0;
    float q = (position - range.x) * range.y;
    if (levels.z >= 0.5) q = q - floor(q / last) * last;
    q = q >= 0.0 ? q : 0.0;
    q = q < last ? q : last;
    uint steps = uint(q);
    uint index = min(steps / 256u, uint(levels.x) - 2u);
    float fraction = float(steps - index * 256u);
    uint first = firstConstant + uint(levels.y);
    float4 row = PixelRow(first + index / 4u LIBERA_CONTEXT_ARGS);
    float low = PixelLane(row, index % 4u);
    if (index % 4u == 3u) row = PixelRow(first + (index + 1u) / 4u LIBERA_CONTEXT_ARGS);
    float high = PixelLane(row, (index + 1u) % 4u);
    if (low >= 65536.0) // holds its value up to the next one
    {
        low = low - 65536.0;
        if (fraction < 256.0) fraction = 0.0;
    }
    if (high >= 65536.0) high = high - 65536.0;
    return range.w + (low * (256.0 - fraction) + high * fraction) * range.z;
}
float4 PixelCurve(float4 a, uint table, uint firstConstant LIBERA_CONTEXT_PARAMS)
{
    float4 range = PixelRow(table LIBERA_CONTEXT_ARGS);
    float4 levels = PixelRow(table + 1u LIBERA_CONTEXT_ARGS);
    float4 result = float4(0.0, 0.0, 0.0, 0.0);
    float value = 0.0;
    float previous = 0.0;
    LIBERA_LOOP for (uint lane = 0u; lane < 4u; ++lane)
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
    float4 block = how.x < 0.5 ? particle.custom0 : how.x < 1.5 ? particle.custom1 : how.x < 2.5 ? particle.custom2 : particle.custom3;
    uint width = min(uint(how.z), 4u);
    float4 v = float4(0.0, 0.0, 0.0, 0.0);
    LIBERA_LOOP for (uint c = 0u; c < 4u; ++c)
    {
        if (how.w != 2.0 && (width == 1u || c < width))
        {
            uint component = width == 1u ? 0u : c;
            float value = 0.0;
            if (how.w == 1.0) value = ParticleMaterialLane(particle, uint(PixelLane(sources, component)), uint(PixelLane(kinds, component)) LIBERA_CONTEXT_ARGS);
            else value = PixelLane(block, min(uint(how.y) + component, 3u));
            v = PixelWithLane(v, c, value);
        }
    }
    return v;
}

// ---- The noises of PixelNoise.lsl, as the Noise and Curl operations read them
uint PixelNoiseSeed(float4 scale, float4 shape)
{
    uint seed = uint(clamp(scale.z, 0.0, 65535.0)) | (uint(clamp(scale.w, 0.0, 65535.0)) << 16u);
    // The extra seed, 0 to 1, is a particle's or an effect's own number; 0 leaves the seed.
    return seed ^ (uint(saturate(shape.w) * 65535.0 + 0.5) * 0x9e3779b9u);
}
// A wired scale is rounded, so that every noise tiles (question 2 of the design).
float2 PixelNoiseScale(float4 scale) { return clamp(floor(scale.xy + 0.5), float2(1.0, 1.0), float2(4096.0, 4096.0)); }
float4 PixelNoise(float2 uv, uint kind, float4 scale, float4 shape, float4 waves)
{
    return LiberaNoise(uv, kind, PixelNoiseScale(scale), PixelNoiseSeed(scale, shape), uint(clamp(shape.z, 0.0, 2.0)),
        uint(clamp(shape.x, 1.0, 16.0)), clamp(shape.y, 0.0, 1.0),
        float3(waves.x * 0.0174532925199433, waves.y, waves.z * 0.0174532925199433));
}
// The flow around the hills of fBm: at right angles to its slope, per cell.
float4 PixelCurl(float2 uv, float4 scale, float4 shape)
{
    float2 period = PixelNoiseScale(scale);
    uint seed = PixelNoiseSeed(scale, shape);
    float4 around = float4(0.0, 0.0, 0.0, 0.0);
    LIBERA_LOOP for (uint i = 0u; i < 4u; ++i)
    {
        float2 offset = float2(i == 2u ? 0.015625 : i == 3u ? -0.015625 : 0.0, i == 0u ? 0.015625 : i == 1u ? -0.015625 : 0.0);
        around = PixelWithLane(around, i, LiberaNoiseOctaves(uv * period + offset, period, seed, uint(clamp(shape.x, 1.0, 16.0)),
            clamp(shape.y, 0.0, 1.0), 0u));
    }
    return float4((around.x - around.y) * 32.0, (around.w - around.z) * 32.0, 0.0, 1.0);
}

// ---- The noises from before the Noise card (operations 2009 to 2015). Stage D of the design removes this part.
uint OldNoiseHash(int2 p, uint seed)
{
    uint h = (uint(p.x) & 4095u) * 0x8da6b343u ^ (uint(p.y) & 4095u) * 0xd8163841u ^ seed * 0x9e3779b9u;
    h ^= h >> 16u; h *= 0x7feb352du; h ^= h >> 15u; h *= 0x846ca68bu;
    return h ^ (h >> 16u);
}
float OldNoiseUnit(uint h) { return float(h >> 8u) / 16777215.0; }
float2 OldNoiseFade(float2 t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
float OldNoiseValue(float2 at, uint seed)
{
    float2 p = at - floor(at / 4096.0) * 4096.0;
    float2 cell = floor(p);
    int2 i = int2(cell);
    float2 f = OldNoiseFade(p - cell);
    return lerp(lerp(OldNoiseUnit(OldNoiseHash(i, seed)), OldNoiseUnit(OldNoiseHash(i + int2(1, 0), seed)), f.x),
        lerp(OldNoiseUnit(OldNoiseHash(i + int2(0, 1), seed)), OldNoiseUnit(OldNoiseHash(i + int2(1, 1), seed)), f.x), f.y);
}
// One of eight directions, times the offset.
float OldNoiseDirection(uint h, float2 offset)
{
    uint k = h & 7u;
    if (k == 0u) return offset.x;
    if (k == 1u) return -offset.x;
    if (k == 2u) return offset.y;
    if (k == 3u) return -offset.y;
    float x = (k & 1u) == 0u ? offset.x : -offset.x;
    float y = k < 6u ? offset.y : -offset.y;
    return (x + y) * 0.70710678118;
}
float OldNoiseGradient(float2 at, uint seed)
{
    float2 p = at - floor(at / 4096.0) * 4096.0;
    float2 cell = floor(p);
    int2 i = int2(cell);
    float2 f = p - cell;
    float2 t = OldNoiseFade(f);
    return saturate(0.5 + 0.70710678118 * lerp(
        lerp(OldNoiseDirection(OldNoiseHash(i, seed), f), OldNoiseDirection(OldNoiseHash(i + int2(1, 0), seed), f - float2(1.0, 0.0)), t.x),
        lerp(OldNoiseDirection(OldNoiseHash(i + int2(0, 1), seed), f - float2(0.0, 1.0)),
            OldNoiseDirection(OldNoiseHash(i + int2(1, 1), seed), f - float2(1.0, 1.0)), t.x), t.y));
}
float OldNoiseCells(float2 at, uint seed, bool edge)
{
    float2 p = at - floor(at / 4096.0) * 4096.0;
    int2 i = int2(floor(p));
    float nearest = 16.0;
    float second = 16.0;
    LIBERA_UNROLL for (int y = -1; y <= 1; ++y)
    {
        LIBERA_UNROLL for (int x = -1; x <= 1; ++x)
        {
            int2 cell = i + int2(x, y);
            float2 delta = float2(cell) + float2(OldNoiseUnit(OldNoiseHash(cell, seed)), OldNoiseUnit(OldNoiseHash(cell, seed ^ 0x68bc21ebu))) - p;
            float d = dot(delta, delta);
            if (d < nearest)
            {
                second = nearest;
                nearest = d;
            }
            else if (d < second) second = d;
        }
    }
    return saturate(edge ? sqrt(second) - sqrt(nearest) : sqrt(nearest));
}
// kind: the operation minus 2000. Value noise, its octaves and its curl are samples of one call, one after the other.
float4 OldNoise(uint kind, float2 at, float4 shape)
{
    uint seed = uint(clamp(shape.z, 0.0, 65535.0)) | (uint(clamp(shape.w, 0.0, 65535.0)) << 16u);
    if (kind == 10u) return LIBERA_SPLAT4(OldNoiseGradient(at, seed));
    if (kind == 11u || kind == 12u) return LIBERA_SPLAT4(OldNoiseCells(at, seed, kind == 12u));
    uint count = kind == 15u ? 4u : kind == 9u ? 1u : uint(clamp(shape.x, 1.0, 8.0));
    float2 uv = at;
    float result = 0.0;
    float weight = 1.0;
    float total = 0.0;
    float4 around = float4(0.0, 0.0, 0.0, 0.0);
    LIBERA_LOOP for (uint i = 0u; i < count; ++i)
    {
        if (kind == 15u) uv = at + float2(i == 2u ? 0.01 : i == 3u ? -0.01 : 0.0, i == 0u ? 0.01 : i == 1u ? -0.01 : 0.0);
        float v = OldNoiseValue(uv, kind == 15u ? seed : seed + i * 0x9e3779b9u);
        if (kind == 15u) around = PixelWithLane(around, i, v);
        if (kind == 14u) v = 1.0 - abs(2.0 * v - 1.0);
        result += weight * v;
        total += weight;
        weight *= shape.y;
        uv = uv * 2.0;
    }
    if (kind == 15u) return float4((around.x - around.y) / 0.02, -(around.z - around.w) / 0.02, 0.0, 1.0);
    return LIBERA_SPLAT4(kind == 9u ? result : result / max(total, 0.000001));
}

// ---- The program
// Every operation with a number of its own; firstConstant + table is the first row of its table.
float4 PixelImage(uint op, uint variant, uint table, uint firstConstant, float4 a, float4 b, float4 c, float4 d,
    float2 pixelSize, ParticleMaterialValues particle LIBERA_CONTEXT_PARAMS)
{
    float4 v = a;
    // The operations that sample an image share one sampling: where, and how much of the second place.
    float2 place = a.xy;
    float2 nextPlace = a.xy;
    float blend = 0.0;
    switch (op)
    {
    case 1024u: v = float4(pixelSize, 0.0, 0.0); break;
    case 1025u: v = LIBERA_SPLAT4(LIBERA_CONST(LocalTime)); break;
    case 1026u:
    {
        float2 turn = PixelDirection(c.x);
        float2 p = (a.xy - c.yz) * b.xy;
        v = float4(turn.x * p.x - turn.y * p.y + c.y + b.z, turn.y * p.x + turn.x * p.y + c.z + b.w, a.z, a.w);
        break;
    }
    case 1027u:
    {
        float2 move = (b.xy - c.z) * (c.x * d.x);
        if (variant == 0u) move = PixelDirection(c.y) * move.x;
        v = float4(a.xy + move, a.z, a.w);
        break;
    }
    case 1028u:
    {
        float turns = b.z > 0.0 ? LIBERA_CONST(LocalTime) / b.z : 0.0;
        v = float4(a.xy + b.xy * (turns - floor(turns)), a.z, a.w);
        break;
    }
    case 1029u:
    {
        float2 grid = max(floor(c.xy), float2(1.0, 1.0));
        float cells = grid.x * grid.y;
        float frame = floor(b.x) + c.w;
        float cell = c.z >= 0.5 ? frame - floor(frame / cells) * cells : clamp(frame, 0.0, cells - 1.0);
        float row = floor(cell / grid.x);
        v = float4((a.x + cell - row * grid.x) / grid.x, (a.y + row) / grid.y, a.z, a.w);
        break;
    }
    case 1030u: v = LIBERA_SPLAT4(dot(a.xy, b.xy) + b.z); break;
    case 1031u: v = LIBERA_SPLAT4(length(a.xy - b.xy) * b.z); break;
    case 1032u: v = LIBERA_SPLAT4(1.0 - PixelSmooth(b.w, b.w + max(c.x, 0.000001), abs(length(a.xy - b.xy) - b.z))); break;
    case 1033u: v = LIBERA_SPLAT4(0.5 + 0.5 * LiberaMathSin((dot(a.xy, b.xy) + b.z) * 6.28318530718)); break;
    case 1034u: v = LIBERA_SPLAT4(fmod(abs(floor(a.x * b.x) + floor(a.y * b.y)), 2.0)); break;
    case 1035u: v = PixelNoise(a.xy, variant, b, c, d); break;
    case 1036u: v = PixelCurl(a.xy, b, c); break;
    case 1037u:
    {
        // The ring's offset in the quad's UV directions (v grows against Up) times strength.
        float2 ring = LiberaDistortionRing(a.xy, b.x, b.y);
        v = float4(ring.x * b.z, -ring.y * b.z, 0.0, 0.0);
        break;
    }
    case 1039u: v = PixelColorRamp(a.x, firstConstant + table, variant LIBERA_CONTEXT_ARGS); break;
    case 1040u: v = PixelCurve(a, firstConstant + table, firstConstant LIBERA_CONTEXT_ARGS); break;
    case 1041u:
    {
        float4 lanes = max(b, float4(0.0, 0.0, 0.0, 0.0));
        v = float4(PixelLane(a, uint(lanes.x)), PixelLane(a, uint(lanes.y)), PixelLane(a, uint(lanes.z)), PixelLane(a, uint(lanes.w)));
        break;
    }
    case 1042u: v = float4(a.x, b.x, c.x, d.x); break;
    case 1043u: v = float4(a.x, a.y, a.z, a.w * b.x); break;
    case 1044u:
    {
        float4 how = PixelRow(firstConstant + table LIBERA_CONTEXT_ARGS);
        float up = how.y >= 0.5 ? how.x : -how.x;
        v = float4(normalize(float3(-(b.x - a.x) * how.x, (d.x - c.x) * up, 1.0)) * 0.5 + 0.5, 1.0);
        break;
    }
    case 1045u:
    {
        float4 lanes = PixelRow(firstConstant + table LIBERA_CONTEXT_ARGS);
        v = PixelRow(firstConstant + table + 1u LIBERA_CONTEXT_ARGS);
        v = float4(lanes.x < 0.0 ? v.x : PixelLane(a, uint(max(lanes.x, 0.0))), lanes.y < 0.0 ? v.y : PixelLane(b, uint(max(lanes.y, 0.0))),
            lanes.z < 0.0 ? v.z : PixelLane(c, uint(max(lanes.z, 0.0))), lanes.w < 0.0 ? v.w : PixelLane(d, uint(max(lanes.w, 0.0))));
        break;
    }
    case 1046u:
    {
        if (variant == 0u) v = particle.standard;
        else if (variant == 1u) v = particle.color;
        else v = float4(1.0 - particle.lodFade.x, 1.0 - particle.lodFade.y, particle.lodFade.z, 0.0);
        break;
    }
    case 1047u: v = PixelParticleParam(particle, firstConstant + table LIBERA_CONTEXT_ARGS); break;
    case 1048u:
    {
        place = ParticleSpriteCellUv(a.xy, particle.spriteCurrent);
        nextPlace = ParticleSpriteCellUv(a.xy, particle.spriteNext);
        blend = saturate(particle.spriteTime.x);
        break;
    }
    case 1049u:
    {
        float2 cellUv = ParticleSpriteCellUv(a.xy, variant == 1u ? particle.spriteNext : particle.spriteCurrent);
        v = float4(cellUv, a.z, a.w);
        break;
    }
    case 1050u: v = float4(particle.spriteTime.w, particle.spriteTime.y, particle.spriteTime.z, particle.spriteTime.x); break;
    // Soft particles (soft-particles.md): metres of scene depth behind the pixel, and metres from the camera.
    case 1051u: v = LIBERA_SPLAT4(saturate(particle.view.x / max(b.x, 0.0001))); break;
    case 1052u: v = LIBERA_SPLAT4(saturate((particle.view.y - b.x) / max(b.y, 0.0001))); break;
    default: break;
    }
    if (op == 1038u || op == 1048u)
    {
        uint slot = uint(clamp(b.x, 0.0, 3.0));
        v = PixelTexture(slot, place LIBERA_CONTEXT_ARGS);
        if (blend > 0.0) v = lerp(v, PixelTexture(slot, nextPlace LIBERA_CONTEXT_ARGS), blend);
    }
    return v;
}
// ---- The registers, in one of two forms. LIBERA_PIXEL_ARRAY (the `registers` snippet of a profile) is the size of an array, or
// 0 for eight variables, which every graphics card reads faster. These three macros are all that differs: an operation never
// sees them. A material has the variables, and Core refuses a material that needs more (kPixelRegisters in LbPixelProgram.h).
#if LIBERA_PIXEL_ARRAY > 0
#define LIBERA_PIXEL_REGISTERS(uv) float4 regs[LIBERA_PIXEL_ARRAY]; regs[0] = float4(uv, 0.0, 1.0);
#define LIBERA_PIXEL_READ(to, at) if (at < LIBERA_PIXEL_ARRAY) to = regs[at];
#define LIBERA_PIXEL_WRITE(at, value) regs[min(at, uint(LIBERA_PIXEL_ARRAY - 1))] = value;
#else
#define LIBERA_PIXEL_REGISTERS(uv) float4 r0 = float4(uv, 0.0, 1.0); float4 r1 = zero; float4 r2 = zero; float4 r3 = zero; float4 r4 = zero; float4 r5 = zero; float4 r6 = zero; float4 r7 = zero;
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
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    LIBERA_PIXEL_REGISTERS(uv)
    uint steps = LIBERA_CONST(StepCount);
    // More steps than any program may have (kPixelMaximumSteps): a constant that nobody set, or one less than none. Without this
    // the loop would run for seconds and the system would take the graphics device away.
    if (steps > 32768u) return float4(0.0, 0.0, 0.0, 0.0);
    uint firstConstant = steps * 2u;
    // One call site for each large body (#195): inlined copies made every shader that includes this take minutes to compile.
    LIBERA_LOOP for (uint i = 0u; i < steps; ++i)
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
        float4 v = float4(0.0, 0.0, 0.0, 0.0);
        if (op < 1024u) v = PixelMaths(op, a, b, c, d);
        else if (op >= 2009u) v = OldNoise(op - 2000u, a.xy * b.xy + b.zw * LIBERA_CONST(LocalTime), c);
        else v = PixelImage(op, uint(second.w), uint(second.z), firstConstant, a, b, c, d, pixelSize, particle LIBERA_CONTEXT_ARGS);
        // Half-float storage has a finite range, even when intermediate arithmetic overflows.
        // 256 in the destination saturates the result: the same limit, with other numbers.
        uint to = uint(first.y);
        bool unit = to >= 256u;
        v = PixelFinite(v) ? clamp(v, LIBERA_SPLAT4(unit ? 0.0 : -65504.0), LIBERA_SPLAT4(unit ? 1.0 : 65504.0)) : zero;
        to = to & 255u;
        LIBERA_PIXEL_WRITE(to, v)
    }
    float4 result = zero;
    LIBERA_PIXEL_INPUT(result, LIBERA_CONST(ResultInput))
    return result;
}
