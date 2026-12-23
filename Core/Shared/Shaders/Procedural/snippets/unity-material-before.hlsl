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
