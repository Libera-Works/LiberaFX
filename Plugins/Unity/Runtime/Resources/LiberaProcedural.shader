Shader "Libera/Procedural"
{
    Properties
    {
        [HideInInspector] _UsePixelProgram ("Use pixel program", Integer) = 0
        [HideInInspector] _LiberaReadsLodFade ("The pixel program reads LOD Fade", Integer) = 0
        [HideInInspector] _StepCount ("Pixel program steps", Integer) = 0
        [HideInInspector] _ResultInput ("Pixel program result", Integer) = 0
        _MainTex ("Generated texture", 2D) = "white" {}
        _Color ("Tint", Color) = (1,1,1,1)
        _Emission ("Emission", Float) = 1
        // SrcAlpha onto _DstBlend (OneMinusSrcAlpha, or One for additive); a render target slot sets its own blend (#132).
        [HideInInspector] _BlendOp ("Blend operation", Float) = 0
        [HideInInspector] _SrcBlend ("Source blend", Float) = 5
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlend ("Destination blend", Float) = 10
        [HideInInspector] _ZWrite ("Depth write", Float) = 0
        [HideInInspector] _LiberaSurface ("Opaque or masked", Float) = -2
        [Enum(UnityEngine.Rendering.CullMode)] _Cull ("Cull", Float) = 0
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Transparent" "RenderType"="Transparent" }
        Cull [_Cull] ZWrite [_ZWrite] BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
        HLSLINCLUDE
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
        ENDHLSL
        Pass
        {
            Tags { "LightMode"="UniversalForwardOnly" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES
            ENDHLSL
        }
        Pass
        {
            Tags { "LightMode"="DepthOnly" }
            Blend Off ZWrite On ColorMask R
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment depth
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES
            ENDHLSL
        }
        Pass
        {
            Tags { "LightMode"="DepthNormalsOnly" }
            Blend Off ZWrite On
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment normals
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES
            #pragma multi_compile_fragment _ _GBUFFER_NORMALS_OCT
            ENDHLSL
        }
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.high-definition" }
        Tags { "RenderPipeline"="HDRenderPipeline" "Queue"="Transparent" "RenderType"="Transparent" }
        Cull [_Cull] ZWrite [_ZWrite] BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
        Pass
        {
            Tags { "LightMode"="ForwardOnly" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.unity.render-pipelines.high-definition/Runtime/ShaderLibrary/ShaderVariables.hlsl"
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            CBUFFER_START(UnityPerMaterial)
            float4 _Color;
            float _Emission;
            CBUFFER_END
            #include "LiberaRibbonValues.hlsl"
            #include "LiberaPixelProgram.hlsl"
            #include "LiberaDrawParticle.hlsl"
            #include "LiberaEngineMesh.hlsl"
            #include "LiberaSurface.hlsl"
            int _UsePixelProgram;
            struct Vertex { float4 position : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; float4 color : COLOR; float2 segment : TEXCOORD1; float4 liberaRow : TEXCOORD6; };
            struct Pixel { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR; float3 view : TEXCOORD1; nointerpolation float row : TEXCOORD2; float place : TEXCOORD3; float3 normal : TEXCOORD4; };
            Pixel vert(Vertex input)
            {
                Pixel output; output.position = TransformObjectToHClip(input.position.xyz);
                output.view = output.normal = float3(0, 0, 0);
                output.uv = LiberaMeshUv(input.uv); output.color = LiberaMeshColor(input.color) * _Color * LiberaDrawColor(input.liberaRow);
                output.row = LiberaDrawRow(input.segment.x, input.liberaRow); output.place = input.segment.y; return output;
            }
            half4 frag(Pixel input) : SV_Target
            {
                // HDRP is not a supported target (soft-particles.md): no scene depth, nothing fades.
                ParticleMaterialValues particle = LiberaDrawParticle(float2(input.row, input.place), input.color, float4(65504.0, 65504.0, 0, 0), float3(0, 0, 0), float3(0, 0, 0));
                float4 value=(_UsePixelProgram!=0?LiberaDrawProgram(input.uv,particle):SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, input.uv))*input.color;
                return half4(value.rgb * _Emission, LiberaSurfaceAlpha(value.a));
            }
            ENDHLSL
        }
    }
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" }
        Cull [_Cull] ZWrite [_ZWrite] BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
        Pass
        {
            CGPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES
            #include "UnityCG.cginc"
            sampler2D _MainTex;
            float4 _Color;
            float _Emission;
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
                Pixel output; output.position=UnityObjectToClipPos(input.position);
                output.view=UnityObjectToViewPos(input.position); output.normal=LiberaViewNormal(input.normal);
                output.uv = LiberaMeshUv(input.uv); output.color = LiberaMeshColor(input.color) * _Color * LiberaDrawColor(input.liberaRow);
                output.row = LiberaDrawRow(input.segment.x, input.liberaRow); output.place = input.segment.y; return output;
            }
            half4 frag(Pixel input) : SV_Target
            {
                ParticleMaterialValues particle = LiberaDrawParticle(float2(input.row, input.place), input.color,
                    LiberaSceneView(input.position, input.view), input.normal, LiberaViewToward(input.view));
                LIBERA_SURFACE_AXES(particle, input.view)
                float4 value=(_UsePixelProgram!=0?LiberaDrawProgram(input.uv,particle):tex2D(_MainTex,input.uv))*input.color;
                return float4(value.rgb*_Emission,LiberaSurfaceAlpha(value.a) * LiberaWater(input.position, input.view));
            }
            ENDCG
        }
    }
}
