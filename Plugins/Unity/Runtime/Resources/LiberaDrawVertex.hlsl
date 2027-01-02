// The vertex of LiberaProcedural.shader: a mesh's, or with LIBERA_RIBBON_STRIP (#647) a corner of a GPU ribbon that no mesh
// holds. The including subshader defines LIBERA_WORLD_CLIP(world) and LIBERA_WORLD_VIEW(world) for the latter.
#ifndef LIBERA_DRAW_VERTEX_INCLUDED
#define LIBERA_DRAW_VERTEX_INCLUDED
struct Pixel
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR;
    float3 view : TEXCOORD1;
    nointerpolation float row : TEXCOORD2;
    float place : TEXCOORD3;
    float3 normal : TEXCOORD4;
#if defined(LIBERA_RIBBON_STRIP)
    float2 strip : TEXCOORD5; // 1 where the corner is drawn, and above 0 in front of the strip
#endif
    UNITY_VERTEX_OUTPUT_STEREO
};
#if defined(LIBERA_RIBBON_STRIP)
#include "LiberaTopologyStrip.hlsl"
float _LiberaStripOneSided;
struct Vertex { uint id : SV_VertexID; UNITY_VERTEX_INPUT_INSTANCE_ID };
Pixel LiberaStripVertex(Vertex input, float4 tint)
{
    LiberaTopologyCorner corner = LiberaTopologyCornerAt(input.id, float3(0, 0, 0));
    Pixel output;
    UNITY_SETUP_INSTANCE_ID(input);
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(output);
    output.position = LIBERA_WORLD_CLIP(corner.position);
    output.view = LIBERA_WORLD_VIEW(corner.position);
    output.normal = mul((float3x3)UNITY_MATRIX_V, corner.normal);
    output.uv = corner.uv; output.color = corner.color * tint; output.row = float(corner.segment); output.place = corner.along;
    output.strip = float2(float(corner.valid), dot(corner.normal, _Camera.xyz - corner.position * _Camera.w));
    if (corner.valid == 0u || !LiberaTopologyCornerFinite(output.position)) { output.position = float4(0, 0, 0, 1); output.strip.x = 0; }
    return output;
}
// A strip's triangles do not say which side is its front (the camera or the Render Graph decides), so the pixel finds out.
void LiberaStripCut(Pixel input) { if (input.strip.x < 0.999 || (_LiberaStripOneSided > 0.5 && input.strip.y < 0.0)) discard; }
#else
struct Vertex { float4 position : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; float4 color : COLOR; float2 segment : TEXCOORD1; float4 liberaRow : TEXCOORD6; UNITY_VERTEX_INPUT_INSTANCE_ID };
void LiberaStripCut(Pixel input) { }
#endif
#endif
