// What the passes of Libera/Procedural for the Universal Render Pipeline share. No HLSLINCLUDE: Unity puts one into the programs of every SubShader.
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
CBUFFER_START(UnityPerMaterial)
float4 _Color;
float _Emission;
CBUFFER_END
#include "LiberaRibbonValues.hlsl"
#include "LiberaPixelProgram.hlsl"
#include "LiberaDrawParticle.hlsl"
#include "LiberaEngineMesh.hlsl"
#include "LiberaSceneView.hlsl"
#define LIBERA_WORLD_CLIP(world) TransformWorldToHClip(world)
#define LIBERA_WORLD_VIEW(world) TransformWorldToView(world)
#include "LiberaDrawVertex.hlsl"
int _UsePixelProgram;
Pixel vert(Vertex input)
{
#if defined(LIBERA_RIBBON_STRIP)
    return LiberaStripVertex(input, _Color);
#else
    Pixel output;
    UNITY_SETUP_INSTANCE_ID(input);
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(output);
    output.position = TransformObjectToHClip(input.position.xyz);
    output.view = TransformWorldToView(TransformObjectToWorld(input.position.xyz)); output.normal = LiberaViewNormal(input.normal);
    output.uv = LiberaMeshUv(input.uv); output.color = LiberaMeshColor(input.color) * _Color * LiberaDrawColor(input.liberaRow);
    output.row = LiberaDrawRow(input.segment.x, input.liberaRow); output.place = input.segment.y; return output;
#endif
}
half4 frag(Pixel input) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input);
    LiberaStripCut(input);
    ParticleMaterialValues particle = LiberaDrawParticle(float2(input.row, input.place), input.color,
        LiberaSceneView(input.position, input.view), input.normal, LiberaViewToward(input.view));
    LIBERA_SURFACE_AXES(particle, input.view)
    float4 value=(_UsePixelProgram!=0?LiberaDrawProgram(input.uv,particle):SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, input.uv))*input.color;
    return half4(LiberaFog(value.rgb * _Emission, input.view), LiberaSurfaceAlpha(value.a) * LiberaWater(input.position, input.view));
}
// #343: the opaque scene's depth and normals, before it is shaded; only an opaque or masked material is there.
half4 depth(Pixel input) : SV_Target { UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input); LiberaStripCut(input); if (_LiberaSurface >= 0.0) frag(input); return input.position.z; }
half4 normals(Pixel input) : SV_Target { UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input); LiberaStripCut(input); if (_LiberaSurface >= 0.0) frag(input); return LiberaSurfaceNormal(input.view); }
