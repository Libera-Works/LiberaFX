// How a lit Fluid 3D volume uses its light grid while it is drawn (docs/design/fluid-3d-light.md, #349). Plain functions of
// values, for the ray march of Fluid3DVolume.lsl and for every other draw that will read the grid.

// More light towards the viewer when looking into the light (cosine 1): 1 for through 0, and always 1 on average over all directions.
float LiberaFluid3DLightingPhase(float cosine, float through)
{
    float g = 0.35 * saturate(through);
    float base = max(1.0 + g * g - 2.0 * g * cosine, 0.0001);
    return (1.0 - g * g) / (base * sqrt(base));
}

// The part of the light that is left behind an optical depth. The second term stands for light that is thrown on by
// the smoke several times: it goes deeper, so thick smoke is dark but keeps its form.
float LiberaFluid3DLightingLeft(float depth, float shadow)
{
    float d = max(depth, 0.0) * shadow;
    return 0.75 * LiberaMathExp(-d) + 0.25 * LiberaMathExp(-0.2 * d);
}

// Light that smoke of the colour 1 sends to the viewer. grid: a LightGrid texel. sun: what a white matte surface facing the
// light would show; w the density of the shadow. ambient: the same for the light from all around. shadowColour: the part
// of the sun that every shadow keeps.
float3 LiberaFluid3DLightingAt(float4 grid, float phase, float4 sun, float3 ambient, float3 shadowColour)
{
    float left = LiberaFluid3DLightingLeft(grid.w, sun.w);
    float3 part = shadowColour + (float3(1.0, 1.0, 1.0) - shadowColour) * (left * phase);
    return sun.xyz * part + ambient + grid.xyz;
}
