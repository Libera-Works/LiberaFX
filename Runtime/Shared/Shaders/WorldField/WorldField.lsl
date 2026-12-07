// World Field sampling for GPU particles (#82 W6-1): the GPU twin of
// world_field::sample (Runtime/Core/LbWorldField.cpp), reading the bindings that
// world_field::pack laid out. Keep the two in step; the Unreal test
// Libra.Runtime.WorldField compares them.
// Portable Libra shader source: see docs/design/shader-sdk.md.
LIBRA_DECLARATIONS

uint LibraWorldFieldWord(uint index LIBRA_CONTEXT_PARAMS) { return LIBRA_LOAD(WorldFieldData, index); }
float LibraWorldFieldFloat(uint index LIBRA_CONTEXT_PARAMS) { return asfloat(LIBRA_LOAD(WorldFieldData, index)); }
float3 LibraWorldFieldFloat3(uint index LIBRA_CONTEXT_PARAMS)
{
    return float3(asfloat(LIBRA_LOAD(WorldFieldData, index)), asfloat(LIBRA_LOAD(WorldFieldData, index + 1u)), asfloat(LIBRA_LOAD(WorldFieldData, index + 2u)));
}
// Rows of a 3x4 matrix at word `base` (effect-to-world at 2, world-to-effect at 14).
float3 LibraWorldFieldPoint(uint base, float3 v LIBRA_CONTEXT_PARAMS)
{
    float3 result = float3(0.0, 0.0, 0.0);
    result.x = dot(LibraWorldFieldFloat3(base LIBRA_CONTEXT_ARGS), v) + LibraWorldFieldFloat(base + 3u LIBRA_CONTEXT_ARGS);
    result.y = dot(LibraWorldFieldFloat3(base + 4u LIBRA_CONTEXT_ARGS), v) + LibraWorldFieldFloat(base + 7u LIBRA_CONTEXT_ARGS);
    result.z = dot(LibraWorldFieldFloat3(base + 8u LIBRA_CONTEXT_ARGS), v) + LibraWorldFieldFloat(base + 11u LIBRA_CONTEXT_ARGS);
    return result;
}
float3 LibraWorldFieldVector(uint base, float3 v LIBRA_CONTEXT_PARAMS)
{
    return float3(dot(LibraWorldFieldFloat3(base LIBRA_CONTEXT_ARGS), v),
        dot(LibraWorldFieldFloat3(base + 4u LIBRA_CONTEXT_ARGS), v),
        dot(LibraWorldFieldFloat3(base + 8u LIBRA_CONTEXT_ARGS), v));
}
float3 LibraWorldFieldNormalize(float3 v)
{
    float magnitude = length(v);
    return magnitude > 0.0 ? v / magnitude : v;
}

