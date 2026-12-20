// The built-in default material of a Metaball Renderer (docs/design/metaball-renderer.md): opaque, lit,
// coloured by the surface's vertex colour (the Render Graph Color blended across the metaballs). URP and the
// Built-in pipeline light it with the main directional light and ambient light; HDRP with a headlight
// (the view direction) and a constant ambient term.
Shader "Libera/Metaball"
{
    Properties
    {
        _Color ("Tint", Color) = (1,1,1,1)
        _Ambient ("Ambient", Range(0, 1)) = 0.25
        // Opaque (One Zero); a render target slot sets its own blend (#132).
        [HideInInspector] _BlendOp ("Blend operation", Float) = 0
        [HideInInspector] _SrcBlend ("Source blend", Float) = 1
        [HideInInspector] _DstBlend ("Destination blend", Float) = 0
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Geometry" "RenderType"="Opaque" }
        Pass
        {
            Tags { "LightMode"="UniversalForwardOnly" } // also drawn under Deferred, which has no UniversalForward pass for opaque
            Cull Back ZWrite On BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"
            CBUFFER_START(UnityPerMaterial)
            float4 _Color;
            float _Ambient;
            CBUFFER_END
            struct Vertex { float4 position : POSITION; float3 normal : NORMAL; float4 color : COLOR; };
            struct Pixel { float4 position : SV_POSITION; float3 normal : TEXCOORD0; float4 color : COLOR; };
            Pixel vert(Vertex input)
            {
                Pixel output;
                output.position = TransformObjectToHClip(input.position.xyz);
                output.normal = TransformObjectToWorldNormal(input.normal);
                output.color = input.color * _Color;
                return output;
            }
            half4 frag(Pixel input) : SV_Target
            {
                Light light = GetMainLight();
                float diffuse = saturate(dot(normalize(input.normal), light.direction));
                float3 lit = input.color.rgb * (_Ambient + (1 - _Ambient) * diffuse * light.color);
                return half4(lit, input.color.a);
            }
            ENDHLSL
        }
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.high-definition" }
        Tags { "RenderPipeline"="HDRenderPipeline" "Queue"="Geometry" "RenderType"="Opaque" }
        Pass
        {
            Tags { "LightMode"="ForwardOnly" }
            Cull Back ZWrite On BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
            HLSLPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
            #include "Packages/com.unity.render-pipelines.high-definition/Runtime/ShaderLibrary/ShaderVariables.hlsl"
            CBUFFER_START(UnityPerMaterial)
            float4 _Color;
            float _Ambient;
            CBUFFER_END
            struct Vertex { float4 position : POSITION; float3 normal : NORMAL; float4 color : COLOR; };
            struct Pixel { float4 position : SV_POSITION; float3 normal : TEXCOORD0; float3 world : TEXCOORD1; float4 color : COLOR; };
            Pixel vert(Vertex input)
            {
                Pixel output;
                float3 world = TransformObjectToWorld(input.position.xyz);
                output.position = TransformWorldToHClip(world);
                output.world = world;
                output.normal = TransformObjectToWorldNormal(input.normal);
                output.color = input.color * _Color;
                return output;
            }
            float4 frag(Pixel input) : SV_Target
            {
                float3 view = normalize(GetWorldSpaceViewDir(input.world));
                float diffuse = saturate(dot(normalize(input.normal), view));
                return float4(input.color.rgb * (_Ambient + (1 - _Ambient) * diffuse), input.color.a);
            }
            ENDHLSL
        }
    }
    SubShader
    {
        Tags { "Queue"="Geometry" "RenderType"="Opaque" }
        Pass
        {
            Tags { "LightMode"="ForwardBase" }
            Cull Back ZWrite On BlendOp [_BlendOp] Blend [_SrcBlend] [_DstBlend]
            CGPROGRAM
            #pragma target 4.5
            #pragma vertex vert
            #pragma fragment frag
            #include "UnityCG.cginc"
            #include "UnityLightingCommon.cginc"
            float4 _Color;
            float _Ambient;
            struct Vertex { float4 position : POSITION; float3 normal : NORMAL; float4 color : COLOR; };
            struct Pixel { float4 position : SV_POSITION; float3 normal : TEXCOORD0; float4 color : COLOR; };
            Pixel vert(Vertex input)
            {
                Pixel output;
                output.position = UnityObjectToClipPos(input.position);
                output.normal = UnityObjectToWorldNormal(input.normal);
                output.color = input.color * _Color;
                return output;
            }
            float4 frag(Pixel input) : SV_Target
            {
                float3 direction = normalize(_WorldSpaceLightPos0.xyz);
                float diffuse = saturate(dot(normalize(input.normal), direction));
                float3 lit = input.color.rgb * (_Ambient + (1 - _Ambient) * diffuse * _LightColor0.rgb);
                return float4(lit, input.color.a);
            }
            ENDCG
        }
    }
}
