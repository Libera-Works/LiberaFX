Shader "Libera/GPU Particle Billboard"
{
    Properties
    {
        [HideInInspector] _UsePixelProgram ("Use pixel program", Integer) = 0
        [HideInInspector] _OperationCount ("Pixel operation count", Integer) = 0
        [HideInInspector] _OutputRegister ("Pixel output register", Integer) = 0
        [HideInInspector] _Emission ("Emission", Float) = 1
        _MainTex ("Texture", 2D) = "white" {}
        _LiberaGpuTexturePremultiplied ("Premultiplied texture", Float) = 0
        _LiberaGpuTextureFlipY ("Flip texture Y", Float) = 0
        [HDR] _Color ("Color", Color) = (1,1,1,1)
        _LiberaSpriteEnabled ("Sprite editor animation", Float) = 0
        [HideInInspector] _SrcBlend ("Source Blend", Float) = 5
        [HideInInspector] _DstBlend ("Destination Blend", Float) = 10
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.universal" }
        Tags { "RenderPipeline"="UniversalPipeline" "Queue"="Transparent" "RenderType"="Transparent" }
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
            #pragma multi_compile_local _ LIBERA_GPU_COMMITTED_GENERATION
            #include "Resources/LiberaGpuSelectedFrame.hlsl"
            struct Particle { float4 positionAge; float4 velocityLifetime; float4 color; float4 sizeRotation; uint4 seedAlive; };
            StructuredBuffer<Particle> _LiberaParticles;
            StructuredBuffer<float4> _LiberaSpriteData;
            float _LiberaSpriteEnabled;
            float4 LiberaSpriteRead(uint index) { return _LiberaSpriteData[index]; }
            #include "LiberaParticleSprite.hlsl"
            #include "Resources/LiberaGpuParticleCustom.hlsl"
            #include "Resources/LiberaPixelProgram.hlsl"
            int _UsePixelProgram; float _Emission;
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            float4 _Color;
            float _LiberaGpuTexturePremultiplied, _LiberaGpuTextureFlipY;
            // Render Graph rows (renderer bindings v5): _LiberaRenderStride floats per particle, in
            // effect world space; slots are the float offsets of position, right, up and size, then color.
            StructuredBuffer<float> _LiberaRenderOutputs;
            uint _LiberaRenderStride;
            float4 _LiberaRenderSlots;
            uint _LiberaRenderColorSlot;
            float4x4 _LiberaEffectToWorld;
            float3 LiberaRenderVector(uint index) { return float3(_LiberaRenderOutputs[index], _LiberaRenderOutputs[index + 1], _LiberaRenderOutputs[index + 2]); }
            struct Input { float4 vertex : POSITION; float2 uv : TEXCOORD0; float2 part : TEXCOORD1; uint instanceID : SV_InstanceID; };
            struct Output { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR0; float4 standard : TEXCOORD2; float4 particleColor : TEXCOORD3; float4 custom0 : TEXCOORD4; nointerpolation uint particleIndex : TEXCOORD5; };
            Output vert(Input v)
            {
                #if defined(LIBERA_GPU_COMMITTED_GENERATION)
                if (!LiberaSelectedFrameReady())
                {
                    Output rejected = (Output)0;
                    rejected.position = float4(2, 2, 2, 1);
                    return rejected;
                }
                #endif
                Particle p = _LiberaParticles[v.instanceID];
                Output o;
                float4 spriteUv=float4(0,0,1,1);float2 spriteOffset=0,spriteScale=1;float spriteAngle=0;
                if (_LiberaSpriteEnabled>0.5) LiberaSpriteSample((uint)v.part.x,p.positionAge.w,spriteUv,spriteOffset,spriteScale,spriteAngle);
                // The sprite quad's vertices span [-0.5, 0.5]; the shared corner is in [-1, 1].
                float2 corner = v.vertex.xy * 2.0;
                // Same contract as every engine: position transformed, directions rotated and normalized,
                // size in effect units scaled by the placement, sprite cell and particle rotation applied
                // around the Render Graph axes.
                uint row = v.instanceID * _LiberaRenderStride;
                float3 rgRight = LiberaRenderVector(row + (uint)_LiberaRenderSlots.y);
                float3 rgUp = LiberaRenderVector(row + (uint)_LiberaRenderSlots.z);
                uint sizeSlot = row + (uint)_LiberaRenderSlots.w;
                float2 rgSize = float2(_LiberaRenderOutputs[sizeSlot], _LiberaRenderOutputs[sizeSlot + 1]);
                float3 center = mul(_LiberaEffectToWorld, float4(LiberaRenderVector(row + (uint)_LiberaRenderSlots.x), 1)).xyz;
                float3 right = mul((float3x3)_LiberaEffectToWorld, rgRight * rsqrt(max(dot(rgRight, rgRight), 1e-20)));
                float3 up = mul((float3x3)_LiberaEffectToWorld, rgUp * rsqrt(max(dot(rgUp, rgUp), 1e-20)));
                float2 units = float2(length(right), length(up));
                right /= max(units.x, 1e-20);
                up /= max(units.y, 1e-20);
                float2 local = LiberaParticleCorner(corner, rgSize * units, p.sizeRotation.z,
                    _LiberaSpriteEnabled > 0.5, spriteOffset, spriteScale, spriteAngle);
                float3 world = center + right * local.x + up * local.y;
                o.position = mul(UNITY_MATRIX_VP, float4(world, 1));
                float2 cellUv = LiberaParticleSpriteUv(corner, spriteUv);
                o.uv = float2(cellUv.x, 1.0 - cellUv.y);
                uint colorSlot = row + _LiberaRenderColorSlot;
                o.color = float4(_LiberaRenderOutputs[colorSlot], _LiberaRenderOutputs[colorSlot + 1],
                    _LiberaRenderOutputs[colorSlot + 2], _LiberaRenderOutputs[colorSlot + 3]) * _Color;
                o.standard=ParticleMaterialStandard(p.positionAge.w,p.velocityLifetime.w,float(p.seedAlive.x>>8)/16777215.0);
                o.particleIndex=v.instanceID; o.particleColor=p.color; o.custom0=float4(p.sizeRotation.w,asfloat(p.seedAlive.z),asfloat(p.seedAlive.w),0);
                bool valid = all(abs(world) < 3.0e38) && all(abs(o.color) < 3.0e38);
                if (!valid) o.position = float4(2, 2, 2, 1);
                if (p.seedAlive.y == 0 || p.velocityLifetime.w <= 0 || p.positionAge.w >= p.velocityLifetime.w || !valid)
                    o.color.a = 0;
                return o;
            }
            half4 frag(Output i) : SV_Target
            {
                float2 uv = i.uv;
                if (_LiberaGpuTextureFlipY > 0.5) uv.y = 1.0 - uv.y;
                ParticleMaterialValues particle;
                particle.standard=i.standard; particle.color=i.particleColor;
                particle.index=float(i.particleIndex); particle.custom0=i.custom0; particle.custom1=particle.custom2=particle.custom3=float4(0,0,0,0);
                float4 texel=_UsePixelProgram!=0?EvaluatePixel(uv,particle):SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, uv);
                if (_UsePixelProgram!=0) texel.rgb*=_Emission;
                if (_LiberaGpuTexturePremultiplied > 0.5) texel.rgb /= max(texel.a, 0.000001);
                return half4(texel * i.color);
            }
            ENDHLSL
        }
    }
    SubShader
    {
        PackageRequirements { "com.unity.render-pipelines.high-definition" }
        Tags { "RenderPipeline"="HDRenderPipeline" "Queue"="Transparent" "RenderType"="Transparent" }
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
            #pragma multi_compile_local _ LIBERA_GPU_COMMITTED_GENERATION
            #include "Resources/LiberaGpuSelectedFrame.hlsl"
            struct Particle { float4 positionAge; float4 velocityLifetime; float4 color; float4 sizeRotation; uint4 seedAlive; };
            StructuredBuffer<Particle> _LiberaParticles;
            StructuredBuffer<float4> _LiberaSpriteData;
            float _LiberaSpriteEnabled;
            float4 LiberaSpriteRead(uint index) { return _LiberaSpriteData[index]; }
            #include "LiberaParticleSprite.hlsl"
            #include "Resources/LiberaGpuParticleCustom.hlsl"
            #include "Resources/LiberaPixelProgram.hlsl"
            int _UsePixelProgram; float _Emission;
            TEXTURE2D(_MainTex); SAMPLER(sampler_MainTex);
            float4 _Color;
            float _LiberaGpuTexturePremultiplied, _LiberaGpuTextureFlipY;
            // Render Graph rows (renderer bindings v5): _LiberaRenderStride floats per particle, in
            // effect world space; slots are the float offsets of position, right, up and size, then color.
            StructuredBuffer<float> _LiberaRenderOutputs;
            uint _LiberaRenderStride;
            float4 _LiberaRenderSlots;
            uint _LiberaRenderColorSlot;
            float4x4 _LiberaEffectToWorld;
            float3 LiberaRenderVector(uint index) { return float3(_LiberaRenderOutputs[index], _LiberaRenderOutputs[index + 1], _LiberaRenderOutputs[index + 2]); }
            struct Input { float4 vertex : POSITION; float2 uv : TEXCOORD0; float2 part : TEXCOORD1; uint instanceID : SV_InstanceID; };
            struct Output { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR0; float4 standard : TEXCOORD2; float4 particleColor : TEXCOORD3; float4 custom0 : TEXCOORD4; nointerpolation uint particleIndex : TEXCOORD5; };
            Output vert(Input v)
            {
                #if defined(LIBERA_GPU_COMMITTED_GENERATION)
                if (!LiberaSelectedFrameReady())
                {
                    Output rejected = (Output)0;
                    rejected.position = float4(2, 2, 2, 1);
                    return rejected;
                }
                #endif
                Particle p = _LiberaParticles[v.instanceID];
                Output o;
                float4 spriteUv=float4(0,0,1,1);float2 spriteOffset=0,spriteScale=1;float spriteAngle=0;
                if (_LiberaSpriteEnabled>0.5) LiberaSpriteSample((uint)v.part.x,p.positionAge.w,spriteUv,spriteOffset,spriteScale,spriteAngle);
                // The sprite quad's vertices span [-0.5, 0.5]; the shared corner is in [-1, 1].
                float2 corner = v.vertex.xy * 2.0;
                // Same contract as every engine: position transformed, directions rotated and normalized,
                // size in effect units scaled by the placement, sprite cell and particle rotation applied
                // around the Render Graph axes.
                uint row = v.instanceID * _LiberaRenderStride;
                float3 rgRight = LiberaRenderVector(row + (uint)_LiberaRenderSlots.y);
                float3 rgUp = LiberaRenderVector(row + (uint)_LiberaRenderSlots.z);
                uint sizeSlot = row + (uint)_LiberaRenderSlots.w;
                float2 rgSize = float2(_LiberaRenderOutputs[sizeSlot], _LiberaRenderOutputs[sizeSlot + 1]);
                float3 center = mul(_LiberaEffectToWorld, float4(LiberaRenderVector(row + (uint)_LiberaRenderSlots.x), 1)).xyz;
                float3 right = mul((float3x3)_LiberaEffectToWorld, rgRight * rsqrt(max(dot(rgRight, rgRight), 1e-20)));
                float3 up = mul((float3x3)_LiberaEffectToWorld, rgUp * rsqrt(max(dot(rgUp, rgUp), 1e-20)));
                float2 units = float2(length(right), length(up));
                right /= max(units.x, 1e-20);
                up /= max(units.y, 1e-20);
                float2 local = LiberaParticleCorner(corner, rgSize * units, p.sizeRotation.z,
                    _LiberaSpriteEnabled > 0.5, spriteOffset, spriteScale, spriteAngle);
                float3 world = center + right * local.x + up * local.y;
                o.position = mul(UNITY_MATRIX_VP, float4(world, 1));
                float2 cellUv = LiberaParticleSpriteUv(corner, spriteUv);
                o.uv = float2(cellUv.x, 1.0 - cellUv.y);
                uint colorSlot = row + _LiberaRenderColorSlot;
                o.color = float4(_LiberaRenderOutputs[colorSlot], _LiberaRenderOutputs[colorSlot + 1],
                    _LiberaRenderOutputs[colorSlot + 2], _LiberaRenderOutputs[colorSlot + 3]) * _Color;
                o.standard=ParticleMaterialStandard(p.positionAge.w,p.velocityLifetime.w,float(p.seedAlive.x>>8)/16777215.0);
                o.particleIndex=v.instanceID; o.particleColor=p.color; o.custom0=float4(p.sizeRotation.w,asfloat(p.seedAlive.z),asfloat(p.seedAlive.w),0);
                bool valid = all(abs(world) < 3.0e38) && all(abs(o.color) < 3.0e38);
                if (!valid) o.position = float4(2, 2, 2, 1);
                if (p.seedAlive.y == 0 || p.velocityLifetime.w <= 0 || p.positionAge.w >= p.velocityLifetime.w || !valid)
                    o.color.a = 0;
                return o;
            }
            half4 frag(Output i) : SV_Target
            {
                float2 uv = i.uv;
                if (_LiberaGpuTextureFlipY > 0.5) uv.y = 1.0 - uv.y;
                ParticleMaterialValues particle;
                particle.standard=i.standard; particle.color=i.particleColor;
                particle.index=float(i.particleIndex); particle.custom0=i.custom0; particle.custom1=particle.custom2=particle.custom3=float4(0,0,0,0);
                float4 texel=_UsePixelProgram!=0?EvaluatePixel(uv,particle):SAMPLE_TEXTURE2D(_MainTex, sampler_MainTex, uv);
                if (_UsePixelProgram!=0) texel.rgb*=_Emission;
                if (_LiberaGpuTexturePremultiplied > 0.5) texel.rgb /= max(texel.a, 0.000001);
                return half4(texel * i.color);
            }
            ENDHLSL
        }
    }
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" }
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
            #pragma multi_compile_local _ LIBERA_GPU_COMMITTED_GENERATION
            #include "Resources/LiberaGpuSelectedFrame.hlsl"
            struct Particle { float4 positionAge; float4 velocityLifetime; float4 color; float4 sizeRotation; uint4 seedAlive; };
            StructuredBuffer<Particle> _LiberaParticles;
            StructuredBuffer<float4> _LiberaSpriteData;
            float _LiberaSpriteEnabled;
            float4 LiberaSpriteRead(uint index) { return _LiberaSpriteData[index]; }
            #include "LiberaParticleSprite.hlsl"
            #include "Resources/LiberaGpuParticleCustom.hlsl"
            #include "Resources/LiberaPixelProgram.hlsl"
            int _UsePixelProgram; float _Emission;
            sampler2D _MainTex;
            float4 _Color;
            float _LiberaGpuTexturePremultiplied, _LiberaGpuTextureFlipY;
            // Render Graph rows (renderer bindings v5): _LiberaRenderStride floats per particle, in
            // effect world space; slots are the float offsets of position, right, up and size, then color.
            StructuredBuffer<float> _LiberaRenderOutputs;
            uint _LiberaRenderStride;
            float4 _LiberaRenderSlots;
            uint _LiberaRenderColorSlot;
            float4x4 _LiberaEffectToWorld;
            float3 LiberaRenderVector(uint index) { return float3(_LiberaRenderOutputs[index], _LiberaRenderOutputs[index + 1], _LiberaRenderOutputs[index + 2]); }
            struct Input { float4 vertex : POSITION; float2 uv : TEXCOORD0; float2 part : TEXCOORD1; uint instanceID : SV_InstanceID; };
            struct Output { float4 position : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR0; float4 standard : TEXCOORD2; float4 particleColor : TEXCOORD3; float4 custom0 : TEXCOORD4; nointerpolation uint particleIndex : TEXCOORD5; };
            Output vert(Input v)
            {
                #if defined(LIBERA_GPU_COMMITTED_GENERATION)
                if (!LiberaSelectedFrameReady())
                {
                    Output rejected = (Output)0;
                    rejected.position = float4(2, 2, 2, 1);
                    return rejected;
                }
                #endif
                Particle p = _LiberaParticles[v.instanceID];
                Output o;
                float4 spriteUv=float4(0,0,1,1);float2 spriteOffset=0,spriteScale=1;float spriteAngle=0;
                if (_LiberaSpriteEnabled>0.5) LiberaSpriteSample((uint)v.part.x,p.positionAge.w,spriteUv,spriteOffset,spriteScale,spriteAngle);
                // The sprite quad's vertices span [-0.5, 0.5]; the shared corner is in [-1, 1].
                float2 corner = v.vertex.xy * 2.0;
                // Same contract as every engine: position transformed, directions rotated and normalized,
                // size in effect units scaled by the placement, sprite cell and particle rotation applied
                // around the Render Graph axes.
                uint row = v.instanceID * _LiberaRenderStride;
                float3 rgRight = LiberaRenderVector(row + (uint)_LiberaRenderSlots.y);
                float3 rgUp = LiberaRenderVector(row + (uint)_LiberaRenderSlots.z);
                uint sizeSlot = row + (uint)_LiberaRenderSlots.w;
                float2 rgSize = float2(_LiberaRenderOutputs[sizeSlot], _LiberaRenderOutputs[sizeSlot + 1]);
                float3 center = mul(_LiberaEffectToWorld, float4(LiberaRenderVector(row + (uint)_LiberaRenderSlots.x), 1)).xyz;
                float3 right = mul((float3x3)_LiberaEffectToWorld, rgRight * rsqrt(max(dot(rgRight, rgRight), 1e-20)));
                float3 up = mul((float3x3)_LiberaEffectToWorld, rgUp * rsqrt(max(dot(rgUp, rgUp), 1e-20)));
                float2 units = float2(length(right), length(up));
                right /= max(units.x, 1e-20);
                up /= max(units.y, 1e-20);
                float2 local = LiberaParticleCorner(corner, rgSize * units, p.sizeRotation.z,
                    _LiberaSpriteEnabled > 0.5, spriteOffset, spriteScale, spriteAngle);
                float3 world = center + right * local.x + up * local.y;
                o.position = mul(UNITY_MATRIX_VP, float4(world, 1));
                float2 cellUv = LiberaParticleSpriteUv(corner, spriteUv);
                o.uv = float2(cellUv.x, 1.0 - cellUv.y);
                uint colorSlot = row + _LiberaRenderColorSlot;
                o.color = float4(_LiberaRenderOutputs[colorSlot], _LiberaRenderOutputs[colorSlot + 1],
                    _LiberaRenderOutputs[colorSlot + 2], _LiberaRenderOutputs[colorSlot + 3]) * _Color;
                o.standard=ParticleMaterialStandard(p.positionAge.w,p.velocityLifetime.w,float(p.seedAlive.x>>8)/16777215.0);
                o.particleIndex=v.instanceID; o.particleColor=p.color; o.custom0=float4(p.sizeRotation.w,asfloat(p.seedAlive.z),asfloat(p.seedAlive.w),0);
                bool valid = all(abs(world) < 3.0e38) && all(abs(o.color) < 3.0e38);
                if (!valid) o.position = float4(2, 2, 2, 1);
                if (p.seedAlive.y == 0 || p.velocityLifetime.w <= 0 || p.positionAge.w >= p.velocityLifetime.w || !valid)
                    o.color.a = 0;
                return o;
            }
            float4 frag(Output i) : SV_Target
            {
                float2 uv = i.uv;
                if (_LiberaGpuTextureFlipY > 0.5) uv.y = 1.0 - uv.y;
                ParticleMaterialValues particle;
                particle.standard=i.standard; particle.color=i.particleColor;
                particle.index=float(i.particleIndex); particle.custom0=i.custom0; particle.custom1=particle.custom2=particle.custom3=float4(0,0,0,0);
                float4 texel=_UsePixelProgram!=0?EvaluatePixel(uv,particle):tex2D(_MainTex, uv);
                if (_UsePixelProgram!=0) texel.rgb*=_Emission;
                if (_LiberaGpuTexturePremultiplied > 0.5) texel.rgb /= max(texel.a, 0.000001);
                return texel * i.color;
            }
            ENDCG
        }
    }
}
