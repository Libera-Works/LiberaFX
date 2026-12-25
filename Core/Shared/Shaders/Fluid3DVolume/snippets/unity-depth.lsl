// Unity only: the camera's depth picture is a global of the pipeline, which exists when the volume is drawn but not when the draw is set up.
// It is a texture and so upside down on Direct3D, Metal and Vulkan; a camera that draws on the screen itself is not (GpuShared/UnityDrawView.lsl).
Texture2D<float4> _CameraDepthTexture;
float4 _ScreenParams;
float4 LiberaCameraDepth(uint2 pixel)
{
#if !defined(SHADER_API_GLCORE) && !defined(SHADER_API_GLES3)
    if (_PreViewTranslation.w > 0.5 && _ProjectionParams.x > 0.0) pixel.y = uint(_ScreenParams.y) - 1u - pixel.y;
#endif
    return _CameraDepthTexture[pixel];
}
