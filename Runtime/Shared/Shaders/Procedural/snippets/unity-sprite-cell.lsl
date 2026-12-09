// A sprite cell rect (u, v, width, height, top-left origin) or, without sprite data, the whole texture.
float4 ParticleSpriteRect(float4 rect) { return rect.z>0.0 && rect.w>0.0?rect:float4(0,0,1,1); }
// Unity uv and textures start at the bottom: flip v into the top-left cell rect and back.
float2 ParticleSpriteCellUv(float2 uv, float4 rect)
{
    float4 r=ParticleSpriteRect(rect);
    float2 t=r.xy+float2(saturate(uv.x),1.0-saturate(uv.y))*r.zw;
    return float2(t.x,1.0-t.y);
}
