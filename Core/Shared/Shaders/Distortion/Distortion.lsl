// Distortion: the shock-wave ring of builtin:distortion-ring (a Procedural Material operation, imported by the
// Procedural module) and the screen offset of one fragment of a distortion quad.
// Portable Libera shader source: see docs/design/shader-sdk.md and docs/design/post-process.md section 1.4.

// A unit 2D direction, or the fallback when the projected axis has (almost) no length on screen
// (a quad seen edge-on).
float2 LiberaDistortionAxis(float2 axis, float2 fallback)
{
    float len = length(axis);
    return len > 0.000001 ? axis / len : fallback;
}

// The shock-wave ring at one quad UV (0..1, top-left origin): the offset direction and amount in the quad's
// Right / Up basis (x along Right, y along Up), pushing outwards from the quad centre with a smooth bump at
// ringRadius (a fraction of the quad's half size) of half width ringWidth, faded out at the quad's edge.
float2 LiberaDistortionRing(float2 quadUv, float ringRadius, float ringWidth)
{
    float2 p = float2(quadUv.x * 2.0 - 1.0, 1.0 - quadUv.y * 2.0);
    float r = length(p);
    float width = max(ringWidth, 0.0001);
    float bump = 1.0 - smoothstep(0.0, width, abs(r - ringRadius));
    float edge = 1.0 - smoothstep(1.0 - 0.5 * width, 1.0, r);
    return r > 0.000001 ? p * (bump * edge / r) : float2(0.0, 0.0);
}

// The UV offset (fraction of the view's width and height, signed) of one fragment of a distortion quad,
// added into the distortion target (additive blending, cleared to 0 each view).
//   quadUv       0..1 across the quad with a top-left origin, as sprite UVs: u along Right, v against Up.
//   screenRight  the quad's Right axis projected to screen UV (any length; normalized here).
//   screenUp     the quad's Up axis projected to screen UV (screen v grows downwards, so a world-up axis
//                usually has a negative y here).
//   normalRG     the RG of the material's Normal texture as stored (0..1; 0.5, 0.5 is flat). Engines whose
//                normal-map sampling already returns -1..1 pass rg * 0.5 + 0.5.
//   hasNormal    true when the card's Engine Material has a Normal texture; false draws the built-in
//                shock-wave ring.
//   strength     the card's Strength (UV units) and alpha the Render Graph colour's alpha.
//   ringRadius   the ring's radius as a fraction of the quad's half size (0..1) and ringWidth its half
//                width in the same units (> 0).
// The ring pushes outwards from the quad centre with a smooth bump at ringRadius; the composite samples
// the scene at uv - offset, so the scene behind the ring appears pushed outwards. A normal map's RG
// (* 2 - 1) gives the offset direction in the quad's Right / Up basis; a flat texel gives no offset.
float2 LiberaDistortionOffset(float2 quadUv, float2 screenRight, float2 screenUp, float2 normalRG, bool hasNormal,
    float strength, float alpha, float ringRadius, float ringWidth)
{
    float2 right = LiberaDistortionAxis(screenRight, float2(1.0, 0.0));
    float2 up = LiberaDistortionAxis(screenUp, float2(0.0, -1.0));
    float2 local = float2(0.0, 0.0);
    if (hasNormal)
    {
        local = normalRG * 2.0 - float2(1.0, 1.0);
    }
    else
    {
        local = LiberaDistortionRing(quadUv, ringRadius, ringWidth);
    }
    return (right * local.x + up * local.y) * (strength * saturate(alpha));
}
