// What a metaball with a shape is (docs/design/metaball-shapes.md), for the GPU and, as LbMetaballShape.generated.inl, for Core's mesher. After
// GpuShared/Shapes.lsl. No bindings. After a change run cmake -P Core/Source/Renderer/Metaball/MetaballShapeCpp.cmake.
// Portable Libera shader source: see docs/design/shader-sdk.md.

struct LiberaMetaballShape
{
    uint kind;     // 0 Sphere, 1 Box, 2 Capsule, 3 Ring
    float melt;    // how far from its face it reaches; not of a Sphere
    float3 size;   // as LiberaShapeDistance takes it
    float3 xAxis;
    float3 yAxis;
    float3 zAxis;
};

// From the values of a Render Graph's row: size is the whole box around the shape, and the lengths of the axes scale it. A Sphere has its radius only.
LiberaMetaballShape LiberaMetaballShapeOf(float radius, float kind, float3 size, float melt, float3 xAxis, float3 yAxis, float3 zAxis, float voxel)
{
    LiberaMetaballShape s;
    float3 scale = float3(length(xAxis), length(yAxis), length(zAxis));
    float3 box = size * scale;
    s.kind = uint(clamp(floor(kind + 0.5), 0.0, 3.0));
    s.melt = max(melt, voxel); // with less, the field would fall from full to nothing between two points of the grid
    s.size = 0.5 * box;
    s.xAxis = xAxis / max(scale.x, 1.0e-20);
    s.yAxis = yAxis / max(scale.y, 1.0e-20);
    s.zAxis = zAxis / max(scale.z, 1.0e-20);
    if (s.kind == 0u) s.size = float3(radius, radius, radius);
    if (s.kind == 2u)
    {
        float cap = 0.5 * min(box.x, box.y);
        s.size = float3(cap, 0.5 * box.y - cap, cap);
    }
    if (s.kind == 3u)
    {
        float tube = min(0.5 * box.y, box.x / 6.0); // the hole is never smaller than the tube
        s.size = float3(0.5 * box.x - tube, tube, tube);
    }
    return s;
}

// Only a shape with a size reaches the grid. (The line of a Capsule may be 0 long: a ball.)
bool LiberaMetaballShapeExists(LiberaMetaballShape s)
{
    return s.size.x > 0.0 && s.size.z > 0.0 && (s.kind == 2u || s.size.y > 0.0);
}

// Half the box around the turned shape and everything that it reaches, along the axes of the effect.
float3 LiberaMetaballShapeReach(LiberaMetaballShape s)
{
    if (s.kind == 0u) return s.size;
    if (s.kind == 1u) return abs(s.xAxis) * s.size.x + abs(s.yAxis) * s.size.y + abs(s.zAxis) * s.size.z + s.melt;
    if (s.kind == 2u) return abs(s.yAxis) * s.size.y + (s.size.x + s.melt);
    float3 across = float3(1.0, 1.0, 1.0) - s.yAxis * s.yAxis;
    return float3(sqrt(max(across.x, 0.0)), sqrt(max(across.y, 0.0)), sqrt(max(across.z, 0.0))) * s.size.x + (s.size.y + s.melt);
}

// The signed distance from p (the middle of the shape is 0), not for a Sphere.
float LiberaMetaballShapeDistance(LiberaMetaballShape s, float3 p)
{
    return LiberaShapeDistance(s.kind, float3(dot(p, s.xAxis), dot(p, s.yAxis), dot(p, s.zAxis)), s.size);
}

// The field at p for a weight of 1. core: where a ball of radius 1 has its surface, sqrt(1 - cbrt(iso level)), so that a shape alone shows its own face.
float LiberaMetaballShapeField(LiberaMetaballShape s, float3 p, float core)
{
    float u = 0.0;
    if (s.kind == 0u) u = dot(p, p) / (s.size.x * s.size.x);
    else
    {
        u = max(0.0, core + (1.0 - core) * LiberaMetaballShapeDistance(s, p) / s.melt);
        u = u * u;
    }
    float q = max(0.0, 1.0 - u);
    return q * q * q;
}
