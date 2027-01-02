Shader "Hidden/LiberaFx/Verification/Velocity"
{
    // #573: what URP has as motion vectors. Red and green: half plus 128 times the vector; blue: something is there.
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" }
        Cull Off ZWrite Off ZTest Always
        Pass
        {
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/DeclareDepthTexture.hlsl"
            TEXTURE2D_X(_MotionVectorTexture);

            float4 vert(uint id : SV_VertexID) : SV_POSITION { return GetFullScreenTriangleVertexPosition(id); }
            float4 frag(float4 position : SV_POSITION) : SV_Target
            {
                float2 velocity = LOAD_TEXTURE2D_X(_MotionVectorTexture, uint2(position.xy)).xy;
                float depth = LoadSceneDepth(uint2(position.xy));
#if !UNITY_REVERSED_Z
                depth = 1.0 - depth;
#endif
                return float4(saturate(0.5 + velocity * 128.0), depth > 0.0 ? 1.0 : 0.0, 1.0);
            }
            ENDHLSL
        }
    }
}
