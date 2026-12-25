Shader "Libera/Fluid 2D"
{
    Properties
    {
        _MainTex ("Dye", 2D) = "black" {}
        _LiberaFluidFields ("Velocity, density/depth, temperature", 2D) = "black" {}
        _LiberaFluidModel ("Simulation model", Float) = 0
        _LiberaFluidInitialDepth ("Rest depth", Float) = .25
        _LiberaFluidIgnition ("Ignition temperature", Float) = .5
        _ExposureCompensation ("Exposure compensation", Float) = 0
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
            #include "LiberaFluid2DShading.hlsl"
            #include "../LiberaParams/Exposure.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            TEXTURE2D(_LiberaFluidFields); SAMPLER(sampler_LiberaFluidFields);
            float4 _LiberaFluidFields_TexelSize;
            float _LiberaFluidModel, _LiberaFluidInitialDepth, _LiberaFluidIgnition, _ExposureCompensation;
            struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; };
            struct v2f { float4 vertex : SV_POSITION; float2 uv : TEXCOORD0; float3 world : TEXCOORD1; float3 normal : TEXCOORD2; };
            float depthAt(float2 uv) { return SAMPLE_TEXTURE2D_LOD(_LiberaFluidFields, sampler_LiberaFluidFields, saturate(uv), 0).b; }
            v2f vert(appdata v)
            {
                v2f o;
                float3 normal = float3(0, 0, 1);
                if (_LiberaFluidModel > 1.5 && _LiberaFluidModel < 2.5)
                {
                    v.vertex.y += depthAt(v.uv) - _LiberaFluidInitialDepth;
                    float2 texel = _LiberaFluidFields_TexelSize.xy;
                    float2 slope = LiberaFluid2DSlope(depthAt(v.uv - float2(texel.x, 0)), depthAt(v.uv + float2(texel.x, 0)),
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
                // The look is the shader SDK module fluid-2d-shading (Unity's axes are those of the effect).
                float4 dye = SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, i.uv);
                float4 field = SAMPLE_TEXTURE2D(_LiberaFluidFields, sampler_LiberaFluidFields, i.uv);
                float3 view = GetWorldSpaceNormalizeViewDir(i.world); // toward the viewer; the rays of an orthographic camera are parallel
                float4 shaded = LiberaFluid2DShade(dye, field, (uint)(_LiberaFluidModel + .5), _LiberaFluidIgnition,
                    normalize(i.normal), view, LiberaFluid2DLight());
                return half4(LiberaExposure(shaded.rgb, _ExposureCompensation), shaded.a);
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
            #include "LiberaFluid2DShading.hlsl"
            #include "../LiberaParams/Exposure.hlsl"
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.unity.render-pipelines.high-definition/Runtime/ShaderLibrary/ShaderVariables.hlsl"
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            TEXTURE2D(_LiberaFluidFields); SAMPLER(sampler_LiberaFluidFields);
            float4 _LiberaFluidFields_TexelSize;
            float _LiberaFluidModel, _LiberaFluidInitialDepth, _LiberaFluidIgnition, _ExposureCompensation;
            struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; };
            struct v2f { float4 vertex : SV_POSITION; float2 uv : TEXCOORD0; float3 world : TEXCOORD1; float3 normal : TEXCOORD2; };
            float depthAt(float2 uv) { return SAMPLE_TEXTURE2D_LOD(_LiberaFluidFields, sampler_LiberaFluidFields, saturate(uv), 0).b; }
            v2f vert(appdata v)
            {
                v2f o;
                float3 normal = float3(0, 0, 1);
                if (_LiberaFluidModel > 1.5 && _LiberaFluidModel < 2.5)
                {
                    v.vertex.y += depthAt(v.uv) - _LiberaFluidInitialDepth;
                    float2 texel = _LiberaFluidFields_TexelSize.xy;
                    float2 slope = LiberaFluid2DSlope(depthAt(v.uv - float2(texel.x, 0)), depthAt(v.uv + float2(texel.x, 0)),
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
                // The look is the shader SDK module fluid-2d-shading (Unity's axes are those of the effect).
                float4 dye = SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, i.uv);
                float4 field = SAMPLE_TEXTURE2D(_LiberaFluidFields, sampler_LiberaFluidFields, i.uv);
                float3 view = GetWorldSpaceNormalizeViewDir(i.world); // toward the viewer; the rays of an orthographic camera are parallel
                float4 shaded = LiberaFluid2DShade(dye, field, (uint)(_LiberaFluidModel + .5), _LiberaFluidIgnition,
                    normalize(i.normal), view, LiberaFluid2DLight());
                return half4(LiberaExposure(shaded.rgb, _ExposureCompensation), shaded.a);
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
            #include "LiberaFluid2DShading.hlsl"
            #include "../LiberaParams/Exposure.hlsl"
            #include "UnityCG.cginc"
            sampler2D _MainTex;
            sampler2D _LiberaFluidFields;
            float4 _LiberaFluidFields_TexelSize;
            float _LiberaFluidModel, _LiberaFluidInitialDepth, _LiberaFluidIgnition, _ExposureCompensation;
            struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; };
            struct v2f { float4 vertex : SV_POSITION; float2 uv : TEXCOORD0; float3 world : TEXCOORD1; float3 normal : TEXCOORD2; };
            float depthAt(float2 uv) { return tex2Dlod(_LiberaFluidFields, float4(saturate(uv), 0, 0)).b; }
            v2f vert(appdata v)
            {
                v2f o;
                float3 normal = float3(0, 0, 1);
                if (_LiberaFluidModel > 1.5 && _LiberaFluidModel < 2.5)
                {
                    v.vertex.y += depthAt(v.uv) - _LiberaFluidInitialDepth;
                    float2 texel = _LiberaFluidFields_TexelSize.xy;
                    float2 slope = LiberaFluid2DSlope(depthAt(v.uv - float2(texel.x, 0)), depthAt(v.uv + float2(texel.x, 0)),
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
                // The look is the shader SDK module fluid-2d-shading (Unity's axes are those of the effect).
                float4 dye = tex2D(_MainTex, i.uv);
                float4 field = tex2D(_LiberaFluidFields, i.uv);
                // Toward the viewer: an orthographic camera's rays are parallel.
                float3 view = normalize(unity_OrthoParams.w > .5 ? UNITY_MATRIX_V[2].xyz : _WorldSpaceCameraPos.xyz - i.world);
                float4 shaded = LiberaFluid2DShade(dye, field, (uint)(_LiberaFluidModel + .5), _LiberaFluidIgnition,
                    normalize(i.normal), view, LiberaFluid2DLight());
                return half4(LiberaExposure(shaded.rgb, _ExposureCompensation), shaded.a);
            }
            ENDCG
        }
    }
}
