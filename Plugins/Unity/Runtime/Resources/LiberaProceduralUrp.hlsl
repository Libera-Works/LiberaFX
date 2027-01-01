// What the passes of Libera/Procedural for the Universal Render Pipeline share. No HLSLINCLUDE: Unity puts one into the programs of every SubShader, also of HDRP.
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
int _UsePixelProgram;
struct Vertex { float4 position : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; float4 color : COLOR; float2 segment : TEXCOORD1; float4 liberaRow : TEXCOORD6; };
struct Pixel { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR; float3 view : TEXCOORD1; nointerpolation float row : TEXCOORD2; float place : TEXCOORD3; float3 normal : TEXCOORD4; };
Pixel vert(Vertex input)
{
    Pixel output; output.position = TransformObjectToHClip(input.position.xyz);
    output.view = TransformWorldToView(TransformObjectToWorld(input.position.xyz)); output.normal = LiberaViewNormal(input.normal);
    output.uv = LiberaMeshUv(input.uv); output.color = LiberaMeshColor(input.color) * _Color * LiberaDrawColor(input.liberaRow);
    output.row = LiberaDrawRow(input.segment.x, input.liberaRow); output.place = input.segment.y; return output;
}
half4 frag(Pixel input) : SV_Target
{
    ParticleMaterialValues particle = LiberaDrawParticle(float2(input.row, input.place), input.color,
        LiberaSceneView(input.position, input.view), input.normal, LiberaViewToward(input.view));
    LIBERA_SURFACE_AXES(particle, input.view)
    float4 value=(_UsePixelProgram!=0?LiberaDrawProgram(input.uv,particle):SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, input.uv))*input.color;
    return half4(value.rgb * _Emission, LiberaSurfaceAlpha(value.a) * LiberaWater(input.position, input.view));
}
// #343: the opaque scene's depth and normals, before it is shaded; only an opaque or masked material is there.
half4 depth(Pixel input) : SV_Target { if (_LiberaSurface >= 0.0) frag(input); return input.position.z; }
half4 normals(Pixel input) : SV_Target { if (_LiberaSurface >= 0.0) frag(input); return LiberaSurfaceNormal(input.view); }
