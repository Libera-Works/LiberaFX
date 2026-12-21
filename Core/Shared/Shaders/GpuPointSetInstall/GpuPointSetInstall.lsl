// Copies a GPU Point Set source's region into a reader's World Field data (#140, docs/design/gpu-point-set-sources.md).
// The set header (26 words at block + 1 + 26 * set) was packed by liberafx::point_set::packGpu with a reservation:
// word 2 locates the region's Position column (8 words after the region's header) relative to the block, and word 11
// carries the published flag (16). Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

LIBERA_KERNELS

void InstallMain(uint3 id)
{
    uint word = id.x;
    uint4 install = LIBERA_CONST(Install);
    if (word >= install.y) return;
    uint block = LIBERA_LOAD(WorldField, 26u);
    if (block == 0u || install.x >= LIBERA_LOAD(WorldField, block)) return;
    uint header = block + 1u + 26u * install.x;
    if ((LIBERA_LOAD(WorldField, header + 11u) & 16u) == 0u) return;
    uint region = block + LIBERA_LOAD(WorldField, header + 2u) - 8u;
    LIBERA_STORE(WorldField, region + word, LIBERA_LOAD(Region, word));
    if (word == 0u) LIBERA_STORE(WorldField, header, LIBERA_LOAD(Region, 0u));
    if (word == 1u) LIBERA_STORE(WorldField, header + 1u, LIBERA_LOAD(Region, 1u));
    if (word == 2u) LIBERA_STORE(WorldField, header + 10u, LIBERA_LOAD(Region, 2u));
}
