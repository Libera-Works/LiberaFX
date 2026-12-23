// LIBERA FX colours for Godot spatial shaders: linear light in, the right picture in every renderer.
//
//   #include "res://addons/liberafx/shaders/libera_color.gdshaderinc"
//   uniform sampler2D Texture : source_color;
//   void fragment() { ALBEDO = LiberaOutput(LiberaLinear(texture(Texture, UV).rgb) * LiberaColor().rgb); }
//
// The colours of an effect are linear light. Forward+ and Mobile take linear light in ALBEDO and EMISSION and give a
// source_color texture as linear light: both functions change nothing there. The Compatibility renderer (OUTPUT_IS_SRGB) takes
// sRGB values and gives the texture as it is stored. So calculate with linear light and convert once, at the end.
#ifndef LIBERA_COLOR_INCLUDED
#define LIBERA_COLOR_INCLUDED

// A colour read from a source_color texture or uniform, as linear light.
vec3 LiberaLinear(vec3 color)
{
    return OUTPUT_IS_SRGB ? color * (color * (color * 0.305306011 + 0.682171111) + 0.012522878) : color; // as Godot does it
}

// Linear light as the renderer takes it in ALBEDO and EMISSION.
vec3 LiberaOutput(vec3 light)
{
    return OUTPUT_IS_SRGB ? max(1.055 * pow(max(light, 0.0), vec3(0.416666667)) - 0.055, 0.0) : light;
}
#endif
