// Draws a Fluid 3D domain (docs/design/fluid-3d.md §5). The vertex stage emits the 36
// vertices of the domain box; the pixel stage keeps only the box's far side (the ray's exit),
// so each covered pixel marches the camera ray through the box exactly once, also with the
// camera inside it. Output is premultiplied. Portable Libra shader source: see docs/design/shader-sdk.md.
LIBRA_DECLARATIONS

int3 LibraFluid3DVolumeSize()
{
    return int3(LIBRA_CONST(Grid).xyz);
}

uint LibraFluid3DVolumeIndex(int3 cell)
{
    int3 n = LibraFluid3DVolumeSize();
    int3 c = clamp(cell, int3(0, 0, 0), n - int3(1, 1, 1));
    return uint(c.x) + uint(n.x) * (uint(c.y) + uint(n.y) * uint(c.z));
}

uint LibraFluid3DVolumeHeatBase()
{
    int3 n = LibraFluid3DVolumeSize();
    return uint(n.x) * uint(n.y) * uint(n.z);
}

// Trilinear samples at a domain position (metres).
float4 LibraFluid3DVolumeSampleFields(float3 position)
{
    float3 p = clamp(position / LIBRA_CONST(Domain).xyz * LIBRA_CONST(Grid).xyz - float3(0.5, 0.5, 0.5),
        float3(0.0, 0.0, 0.0), LIBRA_CONST(Grid).xyz - float3(1.0, 1.0, 1.0));
    int3 lower = int3(floor(p));
    float3 f = p - float3(lower);
    float4 a = lerp(lerp(LIBRA_LOAD(Fields, LibraFluid3DVolumeIndex(lower)), LIBRA_LOAD(Fields, LibraFluid3DVolumeIndex(lower + int3(1, 0, 0))), f.x),
        lerp(LIBRA_LOAD(Fields, LibraFluid3DVolumeIndex(lower + int3(0, 1, 0))), LIBRA_LOAD(Fields, LibraFluid3DVolumeIndex(lower + int3(1, 1, 0))), f.x), f.y);
    float4 b = lerp(lerp(LIBRA_LOAD(Fields, LibraFluid3DVolumeIndex(lower + int3(0, 0, 1))), LIBRA_LOAD(Fields, LibraFluid3DVolumeIndex(lower + int3(1, 0, 1))), f.x),
        lerp(LIBRA_LOAD(Fields, LibraFluid3DVolumeIndex(lower + int3(0, 1, 1))), LIBRA_LOAD(Fields, LibraFluid3DVolumeIndex(lower + int3(1, 1, 1))), f.x), f.y);
    return lerp(a, b, f.z);
}

float4 LibraFluid3DVolumeSampleHeat(float3 position)
{
    float3 p = clamp(position / LIBRA_CONST(Domain).xyz * LIBRA_CONST(Grid).xyz - float3(0.5, 0.5, 0.5),
        float3(0.0, 0.0, 0.0), LIBRA_CONST(Grid).xyz - float3(1.0, 1.0, 1.0));
    int3 lower = int3(floor(p));
    float3 f = p - float3(lower);
    float4 a = lerp(lerp(LIBRA_LOAD(Fields, LibraFluid3DVolumeHeatBase() + LibraFluid3DVolumeIndex(lower)), LIBRA_LOAD(Fields, LibraFluid3DVolumeHeatBase() + LibraFluid3DVolumeIndex(lower + int3(1, 0, 0))), f.x),
        lerp(LIBRA_LOAD(Fields, LibraFluid3DVolumeHeatBase() + LibraFluid3DVolumeIndex(lower + int3(0, 1, 0))), LIBRA_LOAD(Fields, LibraFluid3DVolumeHeatBase() + LibraFluid3DVolumeIndex(lower + int3(1, 1, 0))), f.x), f.y);
    float4 b = lerp(lerp(LIBRA_LOAD(Fields, LibraFluid3DVolumeHeatBase() + LibraFluid3DVolumeIndex(lower + int3(0, 0, 1))), LIBRA_LOAD(Fields, LibraFluid3DVolumeHeatBase() + LibraFluid3DVolumeIndex(lower + int3(1, 0, 1))), f.x),
        lerp(LIBRA_LOAD(Fields, LibraFluid3DVolumeHeatBase() + LibraFluid3DVolumeIndex(lower + int3(0, 1, 1))), LIBRA_LOAD(Fields, LibraFluid3DVolumeHeatBase() + LibraFluid3DVolumeIndex(lower + int3(1, 1, 1))), f.x), f.y);
    return lerp(a, b, f.z);
}

