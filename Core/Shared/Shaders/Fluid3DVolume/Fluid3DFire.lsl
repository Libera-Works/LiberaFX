// The colour of fire by its heat, for the draw of a Fluid 3D and for its light grid (docs/design/fluid-3d.md, fluid-3d-light.md).

// A warm emission ramp: dark red, orange, yellow, white.
float3 LiberaFluid3DVolumeFire(float t)
{
    t = saturate(t);
    return float3(saturate(t * 3.0), saturate(t * 3.0 - 1.0), saturate(t * 3.0 - 2.0)) * (0.25 + 0.75 * t);
}
