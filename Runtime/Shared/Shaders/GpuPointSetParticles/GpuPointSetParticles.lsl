// GPU particles as a Point Set source (#140, docs/design/gpu-point-set-sources.md): the live particles of one system,
// in slot order, written as a Point Set region. Count counts each chunk's live slots, Scan turns the counts into
// offsets, Write writes each chunk from its offset. The arithmetic is liberafx::gpu_point_set::publishParticles
// (Runtime/Core/LbGpuPointSetSource.cpp) line by line. Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaPointSetParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

bool LiberaPointSetParticleLive(LiberaPointSetParticle p)
{
    return p.seedAlive.y != 0u && all(isfinite(p.positionAge.xyz)) && all(isfinite(p.velocityLifetime.xyz)) &&
        all(isfinite(p.color)) && all(isfinite(p.sizeRotation.xy));
}

float LiberaPointSetParticleRandom(uint key)
{
    uint hash = key * 2654435761u;
    hash = hash ^ (hash >> 15u);
    return float(hash >> 8u) * (1.0 / 16777216.0);
}

void LiberaPointSetParticleStore(uint first, uint count, float4 value)
{
    LIBERA_STORE(Region, first, asuint(value.x));
    if (count > 1u) LIBERA_STORE(Region, first + 1u, asuint(value.y));
    if (count > 2u) LIBERA_STORE(Region, first + 2u, asuint(value.z));
    if (count > 3u) LIBERA_STORE(Region, first + 3u, asuint(value.w));
}

// #175: an Event Points copy (Source.w != 0) counts when it is set, finite and of a wanted kind (the first half of the
// copies are Emit Events, kind 2; the second half deaths, kind 1).
bool LiberaPointSetParticleTaken(LiberaPointSetParticle p, uint slot, uint4 source)
{
    if (source.w == 0u) return LiberaPointSetParticleLive(p);
    uint kind = slot < source.x / 2u ? 2u : 1u;
    return (source.w & kind) != 0u && LiberaPointSetParticleLive(p);
}

LIBERA_KERNELS

void CountMain(uint3 id)
{
    uint chunk = id.x;
    uint4 source = LIBERA_CONST(Source);
    if (chunk >= source.z) return;
    uint live = 0u;
    uint end = min(source.x, (chunk + 1u) * 64u);
    LIBERA_LOOP for (uint slot = chunk * 64u; slot < end; ++slot)
        if (LiberaPointSetParticleTaken(LIBERA_LOAD(Particles, slot), slot, source)) live += 1u;
    LIBERA_STORE(Scratch, chunk, live);
}

void ScanMain(uint3 id)
{
    if (id.x != 0u) return;
    uint4 source = LIBERA_CONST(Source);
    uint offset = 0u;
    LIBERA_LOOP for (uint chunk = 0u; chunk < source.z; ++chunk)
    {
        LIBERA_STORE(Scratch, source.z + chunk, offset);
        offset += LIBERA_LOAD(Scratch, chunk);
    }
    LIBERA_STORE(Region, 0u, min(offset, source.y));
    LIBERA_STORE(Region, 1u, 0u);
    LIBERA_STORE(Region, 2u, 0u);
    LIBERA_STORE(Region, 3u, source.y);
    LIBERA_STORE(Region, 4u, 0u);
    LIBERA_STORE(Region, 5u, 0u);
    LIBERA_STORE(Region, 6u, 0u);
    LIBERA_STORE(Region, 7u, 0u);
}

void WriteMain(uint3 id)
{
    uint chunk = id.x;
    uint4 source = LIBERA_CONST(Source);
    if (chunk >= source.z) return;
    uint written = LIBERA_LOAD(Scratch, source.z + chunk);
    uint end = min(source.x, (chunk + 1u) * 64u);
    uint points = source.y;
    LIBERA_LOOP for (uint slot = chunk * 64u; slot < end; ++slot)
    {
        LiberaPointSetParticle p = LIBERA_LOAD(Particles, slot);
        if (source.w != 0u && p.seedAlive.y != 0u)
        {
            // Events are published once: clear the copy (written or dropped by the cap).
            LiberaPointSetParticle cleared = p;
            cleared.seedAlive.y = 0u;
            LIBERA_STORE(Particles, slot, cleared);
        }
        if (written >= points || !LiberaPointSetParticleTaken(p, slot, source)) continue;
        float3 velocity = p.velocityLifetime.xyz;
        float speed = sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);
        float3 normal = speed > 0.0 ? velocity / speed : float3(0.0, 1.0, 0.0);
        float life = p.velocityLifetime.w;
        float2 uv0 = float2(life > 0.0 ? clamp(p.positionAge.w / life, 0.0, 1.0) : 0.0, LiberaPointSetParticleRandom(p.seedAlive.x));
        // Columns Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4 (liberafx::gpu_point_set::kLbColumnStart).
        LiberaPointSetParticleStore(8u + written * 3u, 3u, float4(p.positionAge.xyz, 0.0));
        LiberaPointSetParticleStore(8u + 3u * points + written * 3u, 3u, float4(normal, 0.0));
        LiberaPointSetParticleStore(8u + 6u * points + written * 4u, 4u, float4(1.0, 0.0, 0.0, 1.0));
        LiberaPointSetParticleStore(8u + 10u * points + written * 2u, 2u, float4(uv0, 0.0, 0.0));
        LiberaPointSetParticleStore(8u + 12u * points + written * 2u, 2u, float4(p.sizeRotation.xy, 0.0, 0.0));
        LiberaPointSetParticleStore(8u + 14u * points + written * 4u, 4u, p.color);
        written += 1u;
    }
}
