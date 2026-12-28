// LIBERA FX: a particle's own transform, for Unity materials on a Model Renderer (docs/site/material-parameters.md, "The model's own space").
//
// LIBERA FX draws the models of CPU particles and Direct Draw as one mesh whose vertices are in the world already. There
// the object space of Unity is the world, and the particle's rotation, scale and position are not in unity_ObjectToWorld. These
// functions give the same answer in every way a model is drawn, and for a mesh that LIBERA FX does not draw.
//
// In a text shader: #pragma target 4.5, the vertex input `float4 liberaRow : TEXCOORD6;`, this file after LiberaGpuModel.hlsl, and the
// property that tells LIBERA FX to give every copy its row (an effect that passes a material parameter does it anyway):
//     [HideInInspector] _LiberaReadsParameters("", Float) = 1
// Call them after UNITY_SETUP_INSTANCE_ID. In Shader Graph: the sub graphs LiberaModelSpace and LiberaModelToObject.
//
//     float3 place = LiberaModelPosition(v.vertex.xyz, v.liberaRow);      // the vertex in the model
//     place.x += 0.3;                                                     // moved along the model's own X axis
//     v.vertex.xyz = LiberaModelToObjectPosition(place, v.liberaRow);     // what UnityObjectToClipPos expects
#ifndef LIBERA_MODEL_SPACE_INCLUDED
#define LIBERA_MODEL_SPACE_INCLUDED

#include "Parameters.hlsl"
#include "../LiberaInstanceLayout.generated.hlsl"

// Bound by LIBERA FX beside _LiberaParameters: the rows of an instance for each particle.
StructuredBuffer<float4> _LiberaModelInstances;

// From the model to the space of the drawn mesh, which is what a vertex function gets and returns.
float4x4 LiberaModelToObject(float4 row)
{
#if !defined(UNITY_PROCEDURAL_INSTANCING_ENABLED)
    if (_LiberaParameterLayout.z > 0.5) // one mesh with a copy for each particle
    {
        uint first = (uint)(row.x + 0.5) * LiberaInstance_ROWS;
        return float4x4(_LiberaModelInstances[first + LiberaInstance_Transform0], _LiberaModelInstances[first + LiberaInstance_Transform1],
            _LiberaModelInstances[first + LiberaInstance_Transform2], float4(0, 0, 0, 1));
    }
#endif
    return float4x4(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1);
}

// This particle's transform: its rotation, scale and position in the world.
float4x4 LiberaModelToWorld(float4 row)
{
    return mul(UNITY_MATRIX_M, LiberaModelToObject(row));
}

// The place in the model of a position in the drawn mesh's space. 0 when the particle has no size.
float3 LiberaModelPosition(float3 position, float4 row)
{
    float4x4 m = LiberaModelToObject(row);
    float3 r0 = m[0].xyz, r1 = m[1].xyz, r2 = m[2].xyz;
    float3 c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
    float det = dot(r0, c0);
    float3 way = position - float3(m[0].w, m[1].w, m[2].w);
    return abs(det) > 1e-20 ? (c0 * way.x + c1 * way.y + c2 * way.z) / det : float3(0, 0, 0);
}

float3 LiberaModelNormalize(float3 value)
{
    float length2 = dot(value, value);
    return length2 > 0 ? value * rsqrt(length2) : float3(0, 0, 0);
}

// The normal in the model of a normal in the drawn mesh's space. Length 1.
float3 LiberaModelNormal(float3 normal, float4 row)
{
    return LiberaModelNormalize(mul(normal, (float3x3)LiberaModelToObject(row)));
}

// The way back: a place in the model in the space of the drawn mesh.
float3 LiberaModelToObjectPosition(float3 place, float4 row)
{
    return mul(LiberaModelToObject(row), float4(place, 1)).xyz;
}

// The way back for a normal. It points outward when the particle mirrors the model, too. Length 1.
float3 LiberaModelToObjectNormal(float3 normal, float4 row)
{
    float4x4 m = LiberaModelToObject(row);
    float3 r0 = m[0].xyz, r1 = m[1].xyz, r2 = m[2].xyz;
    float3 c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
    float side = dot(r0, c0) < 0 ? -1 : 1;
    return LiberaModelNormalize(side * float3(dot(c0, normal), dot(c1, normal), dot(c2, normal)));
}

// The sub graphs' Custom Functions.
void LiberaModelSpace_float(float3 Position, float3 Normal, float4 Row, out float3 ModelPosition, out float3 ModelNormal)
{
    ModelPosition = LiberaModelPosition(Position, Row);
    ModelNormal = LiberaModelNormal(Normal, Row);
}

void LiberaModelSpace_half(float3 Position, float3 Normal, float4 Row, out half3 ModelPosition, out half3 ModelNormal)
{
    ModelPosition = LiberaModelPosition(Position, Row);
    ModelNormal = LiberaModelNormal(Normal, Row);
}

void LiberaModelToObject_float(float3 ModelPosition, float3 ModelNormal, float4 Row, out float3 Position, out float3 Normal)
{
    Position = LiberaModelToObjectPosition(ModelPosition, Row);
    Normal = LiberaModelToObjectNormal(ModelNormal, Row);
}

void LiberaModelToObject_half(float3 ModelPosition, float3 ModelNormal, float4 Row, out half3 Position, out half3 Normal)
{
    Position = LiberaModelToObjectPosition(ModelPosition, Row);
    Normal = LiberaModelToObjectNormal(ModelNormal, Row);
}
#endif
