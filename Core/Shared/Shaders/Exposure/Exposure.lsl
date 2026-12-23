// Light that does not depend on the camera's exposure (#284, docs/design/fluid-3d.md, "exposure compensation"): the one formula of every
// exposure compensation in a material. light x a mix of 1 and 1 / exposure, by compensation: 0 follows the exposure, 1 looks the same
// at every exposure. exposure is what the engine multiplies this view's light by; 0 or less is a view that has none, as 1.
// Portable Libera shader source: see docs/design/shader-sdk.md.
float3 LiberaExposureCompensation(float3 light, float exposure, float compensation)
{
    float cancel = exposure > 0.0 ? 1.0 / exposure : 1.0;
    return light * (1.0 + (cancel - 1.0) * clamp(compensation, 0.0, 1.0));
}
