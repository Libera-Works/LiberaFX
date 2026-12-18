// #301: the spare side directions of a built strip. A strip whose direction is parallel to its facing reference has no
// side of its own there (the cross product is zero); the draw then takes the direction the strip turns in, stored with
// the point. It is built once with the points and depends on no view. Reads and writes the gpu-topology Points buffer;
// the rule itself is GpuTopologyStrip's (LiberaTopologyStripSpareStep), the CPU strip's is LbRibbonFrame.h.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// The strip direction the draw uses at a built point (the derivative of LiberaTopologyStripCurve there).
float3 LiberaRibbonSpareTangent(uint i, uint first, uint last, bool closed)
{
    uint before = LiberaTopologyStripBefore(i, first, last, closed);
    uint after = LiberaTopologyStripAfter(i, first, last, closed);
    float3 here = LIBERA_LOAD(Points, i * 3u).xyz;
    float3 direction = LIBERA_LOAD(Points, after * 3u).xyz - LIBERA_LOAD(Points, before * 3u).xyz;
    if (length(direction) <= 0.000000000001) direction = LIBERA_LOAD(Points, after * 3u).xyz - here; // a fold back
    return LiberaTopologyStripSafeNormal(direction, float3(0.0, 0.0, 0.0));
}

// A point with a Render Graph Normal keeps it: its side is already settled.
void LiberaRibbonSpareStore(uint i, float3 spare)
{
    float4 strip = LIBERA_LOAD(Points, i * 3u + 2u);
    if (LiberaTopologyStripHasNormal(asuint(strip.y))) return;
    LIBERA_STORE(Points, i * 3u + 2u, float4(strip.x, asfloat(LiberaTopologyStripPackSpare(spare)), strip.z, strip.w));
}

// Walks the strip [first, last] on one thread. A straight run takes the turn before it; one that starts the strip has
// none and takes the first turn after it. A strip with no turn at all stores 0 (the draw's fixed axis, the same along it).
void LiberaRibbonStoreSpares(uint first, uint last, bool closed)
{
    if (last < first + 2u) return; // two points: one direction, no turn
    uint end = closed ? last - 1u : last;
    float3 spare = float3(0.0, 0.0, 0.0);
    float3 before = float3(0.0, 0.0, 0.0);
    if (closed) before = LiberaRibbonSpareTangent(last - 1u, first, last, closed);
    uint turned = last + 1u; // the first point with a spare direction, and the strip's direction there
    float3 turnedTangent = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (uint k = first; k <= end; ++k)
    {
        float3 tangent = LiberaRibbonSpareTangent(k, first, last, closed);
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
    if (turned > last) return; // it never turns
    LIBERA_LOOP for (uint j = first; j < turned; ++j)
        LiberaRibbonSpareStore(j, LiberaTopologyStripSpareStep(float3(0.0, 0.0, 0.0), turnedTangent,
            LiberaRibbonSpareTangent(j, first, last, closed)));
    if (closed)
    {
        // The seam is the first point again (#186).
        float4 seam = LIBERA_LOAD(Points, last * 3u + 2u);
        LIBERA_STORE(Points, last * 3u + 2u, float4(seam.x, LIBERA_LOAD(Points, first * 3u + 2u).y, seam.z, seam.w));
    }
}
