// Copies what GpuTopology built into one RGBA32F image for engines whose materials cannot read
// buffers (Godot, #82 W8-4). Texel i sits at (i % Width, i / Width): texels 0 and 1 hold the
// counters (as bits), then 3 per point, then the segments four to a texel (as bits).
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

float4 LiberaTopologyPublishWords(uint first, uint count)
{
    uint4 words = uint4(0u, 0u, 0u, 0u);
    if (first < count) words.x = LIBERA_LOAD(Segments, first);
    if (first + 1u < count) words.y = LIBERA_LOAD(Segments, first + 1u);
    if (first + 2u < count) words.z = LIBERA_LOAD(Segments, first + 2u);
    if (first + 3u < count) words.w = LIBERA_LOAD(Segments, first + 3u);
    return asfloat(words);
}

LIBERA_KERNELS

void PublishMain(uint3 id)
{
    uint index = id.x;
    if (index >= LIBERA_CONST(Texels)) return;
    uint points = LIBERA_CONST(PointCapacity) * 3u;
    float4 value = float4(0.0, 0.0, 0.0, 0.0);
    if (index < 2u)
    {
        uint first = index * 4u;
        value = asfloat(uint4(LIBERA_LOAD(Counters, first), LIBERA_LOAD(Counters, first + 1u),
            LIBERA_LOAD(Counters, first + 2u), LIBERA_LOAD(Counters, first + 3u)));
    }
    else if (index < 2u + points)
    {
        value = LIBERA_LOAD(Points, index - 2u);
    }
    else
    {
        // Only the built segments are meaningful; the rest stay zero.
        uint segments = min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity));
        value = LiberaTopologyPublishWords((index - 2u - points) * 4u, segments);
    }
    LIBERA_STORE(Output, int2(int(index % LIBERA_CONST(Width)), int(index / LIBERA_CONST(Width))), value);
}
