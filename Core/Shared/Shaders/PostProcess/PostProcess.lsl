// Post Process composite (docs/design/post-process.md #112) as a compute pass; the arithmetic is PostProcessColour.lsl.
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

LIBERA_KERNELS

void CompositeMain(uint3 id)
{
    uint4 size = LIBERA_CONST(Size);
    if (id.x >= size.x || id.y >= size.y)
    {
        return;
    }
    LIBERA_STORE(Output, id.xy, LiberaPostProcessColour(id.xy, 1.0));
}
