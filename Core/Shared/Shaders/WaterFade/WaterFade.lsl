// How much of a particle is left behind the water of a Fluid 3D (#470, docs/design/fluid-3d.md). The water is drawn before every translucent
// thing, so a particle in it or behind it fades by the water that lies in front of it. One rule for every engine.
// Portable Libera shader source: see docs/design/shader-sdk.md.
// water: where the first body of water on the pixel's ray begins (x) and ends (y); depth: where the particle is. All are distances along the
// view axis in host units. slant: the length of the ray for one unit of depth. metres: one host unit in metres.
float LiberaWaterFade(float2 water, float depth, float slant, float metres)
{
    // 9 cm of water take half. The first 3 cm do not count: spray and foam lie on the surface, which the grid knows only roughly.
    float through = (min(depth, water.y) - water.x) * slant * metres - 0.03;
    // Within 0.003 of exp(-8 t). Shared shaders do not call exp, and a material may already hold LiberaMath.
    float t = clamp(through, 0.0, 4.0);
    float root = 1.0 + t * (1.96 + 2.6 * t);
    float square = root * root;
    return 1.0 / (square * square);
}
