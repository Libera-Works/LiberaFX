// The box of everything that a draw drew (#413, docs/design/bounds.md "What the preview measures"), kept in the six words of Box by
// kernels that run side by side: words 0-2 the highest place on X, Y, Z, words 3-5 the highest of the places times -1, each as a key
// that sorts as the number does. 0 = nothing was drawn. Core reads them (host::decodeDrawnBox). Portable Libera shader source.
uint LiberaDrawnKey(float value)
{
    uint bits = asuint(value);
    return (bits & 0x80000000u) != 0u ? ~bits : bits | 0x80000000u;
}

void LiberaDrawnAdd(uint axis, float2 span)
{
    LIBERA_ATOMIC_MAX(Box, axis, LiberaDrawnKey(span.y));
    LIBERA_ATOMIC_MAX(Box, axis + 3u, LiberaDrawnKey(-span.x));
}
