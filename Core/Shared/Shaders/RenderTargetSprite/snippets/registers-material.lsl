// A material has eight registers, in variables: as many as Core and the compiler allow it (kPixelRegisters in LbPixelProgram.h).
// LIBERA_PIXEL_LARGE makes an array of 32 from the same source. No engine defines it, only tests, so that a larger material can
// be had later without another format (docs/design/procedural-textures-2.md).
#ifdef LIBERA_PIXEL_LARGE
#define LIBERA_PIXEL_ARRAY 32
#else
#define LIBERA_PIXEL_ARRAY 0
#endif
// How much of the UV one screen pixel covers.
#define LIBERA_PIXEL_SIZE(uv) fwidth(uv)
// How the UV changes to the next pixel: ddx in x and y, ddy in z and w.
#define LIBERA_PIXEL_SLOPE(uv) float4(ddx(uv),ddy(uv))
