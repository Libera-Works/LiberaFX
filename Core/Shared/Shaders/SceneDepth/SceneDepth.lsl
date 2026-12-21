// Scene Depth (world-layers.md W7c): device depth -> linear view depth in host units.
// A texel with no surface (the far plane / sky) becomes 0, which the particle ops treat as empty.
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

LIBERA_KERNELS

void LinearizeMain(uint3 id)
{
    uint4 size = LIBERA_CONST(Size);
    if (id.x >= size.x || id.y >= size.y) return;
    float4 t = LIBERA_CONST(Transform);
    float4 flags = LIBERA_CONST(Flags);
    // #175: a small copy for CPU particles samples every step-th texel (the centre of each step x step block).
    int step = max(int(flags.z), 1);
    float d = LIBERA_LOAD(Depth, int2(id.xy) * step + int2(step / 2, step / 2) + int2(size.zw)).r;
    bool empty = flags.x != 0.0 ? d <= flags.y : d >= flags.y;
    float z = d * t.x + t.y + 1.0 / (d * t.z - t.w);
    LIBERA_STORE(Output, id.xy, float4(empty || !(z > 0.0) || !(z < 3.0e38) ? 0.0 : z, 0.0, 0.0, 0.0));
}
