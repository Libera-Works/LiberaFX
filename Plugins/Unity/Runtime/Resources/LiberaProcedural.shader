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
        [HideInInspector] _LiberaFog ("Receives fog", Float) = 0
        [Enum(UnityEngine.Rendering.CullMode)] _Cull ("Cull", Float) = 0
        [HideInInspector] _LiberaStripOneSided ("GPU ribbon without a back", Float) = 0
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Transparent" "RenderType"="Transparent" }
        Cull [_Cull] ZWrite [_ZWrite] BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
        Pass
        {
            Tags { "LightMode"="UniversalForwardOnly" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_fog
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES LIBERA_RIBBON_STRIP
            #include "LiberaProceduralUrp.hlsl"
            ENDHLSL
        }
        Pass
        {
            Tags { "LightMode"="ShadowCaster" }
            Blend Off ZWrite On ZTest LEqual ColorMask 0
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex shadowVert
            #pragma fragment shadow
            #pragma multi_compile_vertex _ _CASTING_PUNCTUAL_LIGHT_SHADOW
            #include "LiberaProceduralUrp.hlsl"
            #include "LiberaShadowPass.hlsl"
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
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES LIBERA_RIBBON_STRIP
            #include "LiberaProceduralUrp.hlsl"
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
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES LIBERA_RIBBON_STRIP
            #pragma multi_compile_fragment _ _GBUFFER_NORMALS_OCT
            #include "LiberaProceduralUrp.hlsl"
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
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES LIBERA_RIBBON_STRIP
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
            #define LIBERA_WORLD_CLIP(world) TransformWorldToHClip(GetCameraRelativePositionWS(world))
            #define LIBERA_WORLD_VIEW(world) float3(0, 0, 0)
            #include "LiberaDrawVertex.hlsl"
            int _UsePixelProgram;
            Pixel vert(Vertex input)
            {
#if defined(LIBERA_RIBBON_STRIP)
                return LiberaStripVertex(input, _Color);
#else
                Pixel output; output.position = TransformObjectToHClip(input.position.xyz);
                output.view = output.normal = float3(0, 0, 0);
                output.uv = LiberaMeshUv(input.uv); output.color = LiberaMeshColor(input.color) * _Color * LiberaDrawColor(input.liberaRow);
                output.row = LiberaDrawRow(input.segment.x, input.liberaRow); output.place = input.segment.y; return output;
#endif
            }
            half4 frag(Pixel input) : SV_Target
            {
                LiberaStripCut(input);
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
        CGINCLUDE
            #include "UnityCG.cginc"
            sampler2D _MainTex;
            float4 _Color;
            float _Emission;
            #include "LiberaRibbonValues.hlsl"
            #include "LiberaPixelProgram.hlsl"
            #include "LiberaDrawParticle.hlsl"
            #include "LiberaEngineMesh.hlsl"
            #include "LiberaSceneView.hlsl"
            #define LIBERA_WORLD_CLIP(world) UnityWorldToClipPos(world)
            #define LIBERA_WORLD_VIEW(world) mul(UNITY_MATRIX_V, float4(world, 1.0)).xyz
            #include "LiberaDrawVertex.hlsl"
            int _UsePixelProgram;
            Pixel vert(Vertex input)
            {
#if defined(LIBERA_RIBBON_STRIP)
                return LiberaStripVertex(input, _Color);
#else
                Pixel output; output.position=UnityObjectToClipPos(input.position);
                output.view=UnityObjectToViewPos(input.position); output.normal=LiberaViewNormal(input.normal);
                output.uv = LiberaMeshUv(input.uv); output.color = LiberaMeshColor(input.color) * _Color * LiberaDrawColor(input.liberaRow);
                output.row = LiberaDrawRow(input.segment.x, input.liberaRow); output.place = input.segment.y; return output;
#endif
            }
            half4 frag(Pixel input) : SV_Target
            {
                LiberaStripCut(input);
                ParticleMaterialValues particle = LiberaDrawParticle(float2(input.row, input.place), input.color,
                    LiberaSceneView(input.position, input.view), input.normal, LiberaViewToward(input.view));
                LIBERA_SURFACE_AXES(particle, input.view)
                float4 value=(_UsePixelProgram!=0?LiberaDrawProgram(input.uv,particle):tex2D(_MainTex,input.uv))*input.color;
                return float4(LiberaFog(value.rgb * _Emission, input.view), LiberaSurfaceAlpha(value.a) * LiberaWater(input.position, input.view));
            }
        ENDCG
        Pass
        {
            CGPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_fog
            #pragma multi_compile_local _ LIBERA_RIBBON_VALUES LIBERA_RIBBON_STRIP
            ENDCG
        }
        Pass
        {
            Tags { "LightMode"="ShadowCaster" }
            Blend Off ZWrite On ZTest LEqual ColorMask 0
            CGPROGRAM
            #pragma target 4.5
            #pragma vertex shadowVert
            #pragma fragment shadow
            #pragma multi_compile_shadowcaster
            #include "LiberaShadowPass.hlsl"
            ENDCG
        }
    }
}
