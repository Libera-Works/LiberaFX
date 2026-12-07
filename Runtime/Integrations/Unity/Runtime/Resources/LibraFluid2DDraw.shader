Shader "Libra/Fluid 2D"
{
    Properties
    {
        _MainTex ("Dye", 2D) = "black" {}
        _LibraFluidFields ("Velocity, density/depth, temperature", 2D) = "black" {}
        _LibraFluidModel ("Simulation model", Float) = 0
        _LibraFluidInitialDepth ("Rest depth", Float) = .25
        _LibraFluidIgnition ("Ignition temperature", Float) = .5
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Transparent" "RenderType"="Transparent" }
        Cull Off ZWrite Off Blend One OneMinusSrcAlpha
        Pass
        {
            Tags { "LightMode"="UniversalForward" }
            HLSLPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 4.5
            #include "LibraFluid2DShading.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            TEXTURE2D(_LibraFluidFields); SAMPLER(sampler_LibraFluidFields);
            float4 _LibraFluidFields_TexelSize;
            float _LibraFluidModel, _LibraFluidInitialDepth, _LibraFluidIgnition;
            struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; };
            struct v2f { float4 vertex : SV_POSITION; float2 uv : TEXCOORD0; float3 world : TEXCOORD1; float3 normal : TEXCOORD2; };
            float depthAt(float2 uv) { return SAMPLE_TEXTURE2D_LOD(_LibraFluidFields, sampler_LibraFluidFields, saturate(uv), 0).b; }
            v2f vert(appdata v)
            {
                v2f o;
                float3 normal = float3(0, 0, 1);
                if (_LibraFluidModel > 1.5 && _LibraFluidModel < 2.5)
                {
                    v.vertex.y += depthAt(v.uv) - _LibraFluidInitialDepth;
                    float2 texel = _LibraFluidFields_TexelSize.xy;
                    float2 slope = LibraFluid2DSlope(depthAt(v.uv - float2(texel.x, 0)), depthAt(v.uv + float2(texel.x, 0)),
                        depthAt(v.uv - float2(0, texel.y)), depthAt(v.uv + float2(0, texel.y)), texel, float2(1, 1));
                    normal = normalize(float3(-slope.x, 1, -slope.y));
                }
                o.vertex = TransformObjectToHClip(v.vertex.xyz); o.uv = v.uv;
                o.world = TransformObjectToWorld(v.vertex.xyz);
                o.normal = TransformObjectToWorldNormal(normal);
                return o;
            }
            half4 frag(v2f i) : SV_Target
            {
                // The look is the shader SDK module fluid-2d-shading (Unity is Y up).
                float4 dye = SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, i.uv);
                float4 field = SAMPLE_TEXTURE2D(_LibraFluidFields, sampler_LibraFluidFields, i.uv);
                float3 view = normalize(GetCameraPositionWS() - i.world);
                return half4(LibraFluid2DShade(dye, field, (uint)(_LibraFluidModel + .5), _LibraFluidIgnition,
                    normalize(i.normal), view, normalize(float3(.3, .8, .5))));
            }
            ENDHLSL
        }
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.high-definition" }
        Tags { "RenderPipeline"="HDRenderPipeline" "Queue"="Transparent" "RenderType"="Transparent" }
        Cull Off ZWrite Off Blend One OneMinusSrcAlpha
        Pass
        {
            Tags { "LightMode"="ForwardOnly" }
            HLSLPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 4.5
            #include "LibraFluid2DShading.hlsl"
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.unity.render-pipelines.high-definition/Runtime/ShaderLibrary/ShaderVariables.hlsl"
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            TEXTURE2D(_LibraFluidFields); SAMPLER(sampler_LibraFluidFields);
            float4 _LibraFluidFields_TexelSize;
            float _LibraFluidModel, _LibraFluidInitialDepth, _LibraFluidIgnition;
            struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; };
            struct v2f { float4 vertex : SV_POSITION; float2 uv : TEXCOORD0; float3 world : TEXCOORD1; float3 normal : TEXCOORD2; };
            float depthAt(float2 uv) { return SAMPLE_TEXTURE2D_LOD(_LibraFluidFields, sampler_LibraFluidFields, saturate(uv), 0).b; }
            v2f vert(appdata v)
            {
                v2f o;
                float3 normal = float3(0, 0, 1);
                if (_LibraFluidModel > 1.5 && _LibraFluidModel < 2.5)
                {
                    v.vertex.y += depthAt(v.uv) - _LibraFluidInitialDepth;
                    float2 texel = _LibraFluidFields_TexelSize.xy;
                    float2 slope = LibraFluid2DSlope(depthAt(v.uv - float2(texel.x, 0)), depthAt(v.uv + float2(texel.x, 0)),
                        depthAt(v.uv - float2(0, texel.y)), depthAt(v.uv + float2(0, texel.y)), texel, float2(1, 1));
                    normal = normalize(float3(-slope.x, 1, -slope.y));
                }
                o.vertex = TransformObjectToHClip(v.vertex.xyz); o.uv = v.uv;
                o.world = TransformObjectToWorld(v.vertex.xyz);
                o.normal = TransformObjectToWorldNormal(normal);
                return o;
            }
            half4 frag(v2f i) : SV_Target
            {
                // The look is the shader SDK module fluid-2d-shading (Unity is Y up).
                float4 dye = SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, i.uv);
                float4 field = SAMPLE_TEXTURE2D(_LibraFluidFields, sampler_LibraFluidFields, i.uv);
                float3 view = normalize(GetCameraPositionWS() - i.world);
                return half4(LibraFluid2DShade(dye, field, (uint)(_LibraFluidModel + .5), _LibraFluidIgnition,
                    normalize(i.normal), view, normalize(float3(.3, .8, .5))));
            }
            ENDHLSL
        }
    }
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" }
        Cull Off ZWrite Off Blend One OneMinusSrcAlpha
        Pass
        {
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 4.5
            #include "LibraFluid2DShading.hlsl"
            #include "UnityCG.cginc"
            sampler2D _MainTex;
            sampler2D _LibraFluidFields;
            float4 _LibraFluidFields_TexelSize;
            float _LibraFluidModel, _LibraFluidInitialDepth, _LibraFluidIgnition;
            struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; };
            struct v2f { float4 vertex : SV_POSITION; float2 uv : TEXCOORD0; float3 world : TEXCOORD1; float3 normal : TEXCOORD2; };
            float depthAt(float2 uv) { return tex2Dlod(_LibraFluidFields, float4(saturate(uv), 0, 0)).b; }
            v2f vert(appdata v)
            {
                v2f o;
                float3 normal = float3(0, 0, 1);
                if (_LibraFluidModel > 1.5 && _LibraFluidModel < 2.5)
                {
                    v.vertex.y += depthAt(v.uv) - _LibraFluidInitialDepth;
                    float2 texel = _LibraFluidFields_TexelSize.xy;
                    float2 slope = LibraFluid2DSlope(depthAt(v.uv - float2(texel.x, 0)), depthAt(v.uv + float2(texel.x, 0)),
                        depthAt(v.uv - float2(0, texel.y)), depthAt(v.uv + float2(0, texel.y)), texel, float2(1, 1));
                    normal = normalize(float3(-slope.x, 1, -slope.y));
                }
                o.vertex = UnityObjectToClipPos(v.vertex); o.uv = v.uv;
                o.world = mul(unity_ObjectToWorld, v.vertex).xyz;
                o.normal = UnityObjectToWorldNormal(normal);
                return o;
            }
            half4 frag(v2f i) : SV_Target
            {
                // The look is the shader SDK module fluid-2d-shading (Unity is Y up).
                float4 dye = tex2D(_MainTex, i.uv);
                float4 field = tex2D(_LibraFluidFields, i.uv);
                float3 view = normalize(_WorldSpaceCameraPos.xyz - i.world);
                return half4(LibraFluid2DShade(dye, field, (uint)(_LibraFluidModel + .5), _LibraFluidIgnition,
                    normalize(i.normal), view, normalize(float3(.3, .8, .5))));
            }
            ENDCG
        }
    }
}