// Ray against the box [0, Domain]: x entry, y exit (distances along the ray).
float2 LibraFluid3DVolumeBox(float3 origin, float3 direction)
{
    // Scalar conditions only: HLSL 2021 rejects a vector condition in ?:.
    float3 safe = float3(abs(direction.x) > 0.0000001 ? direction.x : 0.0000001,
        abs(direction.y) > 0.0000001 ? direction.y : 0.0000001,
        abs(direction.z) > 0.0000001 ? direction.z : 0.0000001);
    float3 inverse = float3(1.0, 1.0, 1.0) / safe;
    float3 a = (float3(0.0, 0.0, 0.0) - origin) * inverse;
    float3 b = (LIBRA_CONST(Domain).xyz - origin) * inverse;
    float3 near = min(a, b);
    float3 far = max(a, b);
    return float2(max(max(near.x, near.y), near.z), min(min(far.x, far.y), far.z));
}

// A warm emission ramp: dark red, orange, yellow, white.
float3 LibraFluid3DVolumeFire(float t)
{
    t = saturate(t);
    return float3(saturate(t * 3.0), saturate(t * 3.0 - 1.0), saturate(t * 3.0 - 2.0)) * (0.25 + 0.75 * t);
}

float3 LibraFluid3DVolumeNormal(float3 position, float h)
{
    float3 g = float3(
        LibraFluid3DVolumeSampleHeat(position + float3(h, 0.0, 0.0)).z - LibraFluid3DVolumeSampleHeat(position - float3(h, 0.0, 0.0)).z,
        LibraFluid3DVolumeSampleHeat(position + float3(0.0, h, 0.0)).z - LibraFluid3DVolumeSampleHeat(position - float3(0.0, h, 0.0)).z,
        LibraFluid3DVolumeSampleHeat(position + float3(0.0, 0.0, h)).z - LibraFluid3DVolumeSampleHeat(position - float3(0.0, 0.0, h)).z);
    float magnitude = length(g);
    return magnitude > 0.000001 ? -g / magnitude : float3(0.0, 1.0, 0.0);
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
    float3 domainPosition = unit * LIBRA_CONST(Domain).xyz;
    float3 host = LIBRA_TRANSFORM(DomainToHost, float4(domainPosition, 1.0)).xyz;
    o.position = LIBRA_TRANSFORM(ViewProjection, float4(host + LIBRA_CONST(PreViewTranslation).xyz, 1.0));
    o.domain = float4(domainPosition, 1.0);
    return o;
}

