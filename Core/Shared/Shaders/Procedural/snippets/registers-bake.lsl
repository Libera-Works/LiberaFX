// A bake has one kernel in each engine, so it holds the large set of registers (LbPixelProgram.h).
#define LIBERA_PIXEL_ARRAY 128
// The operations that only a texture has (Distance to Lines).
#define LIBERA_PIXEL_BAKE 1
#define LIBERA_PIXEL_SIZE(uv) (float2(1.0,1.0)/float(LIBERA_CONST(Resolution)))
// A texture has no surface.
#define LIBERA_PIXEL_SLOPE(uv) float4(0.0,0.0,0.0,0.0)
