// The light of one Light Renderer that arrives at a position of a Fluid 3D (docs/design/fluid-3d-light.md section 9, #349). Metres
// along the axes of the box. The falloff is Core's lightFalloff (LbLights.h); nearer than `nearest` the light counts as from there,
// as it can stand in the middle of a cell. No shadow and the same from every side: the grid keeps no direction.
float3 LiberaFluid3DLightPoint(float3 position, float4 place, float3 colour, float nearest)
{
    float3 way = place.xyz - position;
    float squared = dot(way, way);
    float part = squared / max(place.w * place.w, 0.000001);
    float edge = max(1.0 - part * part, 0.0);
    return colour * (edge * edge / max(squared, nearest * nearest));
}
