// #351 (docs/design/vertex-animation.md): a vertex of a Vertex Animation at a place in it, from the buffer of LiberaFxVertexAnimation.cs.
// The vertex expansion of the CPU models (LiberaCpuModelExpand.compute) and the shader of the GPU models
// (LiberaProceduralGpuModel.shader) include it.
#ifndef LIBERA_MODEL_MOVEMENT_INCLUDED
#define LIBERA_MODEL_MOVEMENT_INCLUDED
StructuredBuffer<uint2> _Movement; // the texels, four 16 bit fractions each
float4 _MovementShape;             // frames, rows a frame, 1 = loops, 1 = pieces
float4 _MovementBoxMin;            // w: texels in a row
float4 _MovementBoxSize;

float4 LiberaMovementTexel(int2 at)
{
    uint2 bits = _Movement[(uint)at.y * (uint)_MovementBoxMin.w + (uint)at.x];
    return float4(bits.x & 0xFFFFu, bits.x >> 16u, bits.y & 0xFFFFu, bits.y >> 16u) / 65535.0;
}
#include "../LiberaVertexAnimation.hlsl" // reads its texels with the function above

// place: 0 to 1. column: the vertex's column in the texture and its row inside a frame.
void LiberaMoveModel(float place, float2 column, inout float3 position, inout float3 normal)
{
    LiberaVertexAnimationMove(place, column, _MovementShape, _MovementBoxMin.xyz, _MovementBoxSize.xyz, position, normal);
}
#endif
