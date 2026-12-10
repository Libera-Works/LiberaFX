// Godot (RenderingDevice GLSL): one pixel operation from the Program texture (4 texels per operation, as the
// Procedural module's material program), and the shade function defined after the entry points (godot-shade.glsl).
PixelOperation LiberaRenderTargetSpriteReadOperation(uint i)
{
    vec4 header = texelFetch(_Program, ivec2(0, int(i)), 0);
    uint bits = uint(header.x);
    PixelOperation op;
    op.kind = bits & 63u;
    op.inputA = uint(header.y);
    op.inputB = uint(header.z);
    op.seed = (bits >> 6u) | (uint(header.w) << 16u);
    op.p = texelFetch(_Program, ivec2(1, int(i)), 0);
    op.q = texelFetch(_Program, ivec2(2, int(i)), 0);
    op.r = texelFetch(_Program, ivec2(3, int(i)), 0);
    return op;
}
vec4 LiberaRenderTargetSpriteShade(SpriteVaryings varyings);
