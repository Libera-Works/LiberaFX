// How many texels the texture of a slot has (#423).
float2 PixelTextureSize(uint slot LIBERA_CONTEXT_PARAMS)
{
LIBERA_EACH(Texture_#){    if(slot==#u) return LIBERA_TEXTURE_SIZE(Texture_#);
}    return float2(1.0,1.0);
}
// The texture of a material's slot (#356). One place calls it, so the shader holds each texture once.
float4 PixelTexture(uint slot, float2 uv, float4 slope LIBERA_CONTEXT_PARAMS)
{
LIBERA_EACH(Texture_#){    if(slot==#u) return LIBERA_SAMPLE_GRAD(Texture_#,uv,slope.xy,slope.zw);
}    return LIBERA_SPLAT4(1.0);
}
