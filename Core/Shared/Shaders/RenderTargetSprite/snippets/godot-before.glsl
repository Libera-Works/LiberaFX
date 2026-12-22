// Godot (RenderingDevice GLSL): a row of the pixel program from the Program texture (256 wide, as the Procedural module's
// material program), and the shade function defined after the entry points (godot-shade.glsl).
vec4 LiberaRenderTargetSpriteReadRow(uint row) { return texelFetch(_Program, ivec2(int(row & 255u), int(row >> 8u)), 0); }
vec4 LiberaRenderTargetSpriteShade(SpriteVaryings varyings);
