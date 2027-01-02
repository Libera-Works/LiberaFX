// The distance functions of LIBERA FX, one for each shape: the SDF Field on the GPU (WorldField.lsl) and metaballs on the GPU and the CPU
// (GpuMetaball/MetaballShape.lsl; docs/design/metaball-shapes.md). No bindings. After a change run
// cmake -P Core/Source/Renderer/Metaball/MetaballShapeCpp.cmake.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// The signed distance (negative inside) from p, in the space of the shape. 0 Sphere: size.x the radius. 1 Box: size the half edges. 2 Capsule along Y:
// size.x the radius, size.y half the line between the centres of its caps. 3 Ring in the XZ plane: size.x the radius of its line, size.y that of
// the tube. 4 Plane: below Y = 0 is inside.
float LiberaShapeDistance(uint shape, float3 p, float3 size)
{
    if (shape == 0u) return length(p) - size.x;
    if (shape == 1u)
    {
        float3 q = abs(p) - size;
        return length(max(q, float3(0.0, 0.0, 0.0))) + min(max(q.x, max(q.y, q.z)), 0.0);
    }
    if (shape == 2u) return length(float3(p.x, p.y - clamp(p.y, -size.y, size.y), p.z)) - size.x;
    if (shape == 3u)
    {
        float ring = length(float2(p.x, p.z)) - size.x;
        return length(float2(ring, p.y)) - size.y;
    }
    return p.y;
}
