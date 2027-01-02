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
#define LIBERA_EXPOSURE 1.0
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
    // The draw's LOD transition in this view (quality-lod.md 8.2.9), as engines store it: 1 - fade, 1 - progress,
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
LIBERA_INSERT(pixelTexture)
float4 ParticleMaterialStandard(float age, float life, float seed)
{
    return float4(life>0.0?saturate(age/life):0.0,age,life,seed);
}

// ---- The surface
// The surface's normal in the space of `particle`, of length 1, on the side that is seen; 0 without a surface. The engines turn the normal of a
// back face by different rules, so the side comes from the plane of the triangle and not from the engine.
float3 PixelSeenNormal(ParticleMaterialValues particle)
{
    float3 plane = cross(particle.acrossX, particle.acrossY);
    // No plane outside a pixel shader: then the side is that of the camera.
    float side = dot(plane, plane) > 0.0 ? dot(plane, particle.toward) * dot(plane, particle.normal) : dot(particle.toward, particle.normal);
    float size = dot(particle.normal, particle.normal);
    return size > 0.0 ? particle.normal * ((side < 0.0 ? -1.0 : 1.0) / sqrt(size)) : float3(0.0, 0.0, 0.0);
}
// A direction in LIBERA's axes of the world, in the space of `particle`.
float3 PixelFromWorld(ParticleMaterialValues particle, float3 value)
{
    return particle.axisX * value.x + particle.axisY * value.y + particle.axisZ * value.z;
}
float3 PixelLengthOne(float3 value)
{
    float size = dot(value, value);
    return size > 0.0 ? value / sqrt(size) : float3(0.0, 0.0, 0.0);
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
        float turned = area > 0.0 ? 1.0 : (area < 0.0 ? -1.0 : 0.0);
        float3 alongU = (particle.acrossX * slope.w - particle.acrossY * slope.y) * turned;
        float3 alongV = (particle.acrossY * slope.x - particle.acrossX * slope.z) * turned;
        alongU = PixelLengthOne(alongU - surface * dot(surface, alongU));
        alongV = PixelLengthOne(alongV - surface * dot(surface, alongV));
        float3 picture = value * 2.0 - 1.0;
        bent = PixelLengthOne(surface * picture.z + alongU * picture.x + alongV * picture.y);
    }
    // A normal that points away from the camera cannot be seen: it stops at the rim.
    float away = dot(bent, particle.toward);
    if (away < 0.0) bent = PixelLengthOne(bent - particle.toward * (away / dot(particle.toward, particle.toward)));
    if (dot(bent, bent) <= 0.0) bent = surface;
    return float4(dot(bent, particle.axisX), dot(bent, particle.axisY), dot(bent, particle.axisZ), 1.0);
}
// In LIBERA's axes of the world, or in those of the camera that draws. bent: the normal of the material, or 0 for the surface's own.
float4 PixelSurfaceNormal(ParticleMaterialValues particle, float3 bent, bool camera)
{
    float3 normal = dot(bent, bent) > 0.0 ? PixelFromWorld(particle, bent) : PixelSeenNormal(particle);
    if (camera) return float4(dot(normal, particle.cameraX), dot(normal, particle.cameraY), dot(normal, particle.cameraZ), 1.0);
    return float4(dot(normal, particle.axisX), dot(normal, particle.axisY), dot(normal, particle.axisZ), 1.0);
}
// 0 where the surface faces the camera and 1 at its rim; both sides of a surface give the same (#410).
float PixelFresnel(float3 normal, float3 toward, float exponent, bool middle)
{
    float size = dot(normal, normal) * dot(toward, toward);
    float rim = size > 0.0 ? saturate(1.0 - abs(dot(normal, toward)) / sqrt(size)) : 0.0;
    rim = rim > 0.0 ? LiberaMathPow(rim, max(exponent, 0.01)) : 0.0;
    return middle ? 1.0 - rim : rim;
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
    return hi == lo ? (value >= hi ? 1.0 : 0.0) : LiberaFormulaSmoothstep(value, lo, hi);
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
    if (op == LIBERA_STEP_POWER_POSITIVE)
    {
        a = max(a, 0.000001);
        op = LIBERA_STEP_POW;
    }
    if (op == LIBERA_STEP_DIVIDE) return b == 0.0 ? 0.0 : LiberaFormulaDiv(a, b);
    if (op == LIBERA_STEP_SIN) return LiberaFormulaSin(a);
    if (op == LIBERA_STEP_COS) return LiberaFormulaCos(a);
    if (op == LIBERA_STEP_ROUND) return LiberaFormulaRound(a);
    if (op == LIBERA_STEP_MOD) return b == 0.0 ? 0.0 : LiberaFormulaMod(a, b);
    if (op == LIBERA_STEP_SIGN) return LiberaFormulaSign(a);
    if (op == LIBERA_STEP_POW) return LiberaFormulaPow(a, b);
    if (op == LIBERA_STEP_SQRT) return a > 0.0 ? LiberaFormulaSqrt(a) : 0.0;
    if (op == LIBERA_STEP_EXP) return LiberaFormulaExp(a);
    if (op == LIBERA_STEP_LOG) return LiberaFormulaLog(a);
    if (op == LIBERA_STEP_SMOOTHSTEP) return a == b ? 0.0 : LiberaFormulaSmoothstep(c, a, b);
    if (op == LIBERA_STEP_GREATER_THAN) return a > b ? 1.0 : 0.0;
    return a < b ? 1.0 : 0.0; // LIBERA_STEP_LESS_THAN
}
// What a step writes is limited to the range of half-float storage.
float4 PixelLimit(float4 v) { return clamp(v, LIBERA_SPLAT4(-65504.0), LIBERA_SPLAT4(65504.0)); }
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

