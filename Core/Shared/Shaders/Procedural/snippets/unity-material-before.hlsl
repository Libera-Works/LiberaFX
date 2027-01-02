// The program's local time: the draw's, unless the including shader has one per instance (#300).
#ifndef LIBERA_PIXEL_TIME
#define LIBERA_PIXEL_TIME _LocalTime
#endif
// #284: the camera's exposure (LiberaFxExposure). A draw that is not in a camera's picture defines it as 1 before.
#ifndef LIBERA_EXPOSURE
#ifndef LIBERA_EXPOSURE_VALUE
#define LIBERA_EXPOSURE_VALUE
float _LiberaExposure;
#endif
#define LIBERA_EXPOSURE _LiberaExposure
#endif
// #647: V is 0 on top in a material of LIBERA FX, and at the bottom in a texture of the project or a Render Texture: one bit for each slot that has one.
uint _LiberaProjectPictures;
// #423: a texture that was imported as a normal map has X in its alpha and 1 in its red, or X in its red and 1 in its alpha.
#define LIBERA_NORMAL_TEXEL(value) float2((value).r*(value).a,(value).g)
float2 LiberaPicturePlace(float2 uv, uint slot) { return (_LiberaProjectPictures >> slot & 1u) != 0u ? float2(uv.x, 1.0 - uv.y) : uv; }
