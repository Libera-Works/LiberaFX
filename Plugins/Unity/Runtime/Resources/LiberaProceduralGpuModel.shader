// #181: a GPU Model Renderer drawing a Procedural Model: the model's mesh by procedural instancing
// (LiberaGpuModel.hlsl), coloured by its Procedural Material's pixel program (or its texture, or white) times the
// mesh's vertex color and the particle's Render Graph color. The mesh has the model's pivot at its origin.
// LIBERA_MOVING (a Vertex Animation, #351) is a keyword of the vertex stage alone, so D3D compiles
// the pixel program, which takes long, only once. Vulkan and GL keep both stages in one program: there every variant doubles.
Shader "Libera/Procedural GPU Model"
{
    Properties
    {
        [HideInInspector] _UsePixelProgram ("Use pixel program", Integer) = 0
        [HideInInspector] _LiberaReadsLodFade ("The pixel program reads LOD Fade", Integer) = 0
        [HideInInspector] _StepCount ("Pixel program steps", Integer) = 0
        [HideInInspector] _ResultInput ("Pixel program result", Integer) = 0
        _MainTex ("Generated texture", 2D) = "white" {}
        _Emission ("Emission", Float) = 1
        [HideInInspector] _SrcBlend ("Source blend", Float) = 5
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlend ("Destination blend", Float) = 10
        [HideInInspector] _ZWrite ("Depth write", Float) = 0
        [HideInInspector] _LiberaSurface ("Opaque or masked", Float) = -2
        [HideInInspector] _LiberaFog ("Receives fog", Float) = 0
        [Enum(UnityEngine.Rendering.CullMode)] _Cull ("Cull", Float) = 0
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Transparent" "RenderType"="Transparent" }
        Cull [_Cull] ZWrite [_ZWrite] Blend [_SrcBlend] [_DstBlend]
        HLSLINCLUDE
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "../LiberaGpuModel.hlsl"
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            CBUFFER_START(UnityPerMaterial)
            float _Emission;
            CBUFFER_END
            #include "LiberaPixelProgram.hlsl"
            #include "LiberaModelParticle.hlsl"
#if defined(LIBERA_MOVING)
            #include "LiberaModelMovement.hlsl"
#endif
            #include "LiberaEngineMesh.hlsl"
            #include "LiberaSceneView.hlsl"
            int _UsePixelProgram;
            float4 _LiberaLodFade; // quality-lod.md 8.2.9: 1 - fade, 1 - progress, direction
            struct Vertex { float4 position : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; float4 color : COLOR;
#if defined(LIBERA_MOVING)
                float2 column : TEXCOORD1; // #351: where the vertex is in the texture of its Vertex Animation
#endif
                UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct Pixel { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR; float3 view : TEXCOORD1;
                nointerpolation float4 standard : TEXCOORD2; nointerpolation float4 custom0 : TEXCOORD3;
                nointerpolation float4 custom1 : TEXCOORD4; nointerpolation float4 custom2 : TEXCOORD5; float3 normal : TEXCOORD6;
                UNITY_VERTEX_OUTPUT_STEREO };
            Pixel vert(Vertex input)
            {
                UNITY_SETUP_INSTANCE_ID(input);
                Pixel output;
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(output);
                float3 local = input.position.xyz;
#if defined(LIBERA_MOVING)
                LiberaMoveModel(LiberaParameterRead(float4(0, 0, 0, 0), 20u, float4(0, 0, 0, 0)).z, input.column, local, input.normal); // 20: kLbVertexAnimationChannel
#endif
                output.position = TransformObjectToHClip(local);
                output.view = TransformWorldToView(TransformObjectToWorld(local)); output.normal = LiberaViewNormal(input.normal);
                output.uv = LiberaMeshUv(input.uv); output.color = LiberaMeshColor(input.color) * LiberaGpuModelCustomData();
                LiberaModelParticle(float4(0, 0, 0, 0), output.standard, output.custom0, output.custom1, output.custom2); return output;
            }
            half4 frag(Pixel input) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input);
                ParticleMaterialValues particle;
                particle.standard=input.standard; particle.custom0=input.custom0; particle.custom1=input.custom1; particle.custom2=input.custom2;
                particle.custom3=float4(0,0,0,0);
                particle.color=input.color;
                particle.spriteCurrent=particle.spriteNext=particle.spriteTime=float4(0,0,0,0);
                particle.view=LiberaSceneView(input.position,input.view);
                particle.lodFade=_LiberaLodFade;
                particle.normal=input.normal; particle.toward=LiberaViewToward(input.view);
                LIBERA_SURFACE_AXES(particle, input.view)
                float4 value=(_UsePixelProgram!=0?EvaluatePixel(input.uv,particle):SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, input.uv))*input.color;
                return half4(LiberaFog(value.rgb * _Emission, input.view), LiberaSurfaceAlpha(value.a) * LiberaWater(input.position, input.view));
            }
            // #343: the opaque scene's depth and normals, before it is shaded; only an opaque or masked material is there.
            half4 depth(Pixel input) : SV_Target { UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input); if (_LiberaSurface >= 0.0) frag(input); return input.position.z; }
            half4 normals(Pixel input) : SV_Target { UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input); if (_LiberaSurface >= 0.0) frag(input); return LiberaSurfaceNormal(input.view); }
        ENDHLSL
        Pass
        {
            Tags { "LightMode"="UniversalForwardOnly" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_fog
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #pragma multi_compile_local_vertex _ LIBERA_MOVING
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
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #pragma multi_compile_local_vertex _ LIBERA_MOVING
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
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #pragma multi_compile_local_vertex _ LIBERA_MOVING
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
            #pragma multi_compile_fragment _ _GBUFFER_NORMALS_OCT
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #pragma multi_compile_local_vertex _ LIBERA_MOVING
            ENDHLSL
        }
    }
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" }
        Cull [_Cull] ZWrite [_ZWrite] Blend [_SrcBlend] [_DstBlend]
        CGINCLUDE
            #include "UnityCG.cginc"
            #include "../LiberaGpuModel.hlsl"
            sampler2D _MainTex;
            float _Emission;
            #include "LiberaPixelProgram.hlsl"
            #include "LiberaModelParticle.hlsl"
