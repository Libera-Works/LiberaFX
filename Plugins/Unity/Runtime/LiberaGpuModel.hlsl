// LiberaFX GPU Model Renderer instances for a Unity material shader (built-in RP or URP).
// The runtime writes one instance per GPU particle slot on the GPU: three affine rows (object to
// world) and the Render Graph color, the instance's custom data. To draw a GPU model, a shader adds:
//
//   #pragma multi_compile_instancing
//   #pragma instancing_options procedural:LiberaGpuModelSetup
//   #include "UnityCG.cginc"            (URP: Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl)
//   #include "LiberaGpuModel.hlsl"      (after the pipeline include)
//
// and in the vertex function UNITY_SETUP_INSTANCE_ID(v) before using the object transform.
// LiberaGpuModelCustomData() is then the particle's color (the GPU form of _LiberaCustomData,
// white outside a GPU model draw). Dead slots have all-zero rows: their triangles collapse.
// For XR that draws both eyes in one pass it also needs Unity's three stereo macros, as LiberaGpuModelUnlit.shader shows.
#ifndef LIBERA_GPU_MODEL_INCLUDED
#define LIBERA_GPU_MODEL_INCLUDED
#include "LiberaInstanceLayout.generated.hlsl"

#if defined(UNITY_PROCEDURAL_INSTANCING_ENABLED)
StructuredBuffer<float4> _LiberaGpuModelInstances;
static float4 liberaGpuModelCustomData = float4(1, 1, 1, 1);

void LiberaGpuModelSetup()
{
    uint index = unity_InstanceID * LiberaInstance_ROWS;
    float4 r0 = _LiberaGpuModelInstances[index + LiberaInstance_Transform0];
    float4 r1 = _LiberaGpuModelInstances[index + LiberaInstance_Transform1];
    float4 r2 = _LiberaGpuModelInstances[index + LiberaInstance_Transform2];
    liberaGpuModelCustomData = _LiberaGpuModelInstances[index + LiberaInstance_Color];
    unity_ObjectToWorld = float4x4(r0, r1, r2, float4(0, 0, 0, 1));
    // The inverse affine (adjugate over determinant); zero for a dead slot's zero rows.
    float3x3 m = float3x3(r0.xyz, r1.xyz, r2.xyz);
    float3 c0 = cross(m[1], m[2]), c1 = cross(m[2], m[0]), c2 = cross(m[0], m[1]);
    float det = dot(m[0], c0);
    float3x3 inverse = abs(det) > 1e-20 ? transpose(float3x3(c0, c1, c2)) / det : (float3x3)0;
    float3 t = -mul(inverse, float3(r0.w, r1.w, r2.w));
    unity_WorldToObject = float4x4(float4(inverse[0], t.x), float4(inverse[1], t.y), float4(inverse[2], t.z),
        float4(0, 0, 0, 1));
}

float4 LiberaGpuModelCustomData() { return liberaGpuModelCustomData; }
#else
void LiberaGpuModelSetup() {}
float4 LiberaGpuModelCustomData() { return float4(1, 1, 1, 1); }
#endif

#endif
