// The picture before this material: _BlitTexture of Blit.hlsl (core render pipeline). The built-in pipeline's material declares the same
// names itself. Unity's textures begin with the bottom row, so V is turned here.
float4 LiberaScreen(float2 uv)
{
    return SAMPLE_TEXTURE2D_X_LOD(_BlitTexture, sampler_LinearClamp, float2(uv.x, 1.0 - uv.y), 0);
}
// What the camera's depth texture holds (#556): define LIBERA_SCENE_DEPTH(uv), V down, before this file; LiberaPostScreen.hlsl does.
#ifndef LIBERA_SCENE_DEPTH
#define LIBERA_SCENE_DEPTH(uv) 0.0
#endif
float4 LiberaSceneDepth(float2 uv)
{
    return float4(LIBERA_SCENE_DEPTH(uv), 0.0, 0.0, 0.0);
}