#if defined(LIBERA_MOVING)
            #include "LiberaModelMovement.hlsl"
#endif
            #include "LiberaEngineMesh.hlsl"
            #include "LiberaSceneView.hlsl"
            int _UsePixelProgram;
            float4 _LiberaLodFade; // quality-lod.md 8.2.9: 1 - fade, 1 - progress, direction
            struct Vertex { float4 position : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; float4 color : COLOR;
#if defined(LIBERA_MOVING)
                float2 column : TEXCOORD1; // #351: where the vertex is in the texture of its Vertex Animation
#endif
                UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct Pixel { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR; float3 view : TEXCOORD1;
                nointerpolation float4 standard : TEXCOORD2; nointerpolation float4 custom0 : TEXCOORD3;
                nointerpolation float4 custom1 : TEXCOORD4; nointerpolation float4 custom2 : TEXCOORD5; float3 normal : TEXCOORD6;
                UNITY_VERTEX_OUTPUT_STEREO };
            Pixel vert(Vertex input)
            {
                UNITY_SETUP_INSTANCE_ID(input);
                Pixel output;
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(output);
#if defined(LIBERA_MOVING)
                LiberaMoveModel(LiberaParameterRead(float4(0, 0, 0, 0), 20u, float4(0, 0, 0, 0)).z, input.column, input.position.xyz, input.normal); // 20: kLbVertexAnimationChannel
#endif
                float4 local = float4(input.position.xyz, 1);
                output.position=UnityObjectToClipPos(local);
                output.view=UnityObjectToViewPos(local); output.normal=LiberaViewNormal(input.normal);
                output.uv=LiberaMeshUv(input.uv); output.color=LiberaMeshColor(input.color)*LiberaGpuModelCustomData();
                LiberaModelParticle(float4(0, 0, 0, 0), output.standard, output.custom0, output.custom1, output.custom2); return output;
            }
            half4 frag(Pixel input) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input);
                ParticleMaterialValues particle;
                particle.standard=input.standard; particle.custom0=input.custom0; particle.custom1=input.custom1; particle.custom2=input.custom2;
                particle.custom3=float4(0,0,0,0);
                particle.color=input.color;
                particle.spriteCurrent=particle.spriteNext=particle.spriteTime=float4(0,0,0,0);
                particle.view=LiberaSceneView(input.position,input.view);
                particle.lodFade=_LiberaLodFade;
                particle.normal=input.normal; particle.toward=LiberaViewToward(input.view);
                LIBERA_SURFACE_AXES(particle, input.view)
                float4 value=(_UsePixelProgram!=0?EvaluatePixel(input.uv,particle):tex2D(_MainTex,input.uv))*input.color;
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
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #pragma multi_compile_local_vertex _ LIBERA_MOVING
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
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #pragma multi_compile_local_vertex _ LIBERA_MOVING
            #include "LiberaShadowPass.hlsl"
            ENDCG
        }
    }
}
