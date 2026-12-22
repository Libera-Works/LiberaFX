// The two forms of a material's pixel program (#357, Core/Shared/Shaders/Procedural/PixelInterpreter.lsl) side by side: pass 0
// has eight registers in variables, pass 1 an array of 32. LiberaPixelFormsVerification draws the same programs with both.
Shader "Hidden/LiberaFx/Verification/PixelForms"
{
    HLSLINCLUDE
    #pragma target 4.5
    struct Varyings { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
    Varyings Vertex(uint id : SV_VertexID)
    {
        Varyings o;
        o.uv = float2((id << 1) & 2, id & 2);
        o.position = float4(o.uv * 2.0 - 1.0, 0.5, 1.0);
        return o;
    }
    ENDHLSL
    SubShader
    {
        ZTest Always ZWrite Off Cull Off
        Pass
        {
            HLSLPROGRAM
            #pragma vertex Vertex
            #pragma fragment Fragment
            #include "../../../Runtime/Resources/LiberaPixelProgram.hlsl"
            float4 Fragment(Varyings i) : SV_Target { return EvaluatePixel(i.uv, (ParticleMaterialValues)0); }
            ENDHLSL
        }
        Pass
        {
            HLSLPROGRAM
            #pragma vertex Vertex
            #pragma fragment Fragment
            #define LIBERA_PIXEL_LARGE
            #include "../../../Runtime/Resources/LiberaPixelProgram.hlsl"
            float4 Fragment(Varyings i) : SV_Target { return EvaluatePixel(i.uv, (ParticleMaterialValues)0); }
            ENDHLSL
        }
    }
}
