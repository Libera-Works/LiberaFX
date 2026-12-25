// #526, docs/design/post-process.md. The values come from the Libera Fx Post Process Controller.
Shader "Libera/Post Process/Radial Blur"
{
    Properties { [HideInInspector] _MainTex("", 2D) = "" {} }
    SubShader
    {
        Pass
        {
            PackageRequirements { "com.unity.render-pipelines.universal": "17.0" }
            Name "Radial Blur"
            ZTest Always ZWrite Off Cull Off
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #include "LiberaPostScreen.hlsl"
            float4 Frag(Varyings input) : SV_Target
            {
                LIBERA_POST_EYE(input);
                float2 uv = LiberaScreenUv(input);
                return LiberaPostRadialBlur(uv, _LiberaRadialBlurStrength, _LiberaRadialBlurCenter.xy);
            }
            ENDHLSL
        }
        Pass
        {
            Name "Built-in"
            ZTest Always ZWrite Off Cull Off
            HLSLPROGRAM
            #pragma vertex Vert
            #pragma fragment Frag
            #define LIBERA_POST_BUILTIN
            #include "LiberaPostScreen.hlsl"
            float4 Frag(Varyings input) : SV_Target
            {
                LIBERA_POST_EYE(input);
                float2 uv = LiberaScreenUv(input);
                return LiberaPostRadialBlur(uv, _LiberaRadialBlurStrength, _LiberaRadialBlurCenter.xy);
            }
            ENDHLSL
        }
    }
}