// One output of Field `field` at an effect-space position. selector: 0 influence,
// 1 inside, 2 distance, 3 count, 4 direction, 7 nearest, 10 force, 13 along,
// 14 tangent, 17 captured, 18 since captured, 19 capture order. Scalars are in x.
float4 LibraWorldFieldRead(uint field, uint selector, float3 effectPosition LIBRA_CONTEXT_PARAMS)
{
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    // Offsets come from the trusted native packer; only the header is checked here.
    if (LIBRA_CONST(WorldFieldWordCount) < 32u || LibraWorldFieldWord(0u LIBRA_CONTEXT_ARGS) != 0x3146574Cu ||
        field >= LibraWorldFieldWord(1u LIBRA_CONTEXT_ARGS)) return zero;
    uint d = 32u + field * 24u;
    uint kind = LibraWorldFieldWord(d LIBRA_CONTEXT_ARGS);
    uint shape = LibraWorldFieldWord(d + 1u LIBRA_CONTEXT_ARGS);
    uint flags = LibraWorldFieldWord(d + 2u LIBRA_CONTEXT_ARGS);
    float radius = LibraWorldFieldFloat(d + 3u LIBRA_CONTEXT_ARGS);
    uint count = LibraWorldFieldWord(d + 4u LIBRA_CONTEXT_ARGS);
    uint data = LibraWorldFieldWord(d + 5u LIBRA_CONTEXT_ARGS);
    uint cellStart = LibraWorldFieldWord(d + 6u LIBRA_CONTEXT_ARGS);
    uint cellItems = LibraWorldFieldWord(d + 7u LIBRA_CONTEXT_ARGS);
    float3 origin = LibraWorldFieldFloat3(d + 8u LIBRA_CONTEXT_ARGS);
    float cell = LibraWorldFieldFloat(d + 11u LIBRA_CONTEXT_ARGS);
    uint3 dims = uint3(LibraWorldFieldWord(d + 12u LIBRA_CONTEXT_ARGS), LibraWorldFieldWord(d + 13u LIBRA_CONTEXT_ARGS),
        LibraWorldFieldWord(d + 14u LIBRA_CONTEXT_ARGS));

    float3 p = LibraWorldFieldPoint(2u, effectPosition LIBRA_CONTEXT_ARGS);
    float influence = 0.0;
    float inside = 0.0;
    float distanceOut = radius;
    float found = 0.0;
    float along = 0.0;
    float captured = 0.0;
    float sinceCaptured = 0.0;
    float captureOrder = 0.0;
    float3 worldDirection = float3(0.0, 0.0, 0.0);
    float3 worldForce = float3(0.0, 0.0, 0.0);
    float3 worldNearest = p;
    float3 worldTangent = float3(0.0, 0.0, 0.0);
    bool hasTangent = false;

    if (kind == 1u && shape == 1u)
    {
        // Ribbon: nearest segment within radius, at most 4096 segments visited (over budget reads as outside).
        bool overlaps = count > 0u && radius > 0.0;
        uint3 lo = uint3(0u, 0u, 0u);
        uint3 hi = uint3(0u, 0u, 0u);
        LIBRA_UNROLL for (uint axis = 0u; axis < 3u; ++axis)
        {
            float a = (p[axis] - radius - origin[axis]) / cell;
            float b = (p[axis] + radius - origin[axis]) / cell;
            if (b < 0.0 || a > float(dims[axis])) overlaps = false;
            lo[axis] = uint(clamp(floor(a), 0.0, float(dims[axis]) - 1.0));
            hi[axis] = uint(clamp(floor(b), 0.0, float(dims[axis]) - 1.0));
        }
        float best = 3.402823e38;
        uint nearest = 0u;
        float nearestT = 0.0;
        uint visited = 0u;
        bool overBudget = false;
        if (overlaps)
        {
            LIBRA_LOOP for (uint z = lo.z; z <= hi.z; ++z)
            LIBRA_LOOP for (uint y = lo.y; y <= hi.y; ++y)
            LIBRA_LOOP for (uint x = lo.x; x <= hi.x; ++x)
            {
                uint c = (z * dims.y + y) * dims.x + x;
                uint end = LibraWorldFieldWord(cellStart + c + 1u LIBRA_CONTEXT_ARGS);
                LIBRA_LOOP for (uint member = LibraWorldFieldWord(cellStart + c LIBRA_CONTEXT_ARGS); member < end && !overBudget; ++member)
                {
                    visited += 1u;
                    if (visited > 4096u) { overBudget = true; break; }
                    uint segment = LibraWorldFieldWord(cellItems + member LIBRA_CONTEXT_ARGS);
                    float3 sa = LibraWorldFieldFloat3(data + segment * 8u LIBRA_CONTEXT_ARGS);
                    float3 ab = LibraWorldFieldFloat3(data + segment * 8u + 4u LIBRA_CONTEXT_ARGS) - sa;
                    float denominator = dot(ab, ab);
                    float t = denominator > 0.0 ? clamp(dot(p - sa, ab) / denominator, 0.0, 1.0) : 0.0;
                    float gap = length(sa + ab * t - p);
                    if (gap < best) { best = gap; nearest = segment; nearestT = t; }
                }
            }
        }
        if (!overBudget && overlaps && best <= radius)
        {
            float3 sa = LibraWorldFieldFloat3(data + nearest * 8u LIBRA_CONTEXT_ARGS);
            float3 ab = LibraWorldFieldFloat3(data + nearest * 8u + 4u LIBRA_CONTEXT_ARGS) - sa;
            float segmentLength = length(ab);
            float total = LibraWorldFieldFloat(d + 15u LIBRA_CONTEXT_ARGS);
            inside = 1.0;
            found = 1.0;
            influence = saturate(1.0 - best / radius);
            distanceOut = best;
            along = total > 0.0 ? (LibraWorldFieldFloat(data + nearest * 8u + 3u LIBRA_CONTEXT_ARGS) + segmentLength * nearestT) / total : 0.0;
            worldDirection = best > 0.0 ? (sa + ab * nearestT - p) / best : float3(0.0, 0.0, 0.0);
            worldNearest = p + worldDirection * best;
            worldTangent = segmentLength > 0.0 ? ab / segmentLength : float3(0.0, 0.0, 0.0);
            hasTangent = true;
        }
    }
    else if (kind == 1u && count > 0u)
    {
        // Points: every point within radius in the overlapping cells; the nearest wins (later on ties).
        float best = radius * radius;
        bool hit = false;
        uint nearestIndex = 0u;
        bool overlaps = true;
        uint3 lo = uint3(0u, 0u, 0u);
        uint3 hi = uint3(0u, 0u, 0u);
        LIBRA_UNROLL for (uint axis = 0u; axis < 3u; ++axis)
        {
            float lowCell = floor((p[axis] - radius - origin[axis]) / cell);
            float highCell = floor((p[axis] + radius - origin[axis]) / cell);
            if (!(highCell >= 0.0) || !(lowCell <= float(dims[axis]) - 1.0)) overlaps = false;
            lo[axis] = uint(max(lowCell, 0.0));
            hi[axis] = uint(min(highCell, float(dims[axis]) - 1.0));
        }
        uint visited = 0u;
        if (overlaps)
        {
            LIBRA_LOOP for (uint z = lo.z; z <= hi.z; ++z)
            LIBRA_LOOP for (uint y = lo.y; y <= hi.y; ++y)
            LIBRA_LOOP for (uint x = lo.x; x <= hi.x; ++x)
            {
                uint c = (z * dims.y + y) * dims.x + x;
                uint end = LibraWorldFieldWord(cellStart + c + 1u LIBRA_CONTEXT_ARGS);
                LIBRA_LOOP for (uint item = LibraWorldFieldWord(cellStart + c LIBRA_CONTEXT_ARGS); item < end && visited < 65536u; ++item)
                {
                    visited += 1u;
                    uint index = LibraWorldFieldWord(cellItems + item LIBRA_CONTEXT_ARGS);
                    float3 q = LibraWorldFieldFloat3(data + index * 4u LIBRA_CONTEXT_ARGS);
                    float3 delta = q - p;
                    float squared = dot(delta, delta);
                    if (squared > radius * radius) continue;
                    found += 1.0;
                    if (squared <= best) { best = squared; hit = true; nearestIndex = index; worldNearest = q; }
                }
            }
        }
        if (hit)
        {
            float gap = sqrt(best);
            inside = 1.0;
            distanceOut = gap;
            influence = saturate(1.0 - gap / radius);
            uint capture = LibraWorldFieldWord(d + 16u LIBRA_CONTEXT_ARGS);
            if ((flags & 1u) != 0u)
            {
                uint rank = LibraWorldFieldWord(capture + nearestIndex * 2u LIBRA_CONTEXT_ARGS);
                if (rank != 0xffffffffu)
                {
                    captured = 1.0;
                    captureOrder = float(rank);
                    sinceCaptured = LibraWorldFieldFloat(d + 17u LIBRA_CONTEXT_ARGS) - LibraWorldFieldFloat(capture + nearestIndex * 2u + 1u LIBRA_CONTEXT_ARGS);
                }
            }
            if (gap > 0.0) worldDirection = (worldNearest - p) / gap;
        }
    }
    else if (kind == 3u)
    {
        // Attractors: strongest weight, nearest attractor, summed force.
        LIBRA_LOOP for (uint i = 0u; i < count && i < 4096u; ++i)
        {
            float3 at = LibraWorldFieldFloat3(data + i * 8u LIBRA_CONTEXT_ARGS);
            float reach = LibraWorldFieldFloat(data + i * 8u + 3u LIBRA_CONTEXT_ARGS);
            float strength = LibraWorldFieldFloat(data + i * 8u + 4u LIBRA_CONTEXT_ARGS);
            float3 delta = at - p;
            float gap = length(delta);
            if (!(gap < reach)) continue;
            float weight = 1.0 - gap / reach;
            influence = max(influence, weight);
            inside = 1.0;
            found += 1.0;
            if (gap < distanceOut || found == 1.0) { distanceOut = gap; worldNearest = at; }
            if (gap > 0.0) worldForce += delta / gap * strength * weight;
        }
        if (inside != 0.0 && distanceOut > 0.0) worldDirection = (worldNearest - p) / distanceOut;
    }

    if (selector == 0u) return float4(influence, 0.0, 0.0, 0.0);
    if (selector == 1u) return float4(inside, 0.0, 0.0, 0.0);
    if (selector == 2u) return float4(distanceOut, 0.0, 0.0, 0.0);
    if (selector == 3u) return float4(found, 0.0, 0.0, 0.0);
    if (selector == 4u) return float4(LibraWorldFieldNormalize(LibraWorldFieldVector(14u, worldDirection LIBRA_CONTEXT_ARGS)), 0.0);
    if (selector == 7u) return float4(LibraWorldFieldPoint(14u, worldNearest LIBRA_CONTEXT_ARGS), 0.0);
    if (selector == 10u) return float4(LibraWorldFieldVector(14u, worldForce LIBRA_CONTEXT_ARGS), 0.0);
    if (selector == 13u) return float4(along, 0.0, 0.0, 0.0);
    if (selector == 14u)
        return hasTangent ? float4(LibraWorldFieldNormalize(LibraWorldFieldVector(14u, worldTangent LIBRA_CONTEXT_ARGS)), 0.0) : zero;
    if (selector == 17u) return float4(captured, 0.0, 0.0, 0.0);
    if (selector == 18u) return float4(sinceCaptured, 0.0, 0.0, 0.0);
    if (selector == 19u) return float4(captureOrder, 0.0, 0.0, 0.0);
    return zero;
}
