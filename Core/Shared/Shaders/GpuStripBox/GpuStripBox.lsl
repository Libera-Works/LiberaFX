// The box of the strips that a GPU ribbon drew, in the space of its Bounds (#413). Runs only while an editor's preview asks for it.
// A strip is as wide as its points and lies across its direction, so on an axis it reaches less the more it runs along that axis.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

float LiberaStripBoxAxis(uint axis, float3 position)
{
    float4 row = LIBERA_CONST(ToBox)[axis];
    return dot(row.xyz, position) + row.w;
}

LIBERA_KERNELS

void MeasureMain(uint3 id)
{
    if (id.x >= min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity))) return;
    uint a = LIBERA_LOAD(Segments, id.x);
    if (a == 0xffffffffu) return; // a segment the Filter dropped
    float4 pointA = LIBERA_LOAD(Points, a * 3u);
    float4 pointB = LIBERA_LOAD(Points, (a + 1u) * 3u);
    float3 from = float3(LiberaStripBoxAxis(0u, pointA.xyz), LiberaStripBoxAxis(1u, pointA.xyz), LiberaStripBoxAxis(2u, pointA.xyz));
    float3 to = float3(LiberaStripBoxAxis(0u, pointB.xyz), LiberaStripBoxAxis(1u, pointB.xyz), LiberaStripBoxAxis(2u, pointB.xyz));
    float along = length(to - from);
    float widest = max(abs(pointA.w), abs(pointB.w)) * LIBERA_CONST(HalfWidth);
    if (!LiberaSpanFinite(along) || !LiberaSpanFinite(widest) || !(along > 0.000001) || widest == 0.0) return; // nothing is drawn
    float3 direction = (to - from) / along;
    float3 across = float3(sqrt(max(0.0, 1.0 - direction.x * direction.x)), sqrt(max(0.0, 1.0 - direction.y * direction.y)),
        sqrt(max(0.0, 1.0 - direction.z * direction.z))) * LIBERA_CONST(HalfWidth);
    float3 low = min(from - across * abs(pointA.w), to - across * abs(pointB.w));
    float3 high = max(from + across * abs(pointA.w), to + across * abs(pointB.w));
    LiberaDrawnAdd(0u, float2(low.x, high.x));
    LiberaDrawnAdd(1u, float2(low.y, high.y));
    LiberaDrawnAdd(2u, float2(low.z, high.z));
}
