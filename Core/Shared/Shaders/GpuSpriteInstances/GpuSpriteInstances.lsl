// GPU sprites as quad model instances (docs/design/sprite-materials.md). The sprite Render Graph
// gives, in effect world space, a position, right and up axes, a size and a color; the engine draws
// a built-in unit quad (corners at +-0.5 in model x/y) with the sprite's material, so
// M = [right * size.x, up * size.y, normalize(cross(right, up)), position]. A composition draws each
// part as its own instance (Parts instances per particle slot), placed and sized by its timeline: the part turns as
// a rigid rectangle (the CPU Sprite Renderer's rule; #151 fixed a shear of non-square sprites).
// MoreSlots.z set (#151 fix 2b, a CPU sprite drawn here): instances are part-major (every particle's part 0, then
// part 1, ...) and channel 19 is the CPU instance random, in Custom1 (LbCpuSpriteGpu.h).
// Besides the transform and color (channels 0-3) each instance gets the system custom-data
// channels 4-19 the material helpers read: current rect, next rect, blend / frame position /
// frame count / phase, age / normalized age / lifetime / random. Portable Libera shader source: docs/design/shader-sdk.md.
#define LiberaSpriteRead(index) LIBERA_LOAD(Timeline, index)

LIBERA_DECLARATIONS

float3 LiberaGpuSpriteOutput3(uint row, uint slot)
{
    return float3(LIBERA_LOAD(Outputs, row + slot), LIBERA_LOAD(Outputs, row + slot + 1u), LIBERA_LOAD(Outputs, row + slot + 2u));
}

void LiberaGpuSpriteStore(uint i, float4 r0, float4 r1, float4 r2, float4 color, float4 a, float4 b, float4 c, float4 d)
{
    LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform0, r0);
    LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform1, r1);
    LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform2, r2);
    LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Color, color);
    LIBERA_STORE(Custom, i * LiberaSpriteChannels_ROWS + LiberaSpriteChannels_RectCurrent, a);
    LIBERA_STORE(Custom, i * LiberaSpriteChannels_ROWS + LiberaSpriteChannels_RectNext, b);
    LIBERA_STORE(Custom, i * LiberaSpriteChannels_ROWS + LiberaSpriteChannels_Flipbook, c);
    LIBERA_STORE(Custom, i * LiberaSpriteChannels_ROWS + LiberaSpriteChannels_Particle, d);
}

LIBERA_KERNELS

void InstancesMain(uint3 id)
{
    uint4 info = LIBERA_CONST(SpriteInfo);
    uint parts = max(info.x, 1u);
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity) * parts) return;
    uint4 more = LIBERA_CONST(MoreSlots);
    bool cpuSprite = more.z != 0u;
    uint rank = cpuSprite ? i % LIBERA_CONST(Capacity) : i / parts;
    uint part = cpuSprite ? i / LIBERA_CONST(Capacity) : i - rank * parts;
    // #168: with a Sort Mode the rank-th entry of the sorted table names the slot drawn (dead slots sort last).
    uint slot = info.w != 0u ? LIBERA_LOAD(Order, rank).y : rank;
    LIBERA_STORE(DrawnSlots, i, slot);
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    LiberaParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + slot);
    if (!LiberaParticleGetAlive(p))
    {
        LiberaGpuSpriteStore(i, zero, zero, zero, zero, zero, zero, zero, zero);
        return;
    }
    uint row = slot * LIBERA_CONST(OutputStride);
    uint4 slots = LIBERA_CONST(Slots);
    float3 position = LiberaGpuSpriteOutput3(row, slots.x);
    float3 right = LiberaGpuSpriteOutput3(row, slots.y);
    float3 up = LiberaGpuSpriteOutput3(row, slots.z);
    float2 size = float2(LIBERA_LOAD(Outputs, row + more.x), LIBERA_LOAD(Outputs, row + more.x + 1u));
    float4 color = float4(LIBERA_LOAD(Outputs, row + more.y), LIBERA_LOAD(Outputs, row + more.y + 1u),
        LIBERA_LOAD(Outputs, row + more.y + 2u), LIBERA_LOAD(Outputs, row + more.y + 3u));
    float age = LiberaParticleGetAge(p);
    float lifetime = LiberaParticleGetLifetime(p);
    float4 current = float4(0.0, 0.0, 1.0, 1.0);
    float4 next = current;
    float blend = 0.0;
    float framePosition = 0.0;
    float frameCount = 1.0;
    float phase = 0.0;
    float2 offset = float2(0.0, 0.0);
    float2 partScale = float2(1.0, 1.0);
    float angle = 0.0;
    if (info.z != 0u)
    {
        float4 uv;
        LiberaSpriteSample(part, age, uv, offset, partScale, angle);
        LiberaSpriteFlipbook(part, age, info.y != 0u, current, next, blend, framePosition, frameCount, phase);
    }
    // The part's 2D placement on the quad (scale, then turn, then offset in units of size).
    float cs = LiberaMathCos(angle);
    float sn = LiberaMathSin(angle);
    float3 sx = right * size.x;
    float3 sy = up * size.y;
    // Turn the unit axes, then size them: a rigid rectangle (scaling first would shear a non-square sprite).
    float3 c0 = (right * cs + up * sn) * (size.x * partScale.x);
    float3 c1 = (up * cs - right * sn) * (size.y * partScale.y);
    float3 c2 = normalize(cross(right, up));
    float3 center = position + sx * offset.x + sy * offset.y;
    float4 r0 = LiberaInstanceRow(0u, center, c0, c1, c2);
    float4 r1 = LiberaInstanceRow(1u, center, c0, c1, c2);
    float4 r2 = LiberaInstanceRow(2u, center, c0, c1, c2);
    float4 times = float4(blend, framePosition, frameCount, phase);
    // Channel 19: the particle's random 0..1 (#213: the CPU's material value standard[3] for the same particle); a CPU
    // sprite's own instance random with the CPU flag: an uploaded particle has its bits in the place of the seed.
    float4 ages = float4(age, lifetime > 0.0 ? saturate(age / lifetime) : 0.0, lifetime, cpuSprite ? asfloat(LiberaParticleGetSeed(p)) : LiberaParticleRandom(LiberaParticleGetSeed(p)));
    bool valid = LiberaInstanceFinite(r0) && LiberaInstanceFinite(r1) && LiberaInstanceFinite(r2) &&
        LiberaInstanceFinite(color) && LiberaInstanceFinite(current) && LiberaInstanceFinite(next) &&
        LiberaInstanceFinite(times) && LiberaInstanceFinite(ages);
    if (valid) LiberaGpuSpriteStore(i, r0, r1, r2, color, current, next, times, ages);
    else LiberaGpuSpriteStore(i, zero, zero, zero, zero, zero, zero, zero, zero);
}
