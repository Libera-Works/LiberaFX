// #149, #409: what a ribbon Render Graph reads as a strip point's Age and Life. Age is the distance along the strip from
// its newest (last) point and Life the strip's length, so Normalized Age runs 0 (newest) .. 1 (oldest); a strip without
// length uses the point's place (life 1). The CPU twin is ribbon_adapter::Geometry::evaluateRenderGraph.
// Portable Libera shader source: see docs/design/shader-sdk.md.

float LiberaRibbonLink(uint k)
{
    return distance(LIBERA_LOAD(Points, (k - 1u) * 3u).xyz, LIBERA_LOAD(Points, k * 3u).xyz);
}

// Walks the strip [first, last] twice on one thread and puts each point's Age and Life into the first two floats of its
// Outputs row (stride floats a point), where the point's own thread reads them before it writes its outputs. A walk by
// every point would cost the square of the strip's length. #186: a ring's seam (its last point) is its first point again.
void LiberaRibbonStoreLengths(uint first, uint last, bool closed, uint stride)
{
    float total = 0.0;
    LIBERA_LOOP for (uint k = first + 1u; k <= last; ++k) total += LiberaRibbonLink(k);
    float life = total > 0.0 ? total : 1.0;
    float before = 0.0;
    LIBERA_LOOP for (uint i = first; i <= last; ++i)
    {
        if (i > first) before += LiberaRibbonLink(i);
        float age = total > 0.0 ? total - before : (last > first ? 1.0 - float(i - first) / float(last - first) : 0.0);
        LIBERA_STORE(Outputs, i * stride, age);
        LIBERA_STORE(Outputs, i * stride + 1u, life);
    }
    if (closed && last > first) LIBERA_STORE(Outputs, last * stride, LIBERA_LOAD(Outputs, first * stride));
}
