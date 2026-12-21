// Copies a Fluid 3D Published buffer into the two volume textures of the ray march
// (docs/design/fluid-3d.md §5.1). One thread per cell, cell index x + W * (y + H * z).
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

LIBERA_KERNELS

void CopyMain(uint3 id)
{
    uint3 size = LIBERA_CONST(Grid).xyz;
    if (id.x >= size.x || id.y >= size.y || id.z >= size.z) return;
    uint index = id.x + size.x * (id.y + size.y * id.z);
    uint cells = size.x * size.y * size.z;
    LIBERA_STORE(Fields, id, LIBERA_LOAD(Published, index));
    LIBERA_STORE(Heat, id, LIBERA_LOAD(Published, cells + index));
}
