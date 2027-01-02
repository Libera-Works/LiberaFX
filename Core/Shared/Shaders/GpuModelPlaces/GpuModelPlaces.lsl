// Where each model of a draw was in the frame before. See GpuModelPlaces.shader.json. Portable Libera shader source.
LIBERA_DECLARATIONS
LIBERA_KERNELS

void PlacesMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    uint4 options = LIBERA_CONST(Options);
    float4 rows[3];
    rows[0] = LIBERA_LOAD(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform0);
    rows[1] = LIBERA_LOAD(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform1);
    rows[2] = LIBERA_LOAD(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform2);
    float4 before[3];
    before[0] = rows[0];
    before[1] = rows[1];
    before[2] = rows[2];
    // All-zero rows: a dead or invalid particle slot. It has no place, and its entry keeps the number of an older frame.
    bool drawn = dot(abs(rows[0].xyz) + abs(rows[1].xyz) + abs(rows[2].xyz), float3(1.0, 1.0, 1.0)) > 0.0;
    if (drawn)
    {
        uint slot = options.x != 0u ? LIBERA_LOAD(Order, i).y : i;
        LiberaParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + slot);
        float age = LiberaParticleGetAge(p);
        uint3 entry = uint3(slot, slot, LiberaParticleGetSeed(p));
        if (options.y != 0u) entry = LIBERA_LOAD(Entries, slot).xyz;
        uint entries = LIBERA_CONST(TableEntries);
        if (options.z != 0u && entry.x < entries)
        {
            uint last = entry.x * 4u;
            uint4 who = LIBERA_LOAD(Before, last + 3u);
            // The same particle, not younger (the effect began again), drawn in the frame directly before.
            if (who.x == entry.z && asfloat(who.y) <= age && who.z == options.w)
            {
                before[0] = asfloat(LIBERA_LOAD(Before, last));
                before[1] = asfloat(LIBERA_LOAD(Before, last + 1u));
                before[2] = asfloat(LIBERA_LOAD(Before, last + 2u));
                before[0].w += LIBERA_CONST(Shift).x;
                before[1].w += LIBERA_CONST(Shift).y;
                before[2].w += LIBERA_CONST(Shift).z;
            }
        }
        if (entry.y < entries)
        {
            uint now = entry.y * 4u;
            LIBERA_STORE(Now, now, asuint(rows[0]));
            LIBERA_STORE(Now, now + 1u, asuint(rows[1]));
            LIBERA_STORE(Now, now + 2u, asuint(rows[2]));
            LIBERA_STORE(Now, now + 3u, uint4(entry.z, asuint(age), options.w + 1u, 0u));
        }
    }
    LIBERA_STORE(Places, i * 3u, before[0]);
    LIBERA_STORE(Places, i * 3u + 1u, before[1]);
    LIBERA_STORE(Places, i * 3u + 2u, before[2]);
}
