// Shader SDK test fixture: a raster pass shaped like a ribbon draw.
LIBERA_DECLARATIONS

RibbonVaryings RibbonVertexMain(uint vertexId)
{
    RibbonVaryings o;
    o.position=float4(0,0,0,1); o.color=float4(0,0,0,0); o.uv=float2(0,0); o.valid=0u;
    if(vertexId*2u+1u>=LIBERA_COUNT(Vertices) || vertexId>=LIBERA_CONST(VertexCount)) return o;
    float4 vertex=LIBERA_LOAD(Vertices,vertexId*2u);
    float4 projected=LIBERA_TRANSFORM(ViewProjection,float4(vertex.xyz,1.0));
    if(!all(isfinite(projected))) return o;
    o.position=projected;
    o.color=LIBERA_LOAD(Vertices,vertexId*2u+1u)*LIBERA_CONST(Tint);
    o.uv=float2(vertex.w,0.5);
    o.valid=1u;
    return o;
}
float4 RibbonPixelMain(RibbonVaryings varyings)
{
    if(varyings.valid!=1u) LIBERA_DISCARD;
    return varyings.color*LIBERA_SAMPLE_LEVEL(Ramp,varyings.uv,0);
}
BesideVaryings BesideVertexMain(uint vertexId)
{
    BesideVaryings o;
    o.position=float4(0,0,0,1); o.uv=float2(0,0);
    return o;
}
float BesidePixelDepth(BesideVaryings varyings) { return varyings.uv.x; }
float4 BesidePixelMain(BesideVaryings varyings) { return LIBERA_CONST(Tint); }
