// Copies the coarse grid of a tagged fluid (#455, docs/design/fluid-fields.md): Install into a reader's World Field data
// (4 words a cell), Keep into the grid that holds it for the readers of the next frame.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

LIBERA_KERNELS

void InstallMain(uint3 id)
{
    uint4 copy = LIBERA_CONST(Copy);
    if (id.x >= copy.y) return;
    float4 cell = LIBERA_LOAD(Cells, id.x);
    uint word = copy.x + id.x * 4u;
    LIBERA_STORE(WorldField, word, asuint(cell.x));
    LIBERA_STORE(WorldField, word + 1u, asuint(cell.y));
    LIBERA_STORE(WorldField, word + 2u, asuint(cell.z));
    LIBERA_STORE(WorldField, word + 3u, asuint(cell.w));
}

void KeepMain(uint3 id)
{
    if (id.x < LIBERA_CONST(Copy).y) LIBERA_STORE(Kept, id.x, LIBERA_LOAD(Cells, id.x));
}
