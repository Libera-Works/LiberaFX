Shader "Hidden/LiberaFx/Verification/Exposure"
{
    // #284: a project's own unlit material that takes the camera's exposure out with LiberaParams/Exposure.hlsl.
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" }
        Cull Off
        ZWrite Off
        Pass
        {
            HLSLPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #include "UnityCG.cginc"
            #include "../../../Runtime/LiberaParams/Exposure.hlsl"

            float4 vert(float4 vertex : POSITION) : SV_POSITION { return UnityObjectToClipPos(vertex); }
            float4 frag() : SV_Target { return float4(LiberaExposure(float3(0.2, 0.1, 0.05), 1.0), 1.0); }
            ENDHLSL
        }
    }
}
