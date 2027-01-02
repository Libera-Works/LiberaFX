// The modules that change the screen as full-screen triangles, for Godot's Compositor (docs/design/post-process.md, #526): each draws
// into a copy, Copy draws the copy back. One way for the renderers that can compute into the scene colour and those that cannot.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// (-1, -1), (3, -1), (-1, 3) in clip space cover the whole target.
float4 LiberaPostCorner(uint vertexId)
{
    return float4(vertexId == 1u ? 3.0 : -1.0, vertexId == 2u ? 3.0 : -1.0, 0.5, 1.0);
}

float2 LiberaPostUv(float2 pixel)
{
    return pixel * LIBERA_CONST(View).xy;
}

DistortionVaryings DistortionVertexMain(uint vertexId)
{
    DistortionVaryings o;
    o.position = LiberaPostCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 DistortionPixelMain(DistortionVaryings varyings)
{
    float2 uv = LiberaPostUv(varyings.position.xy);
    float4 here = LIBERA_SAMPLE_LEVEL(Buffer, uv, 0);
    float2 from = LiberaPostDistortionFrom(uv, here.rg * LIBERA_CONST(Values).x);
    return LiberaPostDistortion(uv, from, here.b, LIBERA_SAMPLE_LEVEL(Buffer, from, 0).b);
}

RadialBlurVaryings RadialBlurVertexMain(uint vertexId)
{
    RadialBlurVaryings o;
    o.position = LiberaPostCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 RadialBlurPixelMain(RadialBlurVaryings varyings)
{
    float2 uv = LiberaPostUv(varyings.position.xy);
    return LiberaPostRadialBlurAlong(uv, varyings.position.xy, LIBERA_SAMPLE_LEVEL(Buffer, uv, 0), LIBERA_CONST(Values).x, LIBERA_CONST(Values).y,
        LIBERA_CONST(DepthRead).xyz);
}

ChromaticAberrationVaryings ChromaticAberrationVertexMain(uint vertexId)
{
    ChromaticAberrationVaryings o;
    o.position = LiberaPostCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 ChromaticAberrationPixelMain(ChromaticAberrationVaryings varyings)
{
    float2 uv = LiberaPostUv(varyings.position.xy);
    return LiberaPostChromaticAberration(uv, LIBERA_CONST(Values).x);
}

NegativeVaryings NegativeVertexMain(uint vertexId)
{
    NegativeVaryings o;
    o.position = LiberaPostCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 NegativePixelMain(NegativeVaryings varyings)
{
    float2 uv = LiberaPostUv(varyings.position.xy);
    return LiberaPostNegative(uv, LIBERA_CONST(Values).x, LIBERA_CONST(View).z);
}

VignetteVaryings VignetteVertexMain(uint vertexId)
{
    VignetteVaryings o;
    o.position = LiberaPostCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 VignettePixelMain(VignetteVaryings varyings)
{
    float2 uv = LiberaPostUv(varyings.position.xy);
    return LiberaPostVignette(uv, LIBERA_CONST(Values).x);
}

FlashVaryings FlashVertexMain(uint vertexId)
{
    FlashVaryings o;
    o.position = LiberaPostCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 FlashPixelMain(FlashVaryings varyings)
{
    float2 uv = LiberaPostUv(varyings.position.xy);
    return LiberaPostFlash(uv, LIBERA_CONST(Values).xyz, LIBERA_CONST(View).z);
}

GatherVaryings GatherVertexMain(uint vertexId)
{
    GatherVaryings o;
    o.position = LiberaPostCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 GatherPixelMain(GatherVaryings varyings)
{
    float2 uv = LiberaPostUv(varyings.position.xy);
    float far = LiberaRadialBlurDistance(LIBERA_SAMPLE_LEVEL(SceneDepth, uv, 0).x, LIBERA_CONST(DepthRead).xyz);
    return float4(LiberaRadialBlurRead(LIBERA_SAMPLE_LEVEL(Buffer, uv, 0)), min(far, 60000.0));
}

CopyVaryings CopyVertexMain(uint vertexId)
{
    CopyVaryings o;
    o.position = LiberaPostCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 CopyPixelMain(CopyVaryings varyings)
{
    float2 uv = LiberaPostUv(varyings.position.xy);
    return LIBERA_SAMPLE_LEVEL(Screen, uv, 0);
}