// ---- Distance to lines (#405), in a bake only: a material has no such operation, and its shader does not carry the code.
#ifdef LIBERA_PIXEL_BAKE
// The squared distance to a line from a to b, and where the nearest point is on it, 0 to 1.
float2 PixelLineNear(float2 p, float2 a, float2 b)
{
    float2 along = b - a;
    float2 from = p - a;
    float t = saturate(dot(from, along) / max(dot(along, along), 0.000000000001));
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
    if (size <= abs(narrower)) return narrower >= 0.0 ? float2(atA, 0.0) : float2(atB, 1.0);
    along = along / size;
    float2 from = p - a;
    float side = abs(from.x * along.y - from.y * along.x);
    float forward = dot(from, along);
    float lean = narrower / size;
    float straight = sqrt(1.0 - lean * lean);
    float place = (forward * straight - side * lean) / (straight * size);
    if (place <= 0.0) return float2(atA, 0.0);
    if (place >= 1.0) return float2(atB, 1.0);
    return float2(radiusA - side * straight - forward * lean, place);
}
// The four distances at a place. table: PixelOperation::Lines in LbPixelProgram.h. isRound: its ends and corners.
float4 PixelLines(float2 uv, uint table, bool isRound LIBERA_CONTEXT_PARAMS)
{
    float4 head = PixelRow(table LIBERA_CONTEXT_ARGS);
    uint cells = uint(head.x);
    float reach = head.y;
    // Beside the picture: from its border on, the distance grows as the way to it does.
    float2 p = clamp(uv, float2(0.0, 0.0), float2(1.0, 1.0));
    float beside = length(uv - p);
    float2 place = clamp(floor(p * head.x), float2(0.0, 0.0), float2(head.x - 1.0, head.x - 1.0));
    uint cell = uint(place.y) * cells + uint(place.x);
    float4 two = PixelRow(table + 1u + cell / 2u LIBERA_CONTEXT_ARGS);
    uint first = uint(cell % 2u == 0u ? two.x : two.z);
    uint count = uint(cell % 2u == 0u ? two.y : two.w);
    uint entries = table + 1u + (cells * cells + 1u) / 2u;
    uint pieces = entries + (uint(head.w) + 3u) / 4u;
    float4 result = LIBERA_SPLAT4(-reach);
    float4 four = float4(0.0, 0.0, 0.0, 0.0);
    float inner = 65504.0;
    float outer = 65504.0;
    bool within = false;
    LIBERA_LOOP for (uint i = 0u; i < count; ++i)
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
            float2 edge = PixelRoundPiece(p, left.xy, left.zw, right.x, right.y);
            value = edge.x < 0.0 ? edge.x * lerp(how.x, how.y, edge.y) : edge.x;
        }
        else
        {
            // Both sides, and an end only where the strip is open. A strip is one shape: its pieces are put together first. 4: no side is an edge (a tight corner).
            uint ends = uint(how.z);
            LIBERA_LOOP for (uint side = 0u; side < 4u; ++side)
            {
                if (side < 2u ? (ends & 4u) == 0u : (ends & (side == 2u ? 1u : 2u)) != 0u)
                {
                    float2 a = side == 0u ? left.xy : side == 1u ? right.xy : side == 2u ? left.xy : left.zw;
                    float2 b = side == 0u ? left.zw : side == 1u ? right.zw : side == 2u ? right.xy : right.zw;
                    float2 nearest = PixelLineNear(p, a, b);
                    float fall = side == 2u ? how.x : side == 3u ? how.y : lerp(how.x, how.y, nearest.y);
                    inner = min(inner, nearest.x);
                    outer = min(outer, nearest.x * fall * fall);
                }
            }
            bool odd = PixelLineCrosses(p, left.xy, left.zw) != PixelLineCrosses(p, right.xy, right.zw);
            bool across = PixelLineCrosses(p, left.xy, right.xy) != PixelLineCrosses(p, left.zw, right.zw);
            within = within || odd != across;
            ready = entry % 2u == 1u;
            if (ready)
            {
                value = within ? sqrt(inner) : -sqrt(outer);
                inner = 65504.0;
                outer = 65504.0;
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
    if (size.x <= 0.0 || size.y <= 0.0) return float2(saturate(place.x), saturate(place.y)); // nobody knows it
    float change = max(abs(slope.x * size.x) + abs(slope.y * size.y), abs(slope.z * size.x) + abs(slope.w * size.y));
    float coarse = 1.0;
    LIBERA_LOOP for (uint level = 0u; level < 15u; ++level)
        if (coarse < change) coarse *= 2.0;
    float2 edge = float2(0.5 / max(floor(size.x / coarse), 1.0), 0.5 / max(floor(size.y / coarse), 1.0));
    return float2(clamp(place.x, edge.x, 1.0 - edge.x), clamp(place.y, edge.y, 1.0 - edge.y));
}
// The texel of a normal map as the Normal Map operation gives it: 0 to 1, red towards U = 1, green towards V = 1, so down. Two numbers are
// enough, and the formats for normal maps keep no more. No direction is a white picture, which stands for a missing one: straight.
float4 PixelNormalTexel(float2 texel, bool greenUp)
{
    float2 across = float2(texel.x * 2.0 - 1.0, texel.y * 2.0 - 1.0);
    if (greenUp) across.y = -across.y;
    if (dot(across, across) > 1.5) across = float2(0.0, 0.0);
    return float4(across.x * 0.5 + 0.5, across.y * 0.5 + 0.5, sqrt(max(1.0 - dot(across, across), 0.0)) * 0.5 + 0.5, 1.0);
}
// ---- The program
// Every operation with a number of its own; firstConstant + table is the first row of its table.
float4 PixelImage(uint op, uint variant, uint table, uint firstConstant, float4 a, float4 b, float4 c, float4 d,
    float2 pixelSize, float4 slope, ParticleMaterialValues particle LIBERA_CONTEXT_PARAMS)
{
    float4 v = a;
    // The operations that sample an image share one sampling: where, and how much of the second place.
    float2 place = a.xy;
    float2 nextPlace = a.xy;
    float blend = 0.0;
    switch (op)
    {
    case LIBERA_STEP_PIXEL_SIZE: v = float4(pixelSize, 0.0, 0.0); break;
    case LIBERA_STEP_TIME: v = LIBERA_SPLAT4(LIBERA_CONST(LocalTime)); break;
    case LIBERA_STEP_TRANSFORM_UV:
    {
        float2 turn = PixelDirection(c.x);
        float2 p = (a.xy - c.yz) * b.xy;
        v = float4(turn.x * p.x - turn.y * p.y + c.y + b.z, turn.y * p.x + turn.x * p.y + c.z + b.w, a.z, a.w);
        break;
    }
    case LIBERA_STEP_MOVE_UV:
    {
        float2 move = (b.xy - c.z) * (c.x * d.x);
        if (variant == 0u) move = PixelDirection(c.y) * move.x;
        v = float4(a.xy + move, a.z, a.w);
        break;
    }
    case LIBERA_STEP_SCROLL_UV:
    {
        float turns = b.z > 0.0 ? LIBERA_CONST(LocalTime) / b.z : 0.0;
        v = float4(a.xy + b.xy * (turns - floor(turns)), a.z, a.w);
        break;
    }
    case LIBERA_STEP_FLIPBOOK_UV:
    {
        float2 grid = max(floor(c.xy), float2(1.0, 1.0));
        float cells = grid.x * grid.y;
        float frame = floor(b.x) + c.w;
        float cell = c.z >= 0.5 ? frame - floor(frame / cells) * cells : clamp(frame, 0.0, cells - 1.0);
        float row = floor(cell / grid.x);
        v = float4((a.x + cell - row * grid.x) / grid.x, (a.y + row) / grid.y, a.z, a.w);
        break;
    }
    case LIBERA_STEP_LINEAR: v = LIBERA_SPLAT4(dot(a.xy, b.xy) + b.z); break;
    case LIBERA_STEP_RADIAL: v = LIBERA_SPLAT4(length(a.xy - b.xy) * b.z); break;
    case LIBERA_STEP_RING: v = LIBERA_SPLAT4(1.0 - PixelSmooth(b.w, b.w + max(c.x, 0.000001), abs(length(a.xy - b.xy) - b.z))); break;
    case LIBERA_STEP_STRIPES: v = LIBERA_SPLAT4(0.5 + 0.5 * LiberaMathSin((dot(a.xy, b.xy) + b.z) * 6.28318530718)); break;
    case LIBERA_STEP_CHECKER: v = LIBERA_SPLAT4(fmod(abs(floor(a.x * b.x) + floor(a.y * b.y)), 2.0)); break;
    case LIBERA_STEP_NOISE: v = PixelNoise(a.xy, variant, b, c, d); break;
    case LIBERA_STEP_CURL: v = PixelCurl(a.xy, b, c); break;
    case LIBERA_STEP_DISTORTION_RING:
    {
        // The ring's offset in the quad's UV directions (v grows against Up) times strength.
        float2 ring = LiberaDistortionRing(a.xy, b.x, b.y);
        v = float4(ring.x * b.z, -ring.y * b.z, 0.0, 0.0);
        break;
    }
    case LIBERA_STEP_COLOR_RAMP: v = PixelColorRamp(a.x, firstConstant + table, variant LIBERA_CONTEXT_ARGS); break;
    case LIBERA_STEP_CURVE_LUT: v = PixelCurve(a, firstConstant + table, firstConstant LIBERA_CONTEXT_ARGS); break;
    case LIBERA_STEP_SWIZZLE:
    {
        float4 lanes = max(b, float4(0.0, 0.0, 0.0, 0.0));
        v = float4(PixelLane(a, uint(lanes.x)), PixelLane(a, uint(lanes.y)), PixelLane(a, uint(lanes.z)), PixelLane(a, uint(lanes.w)));
        break;
    }
    case LIBERA_STEP_COMPOSE: v = float4(a.x, b.x, c.x, d.x); break;
    case LIBERA_STEP_ALPHA_MASK: v = float4(a.x, a.y, a.z, a.w * b.x); break;
    case LIBERA_STEP_NORMAL_FROM_HEIGHTS:
    {
        float4 how = PixelRow(firstConstant + table LIBERA_CONTEXT_ARGS);
        float up = how.y >= 0.5 ? how.x : -how.x;
        v = float4(normalize(float3(-(b.x - a.x) * how.x, (d.x - c.x) * up, 1.0)) * 0.5 + 0.5, 1.0);
        break;
    }
    case LIBERA_STEP_OUTPUT_CHANNELS:
    {
        float4 lanes = PixelRow(firstConstant + table LIBERA_CONTEXT_ARGS);
        v = PixelRow(firstConstant + table + 1u LIBERA_CONTEXT_ARGS);
        v = float4(lanes.x < 0.0 ? v.x : PixelLane(a, uint(max(lanes.x, 0.0))), lanes.y < 0.0 ? v.y : PixelLane(b, uint(max(lanes.y, 0.0))),
            lanes.z < 0.0 ? v.z : PixelLane(c, uint(max(lanes.z, 0.0))), lanes.w < 0.0 ? v.w : PixelLane(d, uint(max(lanes.w, 0.0))));
        break;
    }
    case LIBERA_STEP_PARTICLE:
    {
        if (variant == 0u) v = particle.standard;
        else if (variant == 1u) v = particle.color;
        else v = float4(1.0 - particle.lodFade.x, 1.0 - particle.lodFade.y, particle.lodFade.z, 0.0);
        break;
    }
    case LIBERA_STEP_PARTICLE_PARAM: v = PixelParticleParam(particle, firstConstant + table LIBERA_CONTEXT_ARGS); break;
    case LIBERA_STEP_SPRITE_FLIPBOOK:
    {
        place = ParticleSpriteCellUv(a.xy, particle.spriteCurrent);
        nextPlace = ParticleSpriteCellUv(a.xy, particle.spriteNext);
        blend = saturate(particle.spriteTime.x);
        break;
    }
    case LIBERA_STEP_SPRITE_FLIPBOOK_UV:
    {
        float2 cellUv = ParticleSpriteCellUv(a.xy, variant == 1u ? particle.spriteNext : particle.spriteCurrent);
        v = float4(cellUv, a.z, a.w);
        break;
    }
    case LIBERA_STEP_SPRITE_TIME: v = float4(particle.spriteTime.w, particle.spriteTime.y, particle.spriteTime.z, particle.spriteTime.x); break;
    // Soft particles (soft-particles.md): metres of scene depth behind the pixel, and metres from the camera.
    case LIBERA_STEP_DEPTH_FADE: v = LIBERA_SPLAT4(saturate(particle.view.x / max(b.x, 0.0001))); break;
    case LIBERA_STEP_CAMERA_FADE: v = LIBERA_SPLAT4(saturate((particle.view.y - b.x) / max(b.y, 0.0001))); break;
    case LIBERA_STEP_TILES:
        if (variant == 4u) v = LiberaSphereTiles(a.xy, max(floor(PixelNoiseScale(b).x * 0.2 + 0.5), 1.0), PixelNoiseSeed(b, c));
        else v = LiberaTiles(a.xy, variant, PixelNoiseScale(b), PixelNoiseSeed(b, c), clamp(c.x, 0.0, 1.0), c.y >= 0.5);
        break;
    case LIBERA_STEP_SHAPE: v = LiberaShape(a.xy, variant == 1u, b.xy, max(b.z, 0.0001), b.w * 0.0174532925199433, clamp(floor(c.x + 0.5), 3.0, 256.0), clamp(c.y, 0.01, 1.0), clamp(c.z, 0.0, 0.999)); break;
    case LIBERA_STEP_EDGE: v = LIBERA_SPLAT4(LiberaEdge(variant, a, PixelNoiseScale(b), max(c.x, 0.0), max(c.y, 0.0), pixelSize)); break;
    case LIBERA_STEP_POLAR_UV:
    {
        // Variant 1 is on a sphere, 2 the place on it around the middle.
        float2 polar = variant == 0u ? LiberaPolar(a.xy, b.xy, c.y / 360.0, c.x) : LiberaSpherePolar(a.xy, b.xy, c.y / 360.0, c.x, variant == 2u);
        v = variant == 2u ? float4(polar, 0.0, 1.0) : float4(polar, a.z, a.w);
        break;
    }
    case LIBERA_STEP_EXPOSURE_COMPENSATION: v = float4(LiberaExposureCompensation(a.xyz, LIBERA_EXPOSURE, b.x), a.w); break;
    case LIBERA_STEP_FRESNEL: v = LIBERA_SPLAT4(PixelFresnel(dot(a.xyz, a.xyz) > 0.0 ? PixelFromWorld(particle, a.xyz) : particle.normal, particle.toward, b.x, variant == 1u)); break;
    case LIBERA_STEP_SURFACE_NORMAL: v = PixelSurfaceNormal(particle, a.xyz, variant == 1u); break;
    case LIBERA_STEP_BEND_NORMAL: v = PixelBendNormal(particle, a.xyz, variant == 1u, slope); break;
#ifdef LIBERA_PIXEL_BAKE
    case LIBERA_STEP_LINES: v = PixelLines(a.xy, firstConstant + table, variant == 1u LIBERA_CONTEXT_ARGS); break;
#endif
    default: break;
    }
    if (op == LIBERA_STEP_TEXTURE_SAMPLE || op == LIBERA_STEP_SPRITE_FLIPBOOK)
    {
        uint slot = uint(max(b.x, 0.0)); // PixelTexture knows how many there are
        // #647: a picture with mipmaps is read as fine as the pixels of the surface are. A cell covers a part of its picture.
        uint reading = uint(max(b.y, 0.0)); // 1 stops at the edge, 2 is a normal map, 4 with green up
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
        if (blend > 0.0) v = lerp(v, PixelTexture(slot, nextPlace, nextSlope LIBERA_CONTEXT_ARGS), blend);
        if ((reading & 2u) != 0u) v = PixelNormalTexel(LIBERA_NORMAL_TEXEL(v), (reading & 4u) != 0u);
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
    float4 slope = LIBERA_PIXEL_SLOPE(uv);
    // After the slope: U jumps back at the end of a repeat, and a slope taken there would draw a line of the smallest mipmap.
    // -1 asks for it: above 0 the place holds the time of a particle that has its own (the sprites of Godot).
    uv = float2(particle.view.z < -0.5 ? uv.x - floor(uv.x) : uv.x, uv.y);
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
        if (op < LIBERA_STEP_PIXEL_SIZE) v = PixelMaths(op, a, b, c, d);
        else v = PixelImage(op, uint(second.w), uint(second.z), firstConstant, a, b, c, d, pixelSize, slope, particle LIBERA_CONTEXT_ARGS);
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
