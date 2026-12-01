Shader "LiberaFx/Private/CpuRibbonVertexColorDiagnostic"
{
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" }
        Pass
        {
            Name "LIBERA_CPU_RIBBON_DIAGNOSTIC"
            Blend SrcAlpha OneMinusSrcAlpha
            ZWrite Off
            ZTest LEqual
            Cull Off
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #include "UnityCG.cginc"
            struct Input { float4 position : POSITION; float4 color : COLOR; };
            struct Output { float4 position : SV_POSITION; float4 color : COLOR; };
            Output vert(Input input)
            {
                Output output;
                output.position = UnityObjectToClipPos(input.position);
                output.color = input.color;
                return output;
            }
            fixed4 frag(Output input) : SV_Target { return input.color; }
            ENDCG
        }
    }
}
