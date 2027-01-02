// #573: the motion vectors of the models of a draw, whatever their materials are (Runtime/Renderer/Model/LiberaModelVelocity.cs). It has no other pass,
// so it is in no picture. The depth is tested in the pixel shader, against what the camera has drawn (LiberaModelVelocity.hlsl).
// AlwaysRenderMotionVectors: to Unity these draws have no matrix, so they would never have moved.
Shader "Libera/Model Motion Vectors"
{
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Geometry" "RenderType"="Opaque" "AlwaysRenderMotionVectors"="true" }
        Pass
        {
            Name "MotionVectors"
            Tags { "LightMode"="MotionVectors" }
            Cull Off ZWrite Off ZTest Always ColorMask RG
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #pragma multi_compile_local_vertex _ LIBERA_MOVING
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/DeclareDepthTexture.hlsl"
            #define LIBERA_NOW_VP _NonJitteredViewProjMatrix
            #define LIBERA_BEFORE_VP _PrevViewProjMatrix
            float LiberaDrawnDepth(float2 pixel) { return LoadSceneDepth(uint2(pixel)); }
            #include "../LiberaGpuModel.hlsl"
            #include "../LiberaParams/Parameters.hlsl"
#if defined(LIBERA_MOVING)
            #include "LiberaModelMovement.hlsl"
#endif
            #include "LiberaModelVelocity.hlsl"
            ENDHLSL
        }
    }
    SubShader
    {
        Tags { "Queue"="Geometry" "RenderType"="Opaque" }
        Pass
        {
            Name "MotionVectors"
            Tags { "LightMode"="MotionVectors" }
            Cull Off ZWrite Off ZTest Always ColorMask RG
            CGPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #pragma multi_compile_local_vertex _ LIBERA_MOVING
            #include "UnityCG.cginc"
            float4x4 _NonJitteredVP, _PreviousVP;
            Texture2D<float> _CameraDepthTexture;
            #define LIBERA_NOW_VP _NonJitteredVP
            #define LIBERA_BEFORE_VP _PreviousVP
            float LiberaDrawnDepth(float2 pixel) { return _CameraDepthTexture.Load(int3(pixel, 0)); }
            #include "../LiberaGpuModel.hlsl"
            #include "../LiberaParams/Parameters.hlsl"
#if defined(LIBERA_MOVING)
            #include "LiberaModelMovement.hlsl"
#endif
            #include "LiberaModelVelocity.hlsl"
            ENDCG
        }
    }
}
