// GPU particles as World Field sources (#82 W6-3): the "reduce on the GPU, then read
// back a little" rule of docs/design/world-layers.md §11. Each live particle finds its
// coarse cell (Cell units, ±512 cells around the simulation origin), claims a slot of
// the hash table for that cell with a compare-exchange and adds itself: count and its
// offset inside the cell. The CPU turns every occupied slot into one point at the
// cells' particle mean. Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaFieldParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

LIBERA_KERNELS

// Slots start after 4 header words and have 5 words each; a cell probes 16 slots.
void ReduceMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Capacity)) return;
    LiberaFieldParticle p = LIBERA_LOAD(Particles, slot);
    if (p.seedAlive.y == 0u) return;
    float3 position = p.positionAge.xyz;
    if (!(isfinite(position.x) && isfinite(position.y) && isfinite(position.z))) return;
    float cell = LIBERA_CONST(Cell);
    float3 scaled = position / cell;
    float3 floored = floor(scaled);
    float3 grid = floored + 512.0;
    if (grid.x < 0.0 || grid.y < 0.0 || grid.z < 0.0 || grid.x >= 1024.0 || grid.y >= 1024.0 || grid.z >= 1024.0)
    {
        LIBERA_ATOMIC_ADD(Cells, 1u, 1u);
        return;
    }
    uint3 c = uint3(grid);
    uint key = c.x | (c.y << 10) | (c.z << 20);
    uint3 offset = min(uint3((scaled - floored) * 1024.0), uint3(1023u, 1023u, 1023u));
    uint slots = LIBERA_CONST(SlotCount);
    uint home = (key * 2654435761u) % slots;
    for (uint probe = 0u; probe < 16u; ++probe)
    {
        uint index = (home + probe) % slots;
        uint base = 4u + index * 5u;
        uint previous = LIBERA_ATOMIC_COMPARE_EXCHANGE(Cells, base, 0u, key + 1u);
        if (previous == 0u) LIBERA_ATOMIC_ADD(Cells, 0u, 1u);
        if (previous == 0u || previous == key + 1u)
        {
            LIBERA_ATOMIC_ADD(Cells, base + 1u, 1u);
            LIBERA_ATOMIC_ADD(Cells, base + 2u, offset.x);
            LIBERA_ATOMIC_ADD(Cells, base + 3u, offset.y);
            LIBERA_ATOMIC_ADD(Cells, base + 4u, offset.z);
            return;
        }
    }
    LIBERA_ATOMIC_ADD(Cells, 1u, 1u);
}
