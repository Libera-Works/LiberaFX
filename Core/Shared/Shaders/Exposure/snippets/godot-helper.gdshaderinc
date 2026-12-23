//   #include "res://addons/liberafx/shaders/params/exposure.gdshaderinc"
//   void fragment() { EMISSION = LiberaExposure(my_light, 1.0); }
// For EMISSION of a lit material: Godot multiplies it by the exposure of the camera's CameraAttributes (multiplier and
// physical light units), and EXPOSURE is 1 / that. Auto exposure and the tone mapper's exposure come after every material,
// which cannot read them. An unshaded material has no camera exposure to take out: do not use this there.
// The Compatibility renderer does not multiply EMISSION, though EXPOSURE has the camera's number: the light stays as it is.
// It takes sRGB values in EMISSION (#421): EMISSION = LiberaOutput(LiberaExposure(my_light, 1.0)) with libera_color.gdshaderinc.
vec3 LiberaExposure(vec3 light, float compensation)
{
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
    return light;
#else
    return LiberaExposureCompensation(light, 1.0 / EXPOSURE, compensation);
#endif
}
