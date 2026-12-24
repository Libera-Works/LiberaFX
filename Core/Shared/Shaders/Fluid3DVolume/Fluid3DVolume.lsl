// Draws a Fluid 3D domain (docs/design/fluid-3d.md §5). The vertex stage emits the 36
// vertices of the domain box; the pixel stage keeps only the box's far side (the ray's exit),
// so each covered pixel marches the camera ray through the box exactly once, also with the
// camera inside it. Output is premultiplied. The fields come from two 3D textures (§5.1). Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// The texture coordinate of a domain position (metres), clamped to the outer cell centres like the
// simulation's own cell-centred trilinear reads (no wrap, no fade at the box faces).
float3 LiberaFluid3DVolumeUvw(float3 position)
{
    float3 grid = max(LIBERA_CONST(Grid).xyz, float3(1.0, 1.0, 1.0));
    float3 p = clamp(position / LIBERA_CONST(Domain).xyz * grid - float3(0.5, 0.5, 0.5), float3(0.0, 0.0, 0.0), grid - float3(1.0, 1.0, 1.0));
    return (p + float3(0.5, 0.5, 0.5)) / grid;
}

// Hardware trilinear samples at a domain position (metres): velocity xyz, density w.
float4 LiberaFluid3DVolumeSampleFields(float3 position)
{
    return LIBERA_SAMPLE_LEVEL(Fields, LiberaFluid3DVolumeUvw(position), 0.0);
}

// Temperature x, smoke y, water fraction z.
float4 LiberaFluid3DVolumeSampleHeat(float3 position)
{
    return LIBERA_SAMPLE_LEVEL(Heat, LiberaFluid3DVolumeUvw(position), 0.0);
}

// Ray against the box [0, Domain]: x entry, y exit (distances along the ray).
float2 LiberaFluid3DVolumeBox(float3 origin, float3 direction)
{
    // Scalar conditions only: HLSL 2021 rejects a vector condition in ?:.
    float3 safe = float3(abs(direction.x) > 0.0000001 ? direction.x : 0.0000001,
        abs(direction.y) > 0.0000001 ? direction.y : 0.0000001,
        abs(direction.z) > 0.0000001 ? direction.z : 0.0000001);
    float3 inverse = float3(1.0, 1.0, 1.0) / safe;
    float3 a = (float3(0.0, 0.0, 0.0) - origin) * inverse;
    float3 b = (LIBERA_CONST(Domain).xyz - origin) * inverse;
    float3 near = min(a, b);
    float3 far = max(a, b);
    return float2(max(max(near.x, near.y), near.z), min(min(far.x, far.y), far.z));
}

float3 LiberaFluid3DVolumeNormal(float3 position, float h)
{
    float3 g = float3(
        LiberaFluid3DVolumeSampleHeat(position + float3(h, 0.0, 0.0)).z - LiberaFluid3DVolumeSampleHeat(position - float3(h, 0.0, 0.0)).z,
        LiberaFluid3DVolumeSampleHeat(position + float3(0.0, h, 0.0)).z - LiberaFluid3DVolumeSampleHeat(position - float3(0.0, h, 0.0)).z,
        LiberaFluid3DVolumeSampleHeat(position + float3(0.0, 0.0, h)).z - LiberaFluid3DVolumeSampleHeat(position - float3(0.0, 0.0, h)).z);
    float magnitude = length(g);
    return magnitude > 0.000001 ? -g / magnitude : float3(0.0, 1.0, 0.0);
}

// The outward normal of the face of the box that a position lies on.
float3 LiberaFluid3DVolumeFaceNormal(float3 position)
{
    float3 side = position / LIBERA_CONST(Domain).xyz * 2.0 - 1.0;
    float3 size = abs(side);
    if (size.x >= size.y && size.x >= size.z) return float3(side.x < 0.0 ? -1.0 : 1.0, 0.0, 0.0);
    if (size.y >= size.z) return float3(0.0, side.y < 0.0 ? -1.0 : 1.0, 0.0);
    return float3(0.0, 0.0, side.z < 0.0 ? -1.0 : 1.0);
}

VolumeVaryings VolumeVertexMain(uint vertexId)
{
    VolumeVaryings o;
    uint face = (vertexId / 6u) % 6u;
    uint corner = vertexId % 6u;
    // Two triangles per face: (0,0) (1,0) (0,1) / (0,1) (1,0) (1,1).
    float u = (corner == 1u || corner == 4u || corner == 5u) ? 1.0 : 0.0;
    float v = (corner == 2u || corner == 3u || corner == 5u) ? 1.0 : 0.0;
    float side = float(face % 2u);
    uint axis = face / 2u;
    float3 unit = axis == 0u ? float3(side, u, v) : (axis == 1u ? float3(u, side, v) : float3(u, v, side));
    float3 domainPosition = unit * LIBERA_CONST(Domain).xyz;
    float3 host = LIBERA_TRANSFORM(DomainToHost, float4(domainPosition, 1.0)).xyz;
    o.position = LIBERA_TRANSFORM(ViewProjection, float4(host + LIBERA_CONST(PreViewTranslation).xyz, 1.0));
    o.domain = float4(domainPosition, 1.0);
    return o;
}

