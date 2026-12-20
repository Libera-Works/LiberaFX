// The built-in LIBERA FX sprite material (docs/design/sprite-materials.md): builtin:default-sprite-alpha and
// builtin:default-sprite-additive (texture parameter "Texture" = _MainTex), and Procedural Materials on
// sprites. Sprites draw the built-in unit quad by procedural instancing (LiberaSprite.hlsl); Engine
// Materials for sprites follow the same include.
Shader "Libera/Sprite"
{
    Properties
    {
        _MainTex ("Texture", 2D) = "white" {}
        [HideInInspector] _UsePixelProgram ("Use pixel program", Integer) = 0
        [HideInInspector] _LiberaReadsLodFade ("The pixel program reads LOD Fade", Integer) = 0
        [HideInInspector] _OperationCount ("Pixel operation count", Integer) = 0
        [HideInInspector] _OutputRegister ("Pixel output register", Integer) = 0
        [HideInInspector] _Emission ("Emission", Float) = 1
        [HideInInspector] _LiberaSoftDistance ("Soft distance (m)", Float) = 0
        [HideInInspector] _LiberaCameraFade ("Camera fade start, length (m)", Vector) = (0, 0, 0, 0)
        [HideInInspector] _BlendOp ("Blend Operation", Float) = 0
        [HideInInspector] _SrcBlend ("Source Blend", Float) = 5
        [HideInInspector] _DstBlend ("Destination Blend", Float) = 10
        [HideInInspector] _ZWrite ("Depth write", Float) = 0
        [HideInInspector] _LiberaSurface ("Opaque or masked", Float) = -2
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Transparent" "RenderType"="Transparent" "IgnoreProjector"="True" }
        BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
        ZWrite [_ZWrite]
        Cull Off
        Pass
        {
            Tags { "LightMode"="UniversalForwardOnly" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex LiberaSpriteVertex
            #pragma fragment LiberaSpriteFragment
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaSpriteSetup
            #pragma multi_compile_local _ LIBERA_GPU_SPRITE
            #pragma multi_compile_local _ LIBERA_GPU_COMMITTED_GENERATION
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #define LIBERA_SPRITE_CLIP(p) TransformObjectToHClip(p)
            #include "LiberaSpritePass.hlsl"
            ENDHLSL
        }
        Pass
        {
            Tags { "LightMode"="DepthOnly" }
            Blend Off ZWrite On ColorMask R
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex LiberaSpriteVertex
            #pragma fragment LiberaSpriteDepth
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaSpriteSetup
            #pragma multi_compile_local _ LIBERA_GPU_SPRITE
            #pragma multi_compile_local _ LIBERA_GPU_COMMITTED_GENERATION
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #define LIBERA_SPRITE_CLIP(p) TransformObjectToHClip(p)
            #include "LiberaSpritePass.hlsl"
            ENDHLSL
        }
        Pass
        {
            Tags { "LightMode"="DepthNormalsOnly" }
            Blend Off ZWrite On
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex LiberaSpriteVertex
            #pragma fragment LiberaSpriteNormals
            #pragma multi_compile_fragment _ _GBUFFER_NORMALS_OCT
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaSpriteSetup
            #pragma multi_compile_local _ LIBERA_GPU_SPRITE
            #pragma multi_compile_local _ LIBERA_GPU_COMMITTED_GENERATION
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #define LIBERA_SPRITE_CLIP(p) TransformObjectToHClip(p)
            #include "LiberaSpritePass.hlsl"
            ENDHLSL
        }
    }
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" "IgnoreProjector"="True" }
        BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
        ZWrite [_ZWrite]
        Cull Off
        Pass
        {
            CGPROGRAM
            #pragma target 4.5
            #pragma vertex LiberaSpriteVertex
            #pragma fragment LiberaSpriteFragment
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaSpriteSetup
            #pragma multi_compile_local _ LIBERA_GPU_SPRITE
            #pragma multi_compile_local _ LIBERA_GPU_COMMITTED_GENERATION
            #include "UnityCG.cginc"
            #define LIBERA_SPRITE_CLIP(p) UnityObjectToClipPos(p)
            #include "LiberaSpritePass.hlsl"
            ENDCG
        }
    }
}
