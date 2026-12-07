Shader "LiberaFx/CPU Particle"
{
    Properties
    {
        [HideInInspector] _UsePixelProgram ("Use pixel program", Integer) = 0
        [HideInInspector] _OperationCount ("Pixel operation count", Integer) = 0
        [HideInInspector] _OutputRegister ("Pixel output register", Integer) = 0
        [HideInInspector] _Emission ("Emission", Float) = 1
        _MainTex ("Texture", 2D) = "white" {}
        [HideInInspector] _SrcBlend ("Source Blend", Float) = 5
        [HideInInspector] _DstBlend ("Destination Blend", Float) = 10
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Transparent" "RenderType"="Transparent" "DisableBatching"="True" }
        Blend [_SrcBlend] [_DstBlend]
        ZWrite Off
        Cull Off
        Pass
        {
            Tags { "LightMode"="UniversalForward" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            #include "LiberaParticleCustom.hlsl"
            #include "LiberaPixelProgram.hlsl"
            int _UsePixelProgram; float _Emission;
            struct Vertex { float4 vertex : POSITION; float2 uv : TEXCOORD0; float2 offset : TEXCOORD1; float4 color : COLOR; float4 standard : TEXCOORD2; float4 custom0 : TEXCOORD3; float4 custom1 : TEXCOORD4; float4 custom2 : TEXCOORD5; float4 custom3 : TEXCOORD6; float2 particleIndex : TEXCOORD7; };
            struct Pixel { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR; float4 standard : TEXCOORD2; float4 custom0 : TEXCOORD3; float4 custom1 : TEXCOORD4; float4 custom2 : TEXCOORD5; float4 custom3 : TEXCOORD6; float2 particleIndex : TEXCOORD7; };
            Pixel vert(Vertex input)
            {
                Pixel output;
                float3 viewCenter = TransformWorldToView(TransformObjectToWorld(input.vertex.xyz));
                output.position = TransformWViewToHClip(float3(viewCenter.xy + input.offset, viewCenter.z));
                output.uv = input.uv;
                output.color = input.color;
                output.particleIndex=input.particleIndex; output.standard=input.standard; output.custom0=input.custom0; output.custom1=input.custom1; output.custom2=input.custom2; output.custom3=input.custom3;
                return output;
            }
            half4 frag(Pixel input) : SV_Target { ParticleMaterialValues particle;
                particle.index=input.particleIndex.x; particle.standard=input.standard; particle.color=input.color;
                particle.custom0=input.custom0; particle.custom1=input.custom1; particle.custom2=input.custom2; particle.custom3=input.custom3;
                float4 value=_UsePixelProgram!=0?EvaluatePixel(input.uv,particle):SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, input.uv);
                if (_UsePixelProgram!=0) value.rgb*=_Emission;
                return value*input.color; }
            ENDHLSL
        }
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.high-definition" }
        Tags { "RenderPipeline"="HDRenderPipeline" "Queue"="Transparent" "RenderType"="Transparent" "DisableBatching"="True" }
        Blend [_SrcBlend] [_DstBlend]
        ZWrite Off
        Cull Off
        Pass
        {
            Tags { "LightMode"="ForwardOnly" }
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.unity.render-pipelines.high-definition/Runtime/ShaderLibrary/ShaderVariables.hlsl"
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            #include "LiberaParticleCustom.hlsl"
            #include "LiberaPixelProgram.hlsl"
            int _UsePixelProgram; float _Emission;
            struct Vertex { float4 vertex : POSITION; float2 uv : TEXCOORD0; float2 offset : TEXCOORD1; float4 color : COLOR; float4 standard : TEXCOORD2; float4 custom0 : TEXCOORD3; float4 custom1 : TEXCOORD4; float4 custom2 : TEXCOORD5; float4 custom3 : TEXCOORD6; float2 particleIndex : TEXCOORD7; };
            struct Pixel { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR; float4 standard : TEXCOORD2; float4 custom0 : TEXCOORD3; float4 custom1 : TEXCOORD4; float4 custom2 : TEXCOORD5; float4 custom3 : TEXCOORD6; float2 particleIndex : TEXCOORD7; };
            Pixel vert(Vertex input)
            {
                Pixel output;
                float3 viewCenter = TransformWorldToView(TransformObjectToWorld(input.vertex.xyz));
                output.position = TransformWViewToHClip(float3(viewCenter.xy + input.offset, viewCenter.z));
                output.uv = input.uv;
                output.color = input.color;
                output.particleIndex=input.particleIndex; output.standard=input.standard; output.custom0=input.custom0; output.custom1=input.custom1; output.custom2=input.custom2; output.custom3=input.custom3;
                return output;
            }
            float4 frag(Pixel input) : SV_Target { ParticleMaterialValues particle;
                particle.index=input.particleIndex.x; particle.standard=input.standard; particle.color=input.color;
                particle.custom0=input.custom0; particle.custom1=input.custom1; particle.custom2=input.custom2; particle.custom3=input.custom3;
                float4 value=_UsePixelProgram!=0?EvaluatePixel(input.uv,particle):SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, input.uv);
                if (_UsePixelProgram!=0) value.rgb*=_Emission;
                return value*input.color; }
            ENDHLSL
        }
    }
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" "DisableBatching"="True" }
        Blend [_SrcBlend] [_DstBlend]
        ZWrite Off
        Cull Off
        Pass
        {
            CGPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #include "UnityCG.cginc"
            sampler2D _MainTex;
            #include "LiberaParticleCustom.hlsl"
            #include "LiberaPixelProgram.hlsl"
            int _UsePixelProgram; float _Emission;
            struct Vertex
            {
                float4 vertex : POSITION;
                float2 uv : TEXCOORD0;
                float2 offset : TEXCOORD1;
                float4 color : COLOR;
                float4 standard : TEXCOORD2; float4 custom0 : TEXCOORD3; float4 custom1 : TEXCOORD4; float4 custom2 : TEXCOORD5; float4 custom3 : TEXCOORD6;
                float2 particleIndex : TEXCOORD7;
            };
            struct Pixel
            {
                float4 position : SV_POSITION;
                float2 uv : TEXCOORD0;
                float4 color : COLOR;
                float4 standard : TEXCOORD2; float4 custom0 : TEXCOORD3; float4 custom1 : TEXCOORD4; float4 custom2 : TEXCOORD5; float4 custom3 : TEXCOORD6;
                float2 particleIndex : TEXCOORD7;
            };
            Pixel vert(Vertex input)
            {
                Pixel output;
                float3 viewCenter = UnityObjectToViewPos(input.vertex.xyz);
                output.position = mul(UNITY_MATRIX_P, float4(viewCenter.xy + input.offset, viewCenter.z, 1));
                output.uv = input.uv;
                output.color = input.color;
                output.particleIndex=input.particleIndex; output.standard=input.standard; output.custom0=input.custom0; output.custom1=input.custom1; output.custom2=input.custom2; output.custom3=input.custom3;
                return output;
            }
            float4 frag(Pixel input) : SV_Target { ParticleMaterialValues particle;
                particle.index=input.particleIndex.x; particle.standard=input.standard; particle.color=input.color;
                particle.custom0=input.custom0; particle.custom1=input.custom1; particle.custom2=input.custom2; particle.custom3=input.custom3;
                float4 value=_UsePixelProgram!=0?EvaluatePixel(input.uv,particle):tex2D(_MainTex, input.uv);
                if (_UsePixelProgram!=0) value.rgb*=_Emission;
                return value*input.color; }
            ENDCG
        }
    }
}
