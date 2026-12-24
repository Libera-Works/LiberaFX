// Post Process composite (docs/design/post-process.md #387) as a full-screen triangle, for a scene colour that a compute pass
// cannot write: Godot's Mobile renderer. Composite draws into a copy, Copy draws the copy back.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// (-1, -1), (3, -1), (-1, 3) in clip space cover the whole target.
float4 LiberaPostProcessCorner(uint vertexId)
{
    return float4(vertexId == 1u ? 3.0 : -1.0, vertexId == 2u ? 3.0 : -1.0, 0.5, 1.0);
}

CompositeVaryings CompositeVertexMain(uint vertexId)
{
    CompositeVaryings o;
    o.position = LiberaPostProcessCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 CompositePixelMain(CompositeVaryings varyings)
{
    float light = LIBERA_CONST(Options).w;
    float4 colour = LiberaPostProcessColour(uint2(varyings.position.xy), light);
    return float4(colour.rgb / light, colour.a);
}

CopyVaryings CopyVertexMain(uint vertexId)
{
    CopyVaryings o;
    o.position = LiberaPostProcessCorner(vertexId);
    o.unused = 0.0;
    return o;
}

float4 CopyPixelMain(CopyVaryings varyings)
{
    return LIBERA_SAMPLE_LEVEL(SceneColor, varyings.position.xy * LIBERA_CONST(InverseSize).xy, 0);
}
