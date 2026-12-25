// Fluid 2D surface shading. Inputs are what the Render passes of the Fluid2D module wrote:
// dye = RenderDye / RenderColor (premultiplied), field = RenderFields (xy velocity, z density
// or water depth, w temperature). The result is premultiplied colour.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// Water height slope (d depth / d metre) from the depths one texel left, right, below and above.
float2 LiberaFluid2DSlope(float left, float right, float down, float up, float2 texel, float2 domain)
{
    return float2((right - left) / max(2.0 * texel.x * domain.x, 0.000001), (up - down) / max(2.0 * texel.y * domain.y, 0.000001));
}

// Toward the light, in effect axes (X right, Y up, Z forward). Every engine turns it with the axes of its host, so that the
// highlight lies at the same place of the water; the matrix of the plane and the owner's turn do not move the light.
float3 LiberaFluid2DLight()
{
    return normalize(float3(0.3, 0.8, 0.5));
}

// model: 0 smoke, 1 side-view water, 2 shallow water, 3 combustion. normal, view and
// lightDirection are unit vectors in one space (view points from the surface to the camera).
float4 LiberaFluid2DShade(float4 dye, float4 field, uint model, float ignition, float3 normal, float3 view, float3 lightDirection)
{
    if (model == 0u) return dye;
    if (model == 3u)
    {
        float heat = max(field.w - ignition, 0.0);
        float3 fire = saturate(float3(heat * 2.0, heat * 0.7, heat * 0.2));
        return float4((float3(0.08, 0.08, 0.09) + fire * (1.0 + min(heat, 8.0))) * dye.w, dye.w);
    }
    float fresnel = 0.02 + 0.98 * LiberaMathPow(1.0 - saturate(abs(dot(view, normal))), 5.0);
    float3 tint = dye.xyz / max(dye.w, 0.000001);
    float light = 0.45 + 0.55 * saturate(dot(normal, lightDirection));
    float3 water = lerp(tint * light, float3(0.45, 0.65, 0.85), fresnel);
    float edge = model == 1u ? saturate(fwidth(field.z) * 4.0) : saturate(length(ddx(normal)) + length(ddy(normal)));
    float foam = saturate(edge * (0.3 + length(field.xy) * 0.2));
    water = lerp(water, float3(0.9, 0.96, 1.0), foam);
    float3 halfVector = normalize(view + lightDirection);
    water += LiberaMathPow(saturate(dot(normal, halfVector)), 48.0) * 0.5;
    return float4(water * dye.w, dye.w);
}
