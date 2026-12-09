// A sprite cell rect (u, v, width, height, top-left origin) or, without sprite data, the whole texture.
float4 ParticleSpriteRect(float4 rect) { return rect.z>0.0 && rect.w>0.0?rect:float4(0,0,1,1); }
// The texture coordinate of a quad uv inside a cell (engines whose uv and textures both start at the top).
float2 ParticleSpriteCellUv(float2 uv, float4 rect)
{
    float4 r=ParticleSpriteRect(rect);
    return r.xy+saturate(uv)*r.zw;
}
