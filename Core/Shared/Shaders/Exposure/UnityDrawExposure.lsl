// Unity only: a draw without a material of its own that can take the camera's exposure out (docs/design/fluid-3d.md §5.3).
// Unreal and Godot scale such a draw's light on the CPU; Unity knows the camera's exposure only in the shader.
// _LiberaExposure: as in snippets/unity-helper.hlsl, for each camera. _ExposureCompensation: how much of it this draw takes out.
float _LiberaExposure;
float _ExposureCompensation;
float3 LiberaDrawExposure(float3 light)
{
    return LiberaExposureCompensation(light, _LiberaExposure, _ExposureCompensation);
}
