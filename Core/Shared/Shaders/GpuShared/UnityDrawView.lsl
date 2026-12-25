// Unity only: world to clip as the camera draws now. Direct3D, Metal and Vulkan turn the picture over when a camera draws into a texture, and
// a camera without a target texture does that too as soon as it has HDR, MSAA or a post process. Only the shader sees which one it is.
// _PreViewTranslation.w 1: _ViewProjection is the one for the screen; 0: it is final (docs/design/shader-sdk.md).
float4 _ProjectionParams;
float4x4 LiberaDrawViewProjection()
{
    float4x4 view = _ViewProjection;
    if (_PreViewTranslation.w > 0.5 && _ProjectionParams.x < 0.0) view[1] = -view[1];
    return view;
}
