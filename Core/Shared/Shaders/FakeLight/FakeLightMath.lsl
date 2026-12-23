// The numbers of a fake light: how much light arrives, and the colour the surface is guessed to have
// (docs/design/light-renderer.md sections 3 and 7.2). Compiled as C++ by liberafx_fake_light_tests.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// What arrives at `place` with `normal` from a light at `light` that reaches `radius`: Core's lightFalloff, and the light
// goes a quarter around the object, which suits effects and hides coarse normals.
float LiberaFakeLightArrives(float3 light, float radius, float3 place, float3 normal, float smallest)
{
    float3 way = light - place;
    float d = length(way);
    if (d >= radius) return 0.0;
    float part = d / radius;
    float edge = 1.0 - part * part * part * part;
    float near = max(d, smallest);
    float facing = d > 0.0001 ? dot(normal, way) / d : 1.0;
    return edge * edge / (near * near) * saturate((facing + 0.25) / 1.25);
}

// The hue of the picture before the light, with a fixed grey as brightness that gets weaker where it is almost black.
float3 LiberaFakeLightSurface(float3 picture)
{
    float3 c = max(picture, float3(0.0, 0.0, 0.0));
    float top = max(c.x, max(c.y, c.z));
    return (c + float3(0.004, 0.004, 0.004)) * (0.4 / (top + 0.004) * (0.2 + 0.8 * top / (top + 0.006)));
}
