// LIBERA FX LOD Fade for Godot shaders (docs/design/quality-lod.md §8.2.9).
//
//   #include "res://addons/liberafx/shaders/params/lodfade.gdshaderinc"
//   void fragment() { ALPHA = my_alpha * LiberaLodFade().x; }
//
// x fade: 1 = fully shown. y progress: 0 to 1 through the transition, 1 outside one. z direction: +1 coming in, -1 going
// out, 0 not switching. A draw whose shader includes this file keeps drawing through the LOD transition, and each group
// of cameras that sees another value has its own.
#ifndef LIBERA_LOD_FADE_INCLUDED
#define LIBERA_LOD_FADE_INCLUDED

// Set by LIBERA FX on each instance: (1 - fade, 1 - progress, direction, 0); zeros are fully shown.
instance uniform vec4 libera_lod_fade = vec4(0.0);

vec3 LiberaLodFade()
{
    return vec3(1.0 - libera_lod_fade.x, 1.0 - libera_lod_fade.y, libera_lod_fade.z);
}
#endif
