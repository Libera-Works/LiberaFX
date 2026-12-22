// A bake has one kernel in each engine, so it holds the large set of registers (LbPixelProgram.h).
#define LIBERA_PIXEL_REGISTERS 128
#define LIBERA_PIXEL_SIZE(uv) (float2(1.0,1.0)/float(LIBERA_CONST(Resolution)))
