Shader "Hidden/LiberaFxCheck/LOD Fade"
{
    // LiberaLodViewVerification (#380): a material of Unity that shows (1, -LOD Fade direction, 0).
    Properties
    {
        [HideInInspector] _LiberaLodFade ("Libera LOD Fade", Vector) = (0, 0, 0, 0)
    }
    SubShader
    {
        Tags { "RenderType"="Opaque" }
        Pass
        {
            Cull Back // as the materials of the Unreal and Godot checks
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #include "UnityCG.cginc"
            #include "../../../Runtime/LiberaParams/LodFade.hlsl"
            float4 _LiberaLodFade;
            float4 vert(float4 vertex : POSITION) : SV_POSITION { return UnityObjectToClipPos(vertex); }
            float4 frag() : SV_Target { return float4(1, saturate(-LiberaLodFade(_LiberaLodFade).z), 0, 1); }
            ENDCG
        }
    }
}
