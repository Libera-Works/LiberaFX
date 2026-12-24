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

// The sky that water mirrors, by direction (domain axes, y up): blue above, whitish at the horizon, dark below.
float3 LiberaFluid3DVolumeSky(float3 direction)
{
    float3 above = lerp(float3(0.75, 0.87, 0.98), float3(0.12, 0.3, 0.6), saturate(direction.y * 1.4));
    return lerp(above, float3(0.16, 0.24, 0.3), saturate(-direction.y * 3.0));
}

// Water along a ray, front to back: premultiplied colour, cover w. One walk through the box finds every surface. Where the ray enters water it sees a
// mirror of the sky, the sun and foam; inside, light is lost per channel by the length walked, so thin water is clear and deep water dark. What is
// left goes on to the next surface: a stream shows the pool behind it. `outside`: the camera is not in the box.
float4 LiberaFluid3DVolumeWater(float3 origin, float3 direction, float2 span, float stepLength, float steps, float3 light, float cell, bool outside)
{
    // Per metre: the channels that Color lacks are absorbed, and a little of all is scattered back.
    float scatter = 0.8;
    float3 tint = clamp(LIBERA_CONST(Color).rgb, float3(0.03, 0.03, 0.03), float3(0.97, 0.97, 0.97));
    float3 loss = (scatter - float3(LiberaMathLog(tint.x), LiberaMathLog(tint.y), LiberaMathLog(tint.z))) * LIBERA_CONST(Color).a;
    float3 deep = float3(1.0, 1.0, 1.0) * (scatter * LIBERA_CONST(Color).a) / max(loss, float3(0.0001, 0.0001, 0.0001)) * lerp(float3(1.0, 1.0, 1.0), tint, 0.6);
    float3 colour = float3(0.0, 0.0, 0.0);
    float3 left = float3(1.0, 1.0, 1.0);
    bool wet = false;
    float lit = 0.4;
    // The ray stays straight, so that it meets what is behind; the way to the same depth is as short as that of light bent by level water.
    float bent = max(abs(direction.y) / sqrt(1.0 - 0.5625 * (1.0 - direction.y * direction.y)), 0.35);
    float thickness = 0.0;
    float t = span.x;
    float width = 0.0; // the first step only looks at the start
    int surfaces = 0;
    bool under = false;
    float dryFrom = t - 1000.0;
    float had = 0.0;     // the water fraction at the step before
    float entry = 0.0;   // the height at which the ray went into the water
    float slant = 0.0;   // how far the surface there turns away from the eye
    LIBERA_LOOP for (int stepIndex = 0; stepIndex < 520; ++stepIndex)
    {
        float next = min(t + width, span.y);
        bool last = next >= span.y || float(stepIndex) >= steps + 7.0;
        float fraction = LiberaFluid3DVolumeSampleHeat(origin + direction * next).z;
        bool crossed = (fraction >= 0.5) != wet;
        if (crossed && stepIndex > 0)
        {
            // The fraction is nearly a straight line between two steps: two reads find the surface.
            float before = t;
            float low = had;
            float high = fraction;
            LIBERA_UNROLL for (int refine = 0; refine < 2; ++refine)
            {
                float middle = lerp(before, next, clamp((0.5 - low) / (abs(high - low) > 0.0001 ? high - low : 0.0001), 0.05, 0.95));
                float there = LiberaFluid3DVolumeSampleHeat(origin + direction * middle).z;
                if ((there >= 0.5) != wet) { next = middle; high = there; }
                else { before = middle; low = there; }
            }
        }
        had = fraction;
        if (wet) thickness += next - t;
        t = next;
        bool below = under;
        if (wet && (crossed || last))
        {
            if (!crossed)
            {
                // The ground behind is lit through the water above it.
                float3 ground = origin + direction * t;
                if (under)
                {
                    float rise = 0.25 * (LIBERA_CONST(Domain).y - ground.y);
                    thickness += 0.5 * rise * (saturate(LiberaFluid3DVolumeSampleHeat(ground + float3(0.0, 0.5 * rise, 0.0)).z) +
                        saturate(LiberaFluid3DVolumeSampleHeat(ground + float3(0.0, 1.5 * rise, 0.0)).z));
                }
                else thickness += 0.5 * max(entry - ground.y, 0.0);
            }
            thickness *= under ? 1.0 : lerp(1.0, bent, saturate(thickness / (16.0 * cell)));
            under = false;
            float3 through = float3(LiberaMathExp(-loss.x * thickness), LiberaMathExp(-loss.y * thickness), LiberaMathExp(-loss.z * thickness));
            // A thin sheet is lit through the side that is seen. Deep water is lit from above, also behind the wall of a stream.
            float inner = lerp(lit, 0.15 + 0.4 * saturate(light.y), saturate(thickness / (16.0 * cell)));
            colour += left * deep * inner * (float3(1.0, 1.0, 1.0) - through);
            left *= through;
            if (crossed)
            {
                // The rim of a thin stream or a drop bends the light far to the side: it shows its darker surroundings, not what is behind.
                // Level water seen from the side has a long way through it there, a rim a short one.
                float rim = 0.95 * saturate(2.2 * slant - 0.1) * saturate(1.5 - thickness / (6.0 * cell));
                colour += left * rim * 0.12 * LiberaFluid3DVolumeSky(direction);
                left *= 1.0 - rim;
            }
            thickness = 0.0;
        }
        if (crossed && (wet ? below : surfaces < 3))
        {
            surfaces += 1;
            float3 surface = origin + direction * t;
            // A ray that starts under water crosses no surface: it sees the cut that the box makes. In full water the gradient is only
            // noise, so the cut has the normal of its face, and faces a camera that is in the water.
            bool cut = stepIndex == 0;
            under = cut && !wet;
            float3 normal = -direction;
            if (!cut) normal = LiberaFluid3DVolumeNormal(surface, cell);
            else if (outside) normal = LiberaFluid3DVolumeFaceNormal(surface);
            // A gap of air that the grid can hardly hold counts little, or a stream would show a hard edge where it joins the pool.
            float strength = wet ? 0.5 : saturate((t - dryFrom) / (4.0 * cell));
            if (!wet) lit = lerp(lit, cut ? 0.4 : 0.15 + 0.4 * saturate(dot(normal, light)), strength);
            if (wet) normal = -normal;
            float facing = saturate(dot(normal, -direction));
            slant = cut || wet ? 0.0 : 1.0 - facing;
            entry = surface.y;
            float mirror = strength * (0.02 + 0.98 * LiberaMathPow(1.0 - facing, 4.0));
            float3 reflected = direction + 2.0 * facing * normal;
            colour += left * mirror * LiberaFluid3DVolumeSky(reflected);
            if (!cut)
            {
                float sun = saturate(dot(reflected, light));
                colour += left * strength * (LiberaMathPow(sun, 800.0) * 8.0 + LiberaMathPow(sun, 40.0) * 0.2);
            }
            left *= 1.0 - mirror;
            if (!cut && !wet)
            {
                // Foam where the water shears: a stream that falls as one is clear, however fast it is.
                float shear = length(LiberaFluid3DVolumeSampleFields(surface).xyz - LiberaFluid3DVolumeSampleFields(surface - normal * (3.0 * cell)).xyz);
                float foam = 0.7 * strength * saturate((shear - 0.5) * 0.4 * LIBERA_CONST(Look).w);
                colour += left * foam * float3(0.9, 0.95, 1.0);
                left *= 1.0 - foam;
            }
        }
        if (crossed)
        {
            if (wet) dryFrom = t;
            wet = !wet;
        }
        if (last || max(max(left.x, left.y), left.z) < 0.02) break;
        // Short steps in air and in thin water, so that a stream is not stepped over; longer ones deep inside and in the gap behind.
        width = stepLength * (wet ? clamp(thickness / (3.0 * cell), 1.0, 5.0) : (surfaces > 0 ? 1.5 : 1.0));
    }
    // One cover for the three channels: the colour of what shines through is made up for as if a grey ground were behind.
    float kept = dot(left, float3(0.3, 0.59, 0.11));
    colour = max(colour + 0.15 * (left - kept), float3(0.0, 0.0, 0.0));
    return float4(colour, 1.0 - kept);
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
    if (model == 2u)
    {
        float4 water = LiberaFluid3DVolumeWater(origin, direction, float2(start, finish), stepLength, maximumSteps, light, cellMin, span.x > 0.0);
        accumulated = water.xyz;
        alpha = water.w;
    }
    else LIBERA_LOOP for (int stepIndex = 0; stepIndex < 512; ++stepIndex)
    {
        float t = start + (float(stepIndex) + 0.5) * stepLength;
        if (t > finish || float(stepIndex) >= maximumSteps || alpha > 0.995) break;
        float3 position = origin + direction * t;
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
