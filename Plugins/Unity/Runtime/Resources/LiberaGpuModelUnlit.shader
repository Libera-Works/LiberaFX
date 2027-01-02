// A ready-made material shader for the LiberaFX GPU Model Renderer: unlit, _Color times _MainTex times
// the particle's Render Graph color (LiberaGpuModelCustomData). Your own shaders draw GPU models the
// same way: see LiberaGpuModel.hlsl. It is also the plain look of a model slot without a material (#647), so every build has it.
Shader "Libera/GPU Model Unlit"
{
    Properties
    {
        _MainTex ("Texture", 2D) = "white" {}
        _Color ("Color", Color) = (1,1,1,1)
    }
    SubShader
    {
        Tags { "RenderType"="Opaque" }
        Pass
        {
            CGPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #pragma multi_compile_fog
            #pragma instancing_options procedural:LiberaGpuModelSetup
            #include "UnityCG.cginc"
            #include "../LiberaGpuModel.hlsl"
            sampler2D _MainTex;
            float4 _MainTex_ST;
            float4 _Color;
            struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct v2f { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR; UNITY_FOG_COORDS(1) UNITY_VERTEX_OUTPUT_STEREO };
            v2f vert(appdata v)
            {
                UNITY_SETUP_INSTANCE_ID(v);
                v2f o;
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.position = UnityObjectToClipPos(v.vertex);
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                o.color = LiberaGpuModelCustomData() * _Color;
                UNITY_TRANSFER_FOG(o, o.position);
                return o;
            }
            float4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                float4 color = tex2D(_MainTex, i.uv) * i.color;
                UNITY_APPLY_FOG(i.fogCoord, color);
                return color;
            }
            ENDCG
        }
    }
}
