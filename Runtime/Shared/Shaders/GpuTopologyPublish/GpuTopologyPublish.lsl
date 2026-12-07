// Copies what GpuTopology built into one RGBA32F image for engines whose materials cannot read
// buffers (Godot, #82 W8-4). Texel i sits at (i % Width, i / Width): texels 0 and 1 hold the
// counters (as bits), then 3 per point, then the segments four to a texel (as bits).
// Portable Libra shader source: see docs/design/shader-sdk.md.
LIBRA_DECLARATIONS

float4 LibraTopologyPublishWords(uint first, uint count)
{
    uint4 words = uint4(0u, 0u, 0u, 0u);
    if (first < count) words.x = LIBRA_LOAD(Segments, first);
    if (first + 1u < count) words.y = LIBRA_LOAD(Segments, first + 1u);
    if (first + 2u < count) words.z = LIBRA_LOAD(Segments, first + 2u);
    if (first + 3u < count) words.w = LIBRA_LOAD(Segments, first + 3u);
    return asfloat(words);
}

LIBRA_KERNELS

void PublishMain(uint3 id)
{
    uint index = id.x;
    if (index >= LIBRA_CONST(Texels)) return;
    uint points = LIBRA_CONST(PointCapacity) * 3u;
    float4 value = float4(0.0, 0.0, 0.0, 0.0);
    if (index < 2u)
    {
        uint first = index * 4u;
        value = asfloat(uint4(LIBRA_LOAD(Counters, first), LIBRA_LOAD(Counters, first + 1u),
            LIBRA_LOAD(Counters, first + 2u), LIBRA_LOAD(Counters, first + 3u)));
    }
    else if (index < 2u + points)
    {
        value = LIBRA_LOAD(Points, index - 2u);
    }
    else
    {
        // Only the built segments are meaningful; the rest stay zero.
        uint segments = min(LIBRA_LOAD(Counters, 1u), LIBRA_CONST(SegmentCapacity));
        value = LibraTopologyPublishWords((index - 2u - points) * 4u, segments);
    }
    LIBRA_STORE(Output, int2(int(index % LIBRA_CONST(Width)), int(index / LIBRA_CONST(Width))), value);
}
