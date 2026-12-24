// Where the water of a Fluid 3D begins and ends on the ray of each pixel (#470, docs/design/fluid-3d.md). The particles of the same effect are
// drawn after the water and fade by the water in front of them. Portable Libera shader source: see docs/design/shader-sdk.md.

// Where the first body of water on the ray begins and ends, in domain metres along it. y < x: there is none.
float2 LiberaFluid3DVolumeBody(float3 origin, float3 direction, float2 span, float stepLength, float steps)
{
    float2 body = float2(1.0, 0.0);
    float before = span.x;
    float had = LiberaFluid3DVolumeSampleHeat(origin + direction * before).z;
    bool wet = had >= 0.5;
    if (wet) body = float2(before, span.y);
    LIBERA_LOOP for (int stepIndex = 0; stepIndex < 520; ++stepIndex)
    {
        float next = min(before + stepLength, span.y);
        float fraction = LiberaFluid3DVolumeSampleHeat(origin + direction * next).z;
        if ((fraction >= 0.5) != wet)
        {
            float slope = fraction - had;
            float surface = lerp(before, next, saturate((0.5 - had) / (abs(slope) > 0.0001 ? slope : 0.0001)));
            if (wet) { body.y = surface; break; }
            body = float2(surface, span.y);
            wet = true;
        }
        had = fraction;
        before = next;
        if (next >= span.y || float(stepIndex) >= steps) break;
    }
    return body;
}

ExtentVaryings ExtentVertexMain(uint vertexId)
{
    ExtentVaryings o;
    float3 domainPosition = LiberaFluid3DVolumeCorner(vertexId);
    o.position = LiberaFluid3DVolumeClip(domainPosition);
    o.domain = float4(domainPosition, 1.0);
    return o;
}

float4 ExtentPixelMain(ExtentVaryings varyings)
{
    // The same ray as the draw of the volume.
    float3 origin = LIBERA_CONST(Camera).xyz;
    if (LIBERA_CONST(Camera).w < 0.5) origin = varyings.domain.xyz + normalize(origin) * (2.0 * length(LIBERA_CONST(Domain).xyz));
    float3 toPixel = varyings.domain.xyz - origin;
    float distanceToPixel = length(toPixel);
    if (distanceToPixel <= 0.0000001) LIBERA_DISCARD;
    float3 direction = toPixel / distanceToPixel;
    float2 span = LiberaFluid3DVolumeBox(origin, direction);
    float3 cells = LIBERA_CONST(Domain).xyz / LIBERA_CONST(Grid).xyz;
    float cellMin = min(min(cells.x, cells.y), cells.z);
    if (abs(distanceToPixel - span.y) > cellMin * 0.5) LIBERA_DISCARD;
    span = float2(max(span.x, 0.0), span.y);
    if (span.y <= span.x) LIBERA_DISCARD;
    float maximumSteps = max(LIBERA_CONST(Grid).w, 8.0);
    float2 body = LiberaFluid3DVolumeBody(origin, direction, span, max(cellMin * 0.75, (span.y - span.x) / maximumSteps), maximumSteps);
    if (body.y <= body.x) LIBERA_DISCARD;
    // As distances along the view axis: the particles know theirs in every engine, also under an orthographic camera.
    float from = dot(LIBERA_CONST(Forward).xyz, origin) + LIBERA_CONST(Forward).w;
    float along = dot(LIBERA_CONST(Forward).xyz, direction);
    return float4(max(from + body.x * along, 0.0), max(from + body.y * along, 0.0), 0.0, 0.0);
}