float4 VolumePixelMain(VolumeVaryings varyings)
{
    // Camera.w 1: a camera position (perspective); 0: the direction toward the viewer (orthographic): the rays are parallel,
    // so each starts outside the box, straight behind its own pixel.
    float3 origin = LIBERA_CONST(Camera).xyz;
    if (LIBERA_CONST(Camera).w < 0.5) origin = varyings.domain.xyz + normalize(origin) * (2.0 * length(LIBERA_CONST(Domain).xyz));
    float3 toPixel = varyings.domain.xyz - origin;
    float distanceToPixel = length(toPixel);
    if (distanceToPixel <= 0.0000001) LIBERA_DISCARD;
    float3 direction = toPixel / distanceToPixel;
    float2 span = LiberaFluid3DVolumeBox(origin, direction);
    float cellMin = min(min(LIBERA_CONST(Domain).x / LIBERA_CONST(Grid).x, LIBERA_CONST(Domain).y / LIBERA_CONST(Grid).y),
        LIBERA_CONST(Domain).z / LIBERA_CONST(Grid).z);
    // Only the far side shades: the near side of the box would march the same ray twice.
    if (abs(distanceToPixel - span.y) > cellMin * 0.5) LIBERA_DISCARD;
    float start = max(span.x, 0.0);
    float finish = span.y;
    if (finish <= start) LIBERA_DISCARD;
    float maximumSteps = max(LIBERA_CONST(Grid).w, 8.0);
    float stepLength = max(cellMin * 0.75, (finish - start) / maximumSteps);
    uint model = uint(LIBERA_CONST(Look).x + 0.5);
    float3 light = normalize(LIBERA_CONST(Light).xyz + float3(0.0, 0.000001, 0.0));
    float3 accumulated = float3(0.0, 0.0, 0.0);
    float alpha = 0.0;
    float previousFraction = 0.0;
    float previousT = start;
    LIBERA_LOOP for (int stepIndex = 0; stepIndex < 512; ++stepIndex)
    {
        float t = start + (float(stepIndex) + 0.5) * stepLength;
        if (t > finish || float(stepIndex) >= maximumSteps || alpha > 0.995) break;
        float3 position = origin + direction * t;
        if (model == 2u)
        {
            float fraction = LiberaFluid3DVolumeSampleHeat(position).z;
            if (fraction >= 0.5)
            {
                // Refine the crossing between the previous and this sample.
                float lowT = stepIndex == 0 ? start : previousT;
                float highT = t;
                float lowFraction = stepIndex == 0 ? 0.0 : previousFraction;
                LIBERA_UNROLL for (int refine = 0; refine < 4; ++refine)
                {
                    float midT = 0.5 * (lowT + highT);
                    float midFraction = LiberaFluid3DVolumeSampleHeat(origin + direction * midT).z;
                    if (midFraction >= 0.5) highT = midT;
                    else
                    {
                        lowT = midT;
                        lowFraction = midFraction;
                    }
                }
                float3 surface = origin + direction * highT;
                float3 normal = LiberaFluid3DVolumeNormal(surface, cellMin);
                // A ray that comes in under water crosses no surface: it sees the cut that the box makes. In full water the
                // gradient is only noise, so the cut has the normal of its face, and faces a camera that is in the water.
                bool cut = stepIndex == 0 && LiberaFluid3DVolumeSampleHeat(origin + direction * start).z >= 0.5;
                if (cut)
                    normal = span.x > 0.0 ? LiberaFluid3DVolumeFaceNormal(origin + direction * start) : -direction;
                float facing = saturate(dot(normal, -direction));
                float fresnel = 0.04 + 0.96 * LiberaMathPow(1.0 - facing, 5.0);
                float diffuse = 0.35 + 0.65 * saturate(dot(normal, light));
                float3 halfway = light - direction;
                halfway = halfway / max(length(halfway), 0.000001); // zero when one looks exactly along the light
                float highlight = LiberaMathPow(saturate(dot(normal, halfway)), 64.0);
                float speed = length(LiberaFluid3DVolumeSampleFields(surface).xyz);
                float foam = cut ? 0.0 : saturate(speed * 0.25 * LIBERA_CONST(Look).w); // foam floats: there is none inside the water
                // Depth below the surface darkens the water towards its tint.
                float3 water = LIBERA_CONST(Color).rgb * diffuse;
                float3 colour = lerp(water, float3(0.8, 0.9, 1.0), fresnel) + highlight + foam * float3(0.9, 0.95, 1.0);
                float opacity = saturate(LIBERA_CONST(Color).a * (0.65 + 0.35 * fresnel) + foam * 0.5);
                accumulated = colour * opacity;
                alpha = opacity;
                break;
            }
            previousFraction = fraction;
            previousT = t;
            continue;
        }
        float4 heat = LiberaFluid3DVolumeSampleHeat(position);
        float density = model == 1u ? heat.y : LiberaFluid3DVolumeSampleFields(position).w;
        float sigma = max(density, 0.0) * LIBERA_CONST(Domain).w;
        float stepAlpha = 1.0 - LiberaMathExp(-sigma * stepLength);
        float3 colour = LIBERA_CONST(Color).rgb * (0.55 + 0.45 * saturate(light.y * 0.5 + 0.5));
        if (model == 1u)
        {
            // Smoke from combustion is grey; temperature emits.
            colour = float3(0.18, 0.17, 0.16);
            float glow = saturate(heat.x / max(LIBERA_CONST(Look).y, 0.0001));
            accumulated += (1.0 - alpha) * LiberaFluid3DVolumeFire(glow) * LIBERA_CONST(Color).rgb * 2.0 *
                LIBERA_CONST(Look).z * glow * stepLength / max(cellMin, 0.000001) * 0.1;
        }
        LIBERA_INSERT(stepLight)
        accumulated += (1.0 - alpha) * stepAlpha * colour;
        alpha += (1.0 - alpha) * stepAlpha;
    }
    if (alpha <= 0.0001 && max(max(accumulated.x, accumulated.y), accumulated.z) <= 0.0001) LIBERA_DISCARD;
    // The opacity fades light and cover alike, as the output is premultiplied. Water has it in its surface already.
    float opacity = model == 2u ? 1.0 : LIBERA_CONST(Color).a;
    LIBERA_INSERT(result)
}
