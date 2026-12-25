// The picture before this material: _BlitTexture of Blit.hlsl (core render pipeline). The built-in pipeline's material declares the same
// names itself. Unity's textures begin with the bottom row, so V is turned here.
float4 LiberaScreen(float2 uv)
{
    return SAMPLE_TEXTURE2D_X_LOD(_BlitTexture, sampler_LinearClamp, float2(uv.x, 1.0 - uv.y), 0);
}
