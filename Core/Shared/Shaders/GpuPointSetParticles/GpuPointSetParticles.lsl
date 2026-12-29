// GPU particles as a Point Set source (#140, docs/design/gpu-point-set-sources.md): the live particles of one system,
// in slot order, written as a Point Set region. Count counts each chunk's live slots, Scan turns the counts into
// offsets, Write writes each chunk from its offset. The arithmetic is liberafx::gpu_point_set::publishParticles
// (Core/Source/PointSets/LbGpuPointSetSource.cpp) line by line. Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

bool LiberaPointSetParticleLive(LiberaParticle p)
{
    return LiberaParticleGetAlive(p) && all(isfinite(LiberaParticleGetPosition(p))) && all(isfinite(LiberaParticleGetVelocity(p))) &&
        all(isfinite(LiberaParticleGetColor(p))) && all(isfinite(LiberaParticleGetSize(p)));
}



void LiberaPointSetParticleStore(uint first, uint count, float4 value)
{
    LIBERA_STORE(Region, first, asuint(value.x));
    if (count > 1u) LIBERA_STORE(Region, first + 1u, asuint(value.y));
    if (count > 2u) LIBERA_STORE(Region, first + 2u, asuint(value.z));
    if (count > 3u) LIBERA_STORE(Region, first + 3u, asuint(value.w));
}

// Source.w: the event kinds in bits 0 to 7 (0: the living particles), the names of the Emit Events in bits 8 to 15 (0: all), and bit 17 when the region stores Velocity (#347,
// liberafx::gpu_point_set::kLbPublishKinds, kLbPublishVelocity).
// #175: an Event Points copy counts when it is set, finite and of a wanted kind (the first half of the
// copies are Emit Events, kind 2; the second half deaths, kind 1).
bool LiberaPointSetParticleTaken(LiberaParticle p, uint slot, uint4 source)
{
    uint wanted = source.w & 255u;
    if (wanted == 0u) return LiberaPointSetParticleLive(p);
    // #193 broken links (kind 4): after the particle events, two tenths of the copies.
    if (wanted == 4u) return slot >= source.x / 10u * 2u && LiberaPointSetParticleLive(p);
    uint kind = slot < source.x / 2u ? 2u : 1u;
    uint names = source.w >> 8u & 255u;
    if (kind == 2u && names != 0u && (LiberaEventGetNames(p) & names) == 0u) return false;
    return (wanted & kind) != 0u && LiberaPointSetParticleLive(p);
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
    LIBERA_STORE(Region, 5u, source.w == 4u ? 2u : (source.w & 0x20000u) != 0u ? 3u : 0u);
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
    LIBERA_LOOP for (uint slot = chunk * 64u; slot < end && written < points; ++slot)
    {
        LiberaParticle p = LIBERA_LOAD(Particles, slot);
        if (!LiberaPointSetParticleTaken(p, slot, source)) continue;
        float3 velocity = LiberaParticleGetVelocity(p);
        float speed = sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);
        float3 normal = speed > 0.0 ? velocity / speed : float3(0.0, 1.0, 0.0);
        float life = LiberaParticleGetLifetime(p);
        float2 uv0 = float2(life > 0.0 ? clamp(LiberaParticleGetAge(p) / life, 0.0, 1.0) : 0.0, LiberaParticleRandom(LiberaParticleGetSeed(p)));
        // An event copy has the part of its life in Age already (LiberaEventCopy), a broken link its stretch.
        if ((source.w & 255u) != 0u) uv0.x = LiberaParticleGetAge(p);
        // Columns Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4 (liberafx::gpu_point_set::kLbColumnStart).
        LiberaPointSetParticleStore(8u + written * 3u, 3u, float4(LiberaParticleGetPosition(p), 0.0));
        LiberaPointSetParticleStore(8u + 3u * points + written * 3u, 3u, float4(normal, 0.0));
        LiberaPointSetParticleStore(8u + 6u * points + written * 4u, 4u, float4(1.0, 0.0, 0.0, 1.0));
        LiberaPointSetParticleStore(8u + 10u * points + written * 2u, 2u, float4(uv0, 0.0, 0.0));
        LiberaPointSetParticleStore(8u + 12u * points + written * 2u, 2u, float4(LiberaParticleGetSize(p), 0.0, 0.0));
        LiberaPointSetParticleStore(8u + 14u * points + written * 4u, 4u, LiberaParticleGetColor(p));
        // #193 broken links: the user columns PointA and PointB.
        if (source.w == 4u)
        {
            LiberaPointSetParticleStore(8u + 18u * points + written * 4u, 4u, float4(life, 0.0, 0.0, 0.0));
            LiberaPointSetParticleStore(8u + 22u * points + written * 4u, 4u, float4(LiberaParticleGetRotation(p), 0.0, 0.0, 0.0));
        }
        else if ((source.w & 0x20000u) != 0u) LiberaPointSetParticleStore(8u + 18u * points + written * 4u, 4u, float4(velocity, 0.0));
        written += 1u;
    }
}
