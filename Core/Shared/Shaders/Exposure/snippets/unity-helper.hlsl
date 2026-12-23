// The camera's exposure: Post Exposure of URP's Color Adjustments, set for each camera by LIBERA FX. 0 (nothing set it) is 1.
#ifndef LIBERA_EXPOSURE_VALUE
#define LIBERA_EXPOSURE_VALUE
float _LiberaExposure;
#endif
float3 LiberaExposure(float3 light, float compensation)
{
    return LiberaExposureCompensation(light, _LiberaExposure, compensation);
}
// Shader Graph Custom Function (the sub graph Exposure.shadersubgraph).
void LiberaExposure_float(float3 Light, float Compensation, out float3 Out) { Out = LiberaExposure(Light, Compensation); }
void LiberaExposure_half(half3 Light, half Compensation, out half3 Out) { Out = LiberaExposure(Light, Compensation); }
