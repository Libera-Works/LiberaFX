// #351 (docs/design/vertex-animation.md): a vertex of a Vertex Animation at a place in it, from the buffer of LiberaFxVertexAnimation.cs.
// The vertex expansion of the CPU models (LiberaCpuModelExpand.compute) and the shader of the GPU models
// (LiberaProceduralGpuModel.shader) include it.
#ifndef LIBERA_MODEL_MOVEMENT_INCLUDED
#define LIBERA_MODEL_MOVEMENT_INCLUDED
#include "../LiberaVertexAnimation.hlsl"
StructuredBuffer<uint2> _Movement; // the texels, four 16 bit fractions each
float4 _MovementShape;             // frames, rows a frame, 1 = loops, 1 = pieces
float4 _MovementBoxMin;            // w: texels in a row
float4 _MovementBoxSize;

float4 LiberaMovementTexel(float2 column, float frame, float part)
{
    int2 at = LiberaVertexAnimationTexel(column, frame, _MovementShape.y, part);
    uint2 bits = _Movement[(uint)at.y * (uint)_MovementBoxMin.w + (uint)at.x];
    return float4(bits.x & 0xFFFFu, bits.x >> 16u, bits.y & 0xFFFFu, bits.y >> 16u) / 65535.0;
}

// place: 0 to 1. column: the vertex's column in the texture and its row inside a frame.
void LiberaMoveModel(float place, float2 column, inout float3 position, inout float3 normal)
{
    float frames = _MovementShape.x;
    bool loops = _MovementShape.z > 0.5;
    float first = 0.0;
    float second = 0.0;
    float blend = 0.0;
    LiberaVertexAnimationFrames(LiberaVertexAnimationFrame(place, frames, loops), frames, loops, first, second, blend);
    if (_MovementShape.w > 0.5)
        LiberaVertexAnimationPiece(LiberaMovementTexel(column, first, 0.0), LiberaMovementTexel(column, first, 1.0),
            LiberaMovementTexel(column, second, 0.0), LiberaMovementTexel(column, second, 1.0), LiberaMovementTexel(column, frames, 0.0),
            blend, _MovementBoxMin.xyz, _MovementBoxSize.xyz, position, normal);
    else
        LiberaVertexAnimationVertex(LiberaMovementTexel(column, first, 0.0), LiberaMovementTexel(column, second, 0.0), blend,
            _MovementBoxMin.xyz, _MovementBoxSize.xyz, position, normal);
}
#endif
