// The U of a ribbon strip (#89): the GPU twin of liberafx::ribbon::ribbonU in
// Core/include/liberafx/engine/Renderer/LbRibbonUv.h. Keep both in step. No bindings.
// Portable Libera shader source: see docs/design/shader-sdk.md.
//
// mode is LIBERA_RIBBON_UV_*: 0 Stretch, 1 Tile, 2 3-Slice (Length), 3 3-Slice (Ratio),
// 4 Tile (World) (#149): like Tile; the caller adds the strip's U origin (the length
// already trimmed off its first point, wrapped into [0, repeat length)) to d.
// uv packs the mode's settings: Tile (repeat length, 0, 0, 0); 3-Slice (head, tail,
// head U, tail U) where head and tail are world lengths (Length) or fractions of
// the strip (Ratio). 3-Slice maps the head to U 0..headU, the tail to 1 - tailU..1
// and stretches the body between them; a head and tail longer than the strip
// together shrink proportionally. fallback is the U of a zero-length strip.
float LiberaRibbonU(uint mode, float4 uv, float d, float total, float fallback)
{
    if (mode == 1u || mode == 4u) return d / max(uv.x, 0.000001);
    if (!(total > 0.0)) return fallback;
    if (mode != 2u && mode != 3u) return d / total;
    float head = mode == 3u ? uv.x * total : uv.x;
    float tail = mode == 3u ? uv.y * total : uv.y;
    float ends = head + tail;
    if (ends > total)
    {
        head *= total / ends;
        tail *= total / ends;
    }
    if (d < head) return uv.z * d / head;
    float bodyEnd = total - tail;
    if (d > bodyEnd && tail > 0.0) return 1.0 - uv.w * (total - d) / tail;
    float body = bodyEnd - head;
    if (!(body > 0.0)) return uv.z;
    return uv.z + (1.0 - uv.z - uv.w) * (d - head) / body;
}

// How far towards the tail a point is (1 the tail, 0 the head), for the tail's width and alpha; fallback for a strip
// without length. Clamped (#301): a GPU's x / x may be a little over 1 (seen: 1.00000012, for one length in 365), which
// made the tail's width negative with Tail Width 0.
float LiberaRibbonTail(float travelled, float total, float fallback)
{
    return total > 0.0 ? clamp((total - travelled) / total, 0.0, 1.0) : fallback;
}
