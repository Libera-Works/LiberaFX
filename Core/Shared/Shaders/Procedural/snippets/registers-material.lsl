// A material exists in two forms of one source (PixelInterpreter.lsl): eight registers in variables, and with
// LIBERA_PIXEL_LARGE an array of 32 (LbPixelProgram.h). An engine takes the large one for a program that needs more than eight.
#ifdef LIBERA_PIXEL_LARGE
#define LIBERA_PIXEL_ARRAY 32
#else
#define LIBERA_PIXEL_ARRAY 0
#endif
// How much of the UV one screen pixel covers.
#define LIBERA_PIXEL_SIZE(uv) fwidth(uv)