float4 VolumePixelMain(VolumeVaryings varyings)
{
    float3 origin = LIBRA_CONST(Camera).xyz;
    float3 toPixel = varyings.domain.xyz - origin;
    float distanceToPixel = length(toPixel);
    if (distanceToPixel <= 0.0000001) LIBRA_DISCARD;
    float3 direction = toPixel / distanceToPixel;
    float2 span = LibraFluid3DVolumeBox(origin, direction);
    float cellMin = min(min(LIBRA_CONST(Domain).x / LIBRA_CONST(Grid).x, LIBRA_CONST(Domain).y / LIBRA_CONST(Grid).y),
        LIBRA_CONST(Domain).z / LIBRA_CONST(Grid).z);
    // Only the far side shades: the near side of the box would march the same ray twice.
    if (abs(distanceToPixel - span.y) > cellMin * 0.5) LIBRA_DISCARD;
    float start = max(span.x, 0.0);
    float finish = span.y;
    if (finish <= start) LIBRA_DISCARD;
    float maximumSteps = max(LIBRA_CONST(Grid).w, 8.0);
    float stepLength = max(cellMin * 0.75, (finish - start) / maximumSteps);
    uint model = uint(LIBRA_CONST(Look).x + 0.5);
    float3 light = normalize(LIBRA_CONST(Light).xyz + float3(0.0, 0.000001, 0.0));
    float3 accumulated = float3(0.0, 0.0, 0.0);
    float alpha = 0.0;
    float previousFraction = 0.0;
    float previousT = start;
    LIBRA_LOOP for (int stepIndex = 0; stepIndex < 512; ++stepIndex)
    {
        float t = start + (float(stepIndex) + 0.5) * stepLength;
        if (t > finish || float(stepIndex) >= maximumSteps || alpha > 0.995) break;
        float3 position = origin + direction * t;
        if (model == 2u)
        {
            float fraction = LibraFluid3DVolumeSampleHeat(position).z;
            if (fraction >= 0.5)
            {
                // Refine the crossing between the previous and this sample.
                float lowT = stepIndex == 0 ? start : previousT;
                float highT = t;
                float lowFraction = stepIndex == 0 ? 0.0 : previousFraction;
                LIBRA_UNROLL for (int refine = 0; refine < 4; ++refine)
                {
                    float midT = 0.5 * (lowT + highT);
                    float midFraction = LibraFluid3DVolumeSampleHeat(origin + direction * midT).z;
                    if (midFraction >= 0.5) highT = midT;
                    else
                    {
                        lowT = midT;
                        lowFraction = midFraction;
                    }
                }
                float3 surface = origin + direction * highT;
                float3 normal = LibraFluid3DVolumeNormal(surface, cellMin);
                float facing = saturate(dot(normal, -direction));
                float fresnel = 0.04 + 0.96 * pow(1.0 - facing, 5.0);
                float diffuse = 0.35 + 0.65 * saturate(dot(normal, light));
                float3 halfway = normalize(light - direction);
                float highlight = pow(saturate(dot(normal, halfway)), 64.0);
                float speed = length(LibraFluid3DVolumeSampleFields(surface).xyz);
                float foam = saturate(speed * 0.25 * LIBRA_CONST(Look).w);
                // Depth below the surface darkens the water towards its tint.
                float3 water = LIBRA_CONST(Color).rgb * diffuse;
                float3 colour = lerp(water, float3(0.8, 0.9, 1.0), fresnel) + highlight + foam * float3(0.9, 0.95, 1.0);
                float opacity = saturate(LIBRA_CONST(Color).a * (0.65 + 0.35 * fresnel) + foam * 0.5);
                accumulated = colour * opacity;
                alpha = opacity;
                break;
            }
            previousFraction = fraction;
            previousT = t;
            continue;
        }
        float4 heat = LibraFluid3DVolumeSampleHeat(position);
        float density = model == 1u ? heat.y : LibraFluid3DVolumeSampleFields(position).w;
        float sigma = max(density, 0.0) * LIBRA_CONST(Domain).w;
        float stepAlpha = 1.0 - exp(-sigma * stepLength);
        float3 colour = LIBRA_CONST(Color).rgb * (0.55 + 0.45 * saturate(light.y * 0.5 + 0.5));
        if (model == 1u)
        {
            // Smoke from combustion is grey; temperature emits.
            colour = float3(0.18, 0.17, 0.16);
            float glow = saturate(heat.x / max(LIBRA_CONST(Look).y, 0.0001));
            accumulated += (1.0 - alpha) * LibraFluid3DVolumeFire(glow) * LIBRA_CONST(Color).rgb * 2.0 *
                LIBRA_CONST(Look).z * glow * stepLength / max(cellMin, 0.000001) * 0.1;
        }
        accumulated += (1.0 - alpha) * stepAlpha * colour;
        alpha += (1.0 - alpha) * stepAlpha;
    }
    if (alpha <= 0.0001 && max(max(accumulated.x, accumulated.y), accumulated.z) <= 0.0001) LIBRA_DISCARD;
    return float4(accumulated, saturate(alpha * (model == 2u ? 1.0 : LIBRA_CONST(Color).a)));
}
