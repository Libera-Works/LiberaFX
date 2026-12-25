// #301: the spare side directions of a built strip. A strip whose direction is parallel to its facing reference has no
// side of its own there (the cross product is zero); the draw then takes the direction the strip turns in, stored with
// the point. It is built once with the points and depends on no view. Reads and writes the gpu-topology Points buffer;
// the rule itself is GpuTopologyStrip's (LiberaTopologyStripSpareStep), the CPU strip's is LbRibbonFrame.h.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// The strip direction the draw uses at a built point; the point's next link stands in for the chord at a fold back.
float3 LiberaRibbonSpareTangent(uint i, uint first, uint last, bool closed, uint reach)
{
    uint before = LiberaTopologyStripBefore(i, first, last, closed, reach);
    uint after = LiberaTopologyStripAfter(i, first, last, closed, reach);
    float3 here = LIBERA_LOAD(Points, i * 3u).xyz;
    float3 next = LIBERA_LOAD(Points, after * 3u).xyz;
    float3 direction = LiberaTopologyStripDirection(LIBERA_LOAD(Points, before * 3u).xyz, here, next, next - here);
    return LiberaTopologyStripSafeNormal(direction, float3(0.0, 0.0, 0.0));
}

// A point with a Render Graph Normal or Width Direction keeps it: its side is already settled.
void LiberaRibbonSpareStore(uint i, float3 spare)
{
    float4 strip = LIBERA_LOAD(Points, i * 3u + 2u);
    if (LiberaTopologyStripSettled(asuint(strip.y))) return;
    LIBERA_STORE(Points, i * 3u + 2u, float4(strip.x, asfloat(LiberaTopologyStripPackSpare(spare)), strip.z, strip.w));
}

// Walks the strip [first, last] on one thread. A straight run takes the turn before it; one that starts the strip has
// none and takes the first turn after it. A strip with no turn at all stores 0 (the draw's fixed axis, the same along it).
// #409: a Catmull-Rom strip swings before a turn, so its walk goes over the built points only, curvePieces apart (1: every
// point), and the points added between two of them mix theirs.
void LiberaRibbonStoreSpares(uint first, uint last, bool closed, uint curvePieces)
{
    uint pieces = max(curvePieces, 1u);
    if (last < first + 2u * pieces) return; // two points: one direction, no turn
    uint end = closed ? last - pieces : last;
    float3 spare = float3(0.0, 0.0, 0.0);
    float3 before = float3(0.0, 0.0, 0.0);
    if (closed) before = LiberaRibbonSpareTangent(last - pieces, first, last, closed, pieces);
    uint turned = last + 1u; // the first point with a spare direction, and the strip's direction there
    float3 turnedTangent = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (uint k = first; k <= end; k += pieces)
    {
        float3 tangent = LiberaRibbonSpareTangent(k, first, last, closed, pieces);
        if (length(tangent) > 0.0)
        {
            spare = LiberaTopologyStripSpareStep(spare, before, tangent);
            before = tangent;
        }
        if (turned > last && length(spare) > 0.0)
        {
            turned = k;
            turnedTangent = tangent;
        }
        LiberaRibbonSpareStore(k, spare);
    }
    // A strip that never turns has nothing to give the points before the turn.
    LIBERA_LOOP for (uint j = first; turned <= last && j < turned; j += pieces)
        LiberaRibbonSpareStore(j, LiberaTopologyStripSpareStep(float3(0.0, 0.0, 0.0), turnedTangent,
            LiberaRibbonSpareTangent(j, first, last, closed, pieces)));
    if (turned <= last && closed)
    {
        // The seam is the first point again (#186).
        float4 seam = LIBERA_LOAD(Points, last * 3u + 2u);
        LIBERA_STORE(Points, last * 3u + 2u, float4(seam.x, LIBERA_LOAD(Points, first * 3u + 2u).y, seam.z, seam.w));
    }
    if (pieces == 1u) return;
    LIBERA_LOOP for (uint i = first + 1u; i < last; ++i)
    {
        uint step = (i - first) % pieces;
        if (step == 0u) continue;
        LiberaRibbonSpareStore(i, LiberaTopologyStripSpare(asuint(LIBERA_LOAD(Points, (i - step) * 3u + 2u).y),
            asuint(LIBERA_LOAD(Points, (i - step + pieces) * 3u + 2u).y), float(step) / float(pieces)));
    }
}
