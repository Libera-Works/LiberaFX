// A GPU topology as a Point Set source (#140, docs/design/gpu-point-set-sources.md): every built point becomes a point
// (Position, Normal up, Tangent along its strip, UV0 = (along the strip 0 to 1, strip number), UV1 = (width, strip
// number), Color) and every kept segment a line, with the running length table Surface sampling reads. Count counts
// each chunk's strip starts and kept segments (and sums their lengths), Scan turns them into offsets, Write writes each
// chunk from its offsets. The arithmetic is liberafx::gpu_point_set::publishTopology
// (Core/Source/PointSets/LbGpuPointSetSource.cpp) line by line. Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

uint LiberaPointSetTopologyKept()
{
    uint4 source = LIBERA_CONST(Source);
    return min(min(LIBERA_LOAD(Counters, 0u), source.x), source.y);
}

bool LiberaPointSetTopologySegmentKept(uint start, uint kept)
{
    return start < kept && start + 1u < kept; // one that the Filter dropped has bit 31
}

float LiberaPointSetTopologyLength(uint start)
{
    float3 d = LIBERA_LOAD(Points, (start + 1u) * 3u).xyz - LIBERA_LOAD(Points, start * 3u).xyz;
    return sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

void LiberaPointSetTopologyStore(uint first, uint count, float4 value)
{
    LIBERA_STORE(Region, first, asuint(value.x));
    if (count > 1u) LIBERA_STORE(Region, first + 1u, asuint(value.y));
    if (count > 2u) LIBERA_STORE(Region, first + 2u, asuint(value.z));
    if (count > 3u) LIBERA_STORE(Region, first + 3u, asuint(value.w));
}

LIBERA_KERNELS

void CountMain(uint3 id)
{
    uint chunk = id.x;
    uint4 source = LIBERA_CONST(Source);
    if (chunk >= source.w) return;
    uint kept = LiberaPointSetTopologyKept();
    uint starts = 0u;
    uint pointEnd = min(kept, (chunk + 1u) * 64u);
    LIBERA_LOOP for (uint index = chunk * 64u; index < pointEnd; ++index)
        if ((asuint(LIBERA_LOAD(Points, index * 3u + 2u).z) & 2147483647u) == index) starts += 1u; // bit 31: closed (#186)
    uint segments = 0u;
    float length = 0.0;
    uint segmentEnd = min(min(LIBERA_LOAD(Counters, 1u), source.x), (chunk + 1u) * 64u);
    LIBERA_LOOP for (uint k = chunk * 64u; k < segmentEnd; ++k)
    {
        uint start = LIBERA_LOAD(Segments, k);
        if (!LiberaPointSetTopologySegmentKept(start, kept)) continue;
        segments += 1u;
        length += LiberaPointSetTopologyLength(start);
    }
    LIBERA_STORE(Scratch, chunk, starts);
    LIBERA_STORE(Scratch, 2u * source.w + chunk, segments);
    LIBERA_STORE(Scratch, 3u * source.w + chunk, asuint(length));
}

void ScanMain(uint3 id)
{
    if (id.x != 0u) return;
    uint4 source = LIBERA_CONST(Source);
    uint starts = 0u;
    uint segments = 0u;
    float running = 0.0;
    LIBERA_LOOP for (uint chunk = 0u; chunk < source.w; ++chunk)
    {
        LIBERA_STORE(Scratch, source.w + chunk, starts);
        LIBERA_STORE(Scratch, 4u * source.w + chunk, segments);
        LIBERA_STORE(Scratch, 5u * source.w + chunk, asuint(running));
        starts += LIBERA_LOAD(Scratch, chunk);
        segments += LIBERA_LOAD(Scratch, 2u * source.w + chunk);
        running += asfloat(LIBERA_LOAD(Scratch, 3u * source.w + chunk));
    }
    uint kept = LiberaPointSetTopologyKept();
    uint primitives = min(segments, source.z);
    LIBERA_STORE(Region, 0u, kept);
    LIBERA_STORE(Region, 1u, primitives);
    // Word 2 (the total length) is written by the Write thread that writes the last segment.
    if (primitives == 0u) LIBERA_STORE(Region, 2u, 0u);
    LIBERA_STORE(Region, 3u, source.y);
    LIBERA_STORE(Region, 4u, source.z);
    LIBERA_STORE(Region, 5u, 1u);
    LIBERA_STORE(Region, 6u, 0u);
    LIBERA_STORE(Region, 7u, 0u);
}

void WriteMain(uint3 id)
{
    uint chunk = id.x;
    uint4 source = LIBERA_CONST(Source);
    if (chunk >= source.w) return;
    uint kept = LiberaPointSetTopologyKept();
    uint points = source.y;
    // Points: the strip number counts the strip starts up to the point, minus one.
    uint starts = LIBERA_LOAD(Scratch, source.w + chunk);
    uint pointEnd = min(kept, (chunk + 1u) * 64u);
    LIBERA_LOOP for (uint index = chunk * 64u; index < pointEnd; ++index)
    {
        float4 positionWidth = LIBERA_LOAD(Points, index * 3u);
        float4 color = LIBERA_LOAD(Points, index * 3u + 1u);
        float4 extra = LIBERA_LOAD(Points, index * 3u + 2u);
        uint first = asuint(extra.z) & 2147483647u; // bit 31: a closed strip (#186)
        uint last = min(asuint(extra.w), kept - 1u);
        if (first == index) starts += 1u;
        uint fromIndex = index < last ? index : (index > first ? index - 1u : index);
        uint toIndex = index < last ? index + 1u : index;
        float3 d = LIBERA_LOAD(Points, toIndex * 3u).xyz - LIBERA_LOAD(Points, fromIndex * 3u).xyz;
        float length = sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        float4 tangent = length > 0.0 ? float4(d / length, 1.0) : float4(1.0, 0.0, 0.0, 1.0);
        float strip = float(starts == 0u ? 0u : starts - 1u);
        uint span = last > first ? last - first : 0u;
        float u = span > 0u && index >= first ? float(index - first) / float(span) : 0.0;
        LiberaPointSetTopologyStore(8u + index * 3u, 3u, float4(positionWidth.xyz, 0.0));
        LiberaPointSetTopologyStore(8u + 3u * points + index * 3u, 3u, float4(0.0, 1.0, 0.0, 0.0));
        LiberaPointSetTopologyStore(8u + 6u * points + index * 4u, 4u, tangent);
        LiberaPointSetTopologyStore(8u + 10u * points + index * 2u, 2u, float4(u, strip, 0.0, 0.0));
        LiberaPointSetTopologyStore(8u + 12u * points + index * 2u, 2u, float4(positionWidth.w, strip, 0.0, 0.0));
        LiberaPointSetTopologyStore(8u + 14u * points + index * 4u, 4u, color);
    }
    // Segments: kept ones in buffer order, each with the running length up to its end.
    uint primitives = source.z;
    uint corners = 8u + 18u * points;
    uint table = corners + 3u * primitives;
    uint total = min(LIBERA_LOAD(Region, 1u), primitives);
    uint written = LIBERA_LOAD(Scratch, 4u * source.w + chunk);
    float running = asfloat(LIBERA_LOAD(Scratch, 5u * source.w + chunk));
    uint segmentEnd = min(min(LIBERA_LOAD(Counters, 1u), source.x), (chunk + 1u) * 64u);
    LIBERA_LOOP for (uint k = chunk * 64u; k < segmentEnd && written < primitives; ++k)
    {
        uint start = LIBERA_LOAD(Segments, k);
        if (!LiberaPointSetTopologySegmentKept(start, kept)) continue;
        running += LiberaPointSetTopologyLength(start);
        LIBERA_STORE(Region, corners + 3u * written, start);
        LIBERA_STORE(Region, corners + 3u * written + 1u, start + 1u);
        LIBERA_STORE(Region, corners + 3u * written + 2u, start + 1u);
        LIBERA_STORE(Region, table + written, asuint(running));
        if (written + 1u == total) LIBERA_STORE(Region, 2u, asuint(running));
        written += 1u;
    }
}
