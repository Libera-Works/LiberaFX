// World Field sampling for GPU particles (#82 W6-1): the GPU twin of
// world_field::sample (Runtime/Core/LbWorldField.cpp), reading the bindings that
// world_field::pack laid out. Keep the two in step; the Unreal test
// Libera.Runtime.WorldField compares them.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

uint LiberaWorldFieldWord(uint index LIBERA_CONTEXT_PARAMS) { return LIBERA_LOAD(WorldFieldData, index); }
float LiberaWorldFieldFloat(uint index LIBERA_CONTEXT_PARAMS) { return asfloat(LIBERA_LOAD(WorldFieldData, index)); }
float3 LiberaWorldFieldFloat3(uint index LIBERA_CONTEXT_PARAMS)
{
    return float3(asfloat(LIBERA_LOAD(WorldFieldData, index)), asfloat(LIBERA_LOAD(WorldFieldData, index + 1u)), asfloat(LIBERA_LOAD(WorldFieldData, index + 2u)));
}
// Rows of a 3x4 matrix at word `base` (effect-to-world at 2, world-to-effect at 14).
float3 LiberaWorldFieldPoint(uint base, float3 v LIBERA_CONTEXT_PARAMS)
{
    float3 result = float3(0.0, 0.0, 0.0);
    result.x = dot(LiberaWorldFieldFloat3(base LIBERA_CONTEXT_ARGS), v) + LiberaWorldFieldFloat(base + 3u LIBERA_CONTEXT_ARGS);
    result.y = dot(LiberaWorldFieldFloat3(base + 4u LIBERA_CONTEXT_ARGS), v) + LiberaWorldFieldFloat(base + 7u LIBERA_CONTEXT_ARGS);
    result.z = dot(LiberaWorldFieldFloat3(base + 8u LIBERA_CONTEXT_ARGS), v) + LiberaWorldFieldFloat(base + 11u LIBERA_CONTEXT_ARGS);
    return result;
}
float3 LiberaWorldFieldVector(uint base, float3 v LIBERA_CONTEXT_PARAMS)
{
    return float3(dot(LiberaWorldFieldFloat3(base LIBERA_CONTEXT_ARGS), v),
        dot(LiberaWorldFieldFloat3(base + 4u LIBERA_CONTEXT_ARGS), v),
        dot(LiberaWorldFieldFloat3(base + 8u LIBERA_CONTEXT_ARGS), v));
}
float3 LiberaWorldFieldNormalize(float3 v)
{
    float magnitude = length(v);
    return magnitude > 0.0 ? v / magnitude : v;
}

// One output of Field `field` at an effect-space position. selector: 0 influence,
// 1 inside, 2 distance, 3 count, 4 direction, 7 nearest, 10 force, 13 along,
// 14 tangent, 17 captured, 18 since captured, 19 capture order, 20 velocity
// (external shapes), 23 the nearest point's carried colour (RGBA8 in the point's
// fourth word, #103). Scalars are in x.
float4 LiberaWorldFieldRead(uint field, uint selector, float3 effectPosition LIBERA_CONTEXT_PARAMS)
{
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    // Offsets come from the trusted native packer; only the header is checked here.
    if (LIBERA_CONST(WorldFieldWordCount) < 32u || LiberaWorldFieldWord(0u LIBERA_CONTEXT_ARGS) != 0x3146574Cu ||
        field >= LiberaWorldFieldWord(1u LIBERA_CONTEXT_ARGS)) return zero;
    uint d = 32u + field * 24u;
    uint kind = LiberaWorldFieldWord(d LIBERA_CONTEXT_ARGS);
    uint shape = LiberaWorldFieldWord(d + 1u LIBERA_CONTEXT_ARGS);
    uint flags = LiberaWorldFieldWord(d + 2u LIBERA_CONTEXT_ARGS);
    float radius = LiberaWorldFieldFloat(d + 3u LIBERA_CONTEXT_ARGS);
    uint count = LiberaWorldFieldWord(d + 4u LIBERA_CONTEXT_ARGS);
    uint data = LiberaWorldFieldWord(d + 5u LIBERA_CONTEXT_ARGS);
    uint cellStart = LiberaWorldFieldWord(d + 6u LIBERA_CONTEXT_ARGS);
    uint cellItems = LiberaWorldFieldWord(d + 7u LIBERA_CONTEXT_ARGS);
    float3 origin = LiberaWorldFieldFloat3(d + 8u LIBERA_CONTEXT_ARGS);
    float cell = LiberaWorldFieldFloat(d + 11u LIBERA_CONTEXT_ARGS);
    uint3 dims = uint3(LiberaWorldFieldWord(d + 12u LIBERA_CONTEXT_ARGS), LiberaWorldFieldWord(d + 13u LIBERA_CONTEXT_ARGS),
        LiberaWorldFieldWord(d + 14u LIBERA_CONTEXT_ARGS));

    float3 p = LiberaWorldFieldPoint(2u, effectPosition LIBERA_CONTEXT_ARGS);
    float influence = 0.0;
    float inside = 0.0;
    float distanceOut = radius;
    float found = 0.0;
    float along = 0.0;
    float captured = 0.0;
    float sinceCaptured = 0.0;
    float captureOrder = 0.0;
    float4 carried = float4(0.0, 0.0, 0.0, 0.0);
    float3 worldDirection = float3(0.0, 0.0, 0.0);
    float3 worldForce = float3(0.0, 0.0, 0.0);
    float3 worldNearest = p;
    float3 worldTangent = float3(0.0, 0.0, 0.0);
    float3 worldVelocity = float3(0.0, 0.0, 0.0);
    bool hasTangent = false;
    // Readers of published Fields / external shapes: 0 add, 1 strongest, 2 weakest.
    uint combine = LiberaWorldFieldWord(d + 18u LIBERA_CONTEXT_ARGS);
    float chosen = 0.0;
    bool any = false;

    if (kind == 1u && shape == 1u)
    {
        // Ribbon: nearest segment within radius, at most 4096 segments visited (over budget reads as outside).
        bool overlaps = count > 0u && radius > 0.0;
        uint3 lo = uint3(0u, 0u, 0u);
        uint3 hi = uint3(0u, 0u, 0u);
        LIBERA_UNROLL for (uint axis = 0u; axis < 3u; ++axis)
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
            LIBERA_LOOP for (uint z = lo.z; z <= hi.z; ++z)
            LIBERA_LOOP for (uint y = lo.y; y <= hi.y; ++y)
            LIBERA_LOOP for (uint x = lo.x; x <= hi.x; ++x)
            {
                uint c = (z * dims.y + y) * dims.x + x;
                uint end = LiberaWorldFieldWord(cellStart + c + 1u LIBERA_CONTEXT_ARGS);
                LIBERA_LOOP for (uint member = LiberaWorldFieldWord(cellStart + c LIBERA_CONTEXT_ARGS); member < end && !overBudget; ++member)
                {
                    visited += 1u;
                    if (visited > 4096u) { overBudget = true; break; }
                    uint segment = LiberaWorldFieldWord(cellItems + member LIBERA_CONTEXT_ARGS);
                    float3 sa = LiberaWorldFieldFloat3(data + segment * 8u LIBERA_CONTEXT_ARGS);
                    float3 ab = LiberaWorldFieldFloat3(data + segment * 8u + 4u LIBERA_CONTEXT_ARGS) - sa;
                    float denominator = dot(ab, ab);
                    float t = denominator > 0.0 ? clamp(dot(p - sa, ab) / denominator, 0.0, 1.0) : 0.0;
                    float gap = length(sa + ab * t - p);
                    if (gap < best) { best = gap; nearest = segment; nearestT = t; }
                }
            }
        }
        if (!overBudget && overlaps && best <= radius)
        {
            float3 sa = LiberaWorldFieldFloat3(data + nearest * 8u LIBERA_CONTEXT_ARGS);
            float3 ab = LiberaWorldFieldFloat3(data + nearest * 8u + 4u LIBERA_CONTEXT_ARGS) - sa;
            float segmentLength = length(ab);
            float total = LiberaWorldFieldFloat(d + 15u LIBERA_CONTEXT_ARGS);
            inside = 1.0;
            found = 1.0;
            influence = saturate(1.0 - best / radius);
            distanceOut = best;
            along = total > 0.0 ? (LiberaWorldFieldFloat(data + nearest * 8u + 3u LIBERA_CONTEXT_ARGS) + segmentLength * nearestT) / total : 0.0;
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
        LIBERA_UNROLL for (uint axis = 0u; axis < 3u; ++axis)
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
            LIBERA_LOOP for (uint z = lo.z; z <= hi.z; ++z)
            LIBERA_LOOP for (uint y = lo.y; y <= hi.y; ++y)
            LIBERA_LOOP for (uint x = lo.x; x <= hi.x; ++x)
            {
                uint c = (z * dims.y + y) * dims.x + x;
                uint end = LiberaWorldFieldWord(cellStart + c + 1u LIBERA_CONTEXT_ARGS);
                LIBERA_LOOP for (uint item = LiberaWorldFieldWord(cellStart + c LIBERA_CONTEXT_ARGS); item < end && visited < 65536u; ++item)
                {
                    visited += 1u;
                    uint index = LiberaWorldFieldWord(cellItems + item LIBERA_CONTEXT_ARGS);
                    float3 q = LiberaWorldFieldFloat3(data + index * 4u LIBERA_CONTEXT_ARGS);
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
            uint packedColor = LiberaWorldFieldWord(data + nearestIndex * 4u + 3u LIBERA_CONTEXT_ARGS);
            carried = float4(float(packedColor & 255u), float((packedColor >> 8u) & 255u), float((packedColor >> 16u) & 255u),
                float(packedColor >> 24u)) / 255.0;
            uint capture = LiberaWorldFieldWord(d + 16u LIBERA_CONTEXT_ARGS);
            if ((flags & 1u) != 0u)
            {
                uint rank = LiberaWorldFieldWord(capture + nearestIndex * 2u LIBERA_CONTEXT_ARGS);
                if (rank != 0xffffffffu)
                {
                    captured = 1.0;
                    captureOrder = float(rank);
                    sinceCaptured = LiberaWorldFieldFloat(d + 17u LIBERA_CONTEXT_ARGS) - LiberaWorldFieldFloat(capture + nearestIndex * 2u + 1u LIBERA_CONTEXT_ARGS);
                }
            }
            if (gap > 0.0) worldDirection = (worldNearest - p) / gap;
        }
    }
    else if (kind == 3u)
    {
        // Published Fields (24 floats each): core distance, nearest core point, combined force.
        LIBERA_LOOP for (uint i = 0u; i < count && i < 4096u; ++i)
        {
            uint a = data + i * 24u;
            float3 at = LiberaWorldFieldFloat3(a LIBERA_CONTEXT_ARGS);
            float reach = LiberaWorldFieldFloat(a + 3u LIBERA_CONTEXT_ARGS);
            float3 axis0 = LiberaWorldFieldFloat3(a + 4u LIBERA_CONTEXT_ARGS);
            float strength = LiberaWorldFieldFloat(a + 7u LIBERA_CONTEXT_ARGS);
            float3 axis1 = LiberaWorldFieldFloat3(a + 8u LIBERA_CONTEXT_ARGS);
            float coreShape = LiberaWorldFieldFloat(a + 11u LIBERA_CONTEXT_ARGS);
            float3 axis2 = LiberaWorldFieldFloat3(a + 12u LIBERA_CONTEXT_ARGS);
            float mode = LiberaWorldFieldFloat(a + 15u LIBERA_CONTEXT_ARGS);
            float3 extent = LiberaWorldFieldFloat3(a + 16u LIBERA_CONTEXT_ARGS);
            float3 pushAxis = LiberaWorldFieldFloat3(a + 20u LIBERA_CONTEXT_ARGS);
            float3 core = at;
            if (coreShape > 0.5)
            {
                float3 r = p - at;
                core += axis0 * clamp(dot(r, axis0), -extent.x, extent.x) + axis1 * clamp(dot(r, axis1), -extent.y, extent.y) +
                    axis2 * clamp(dot(r, axis2), -extent.z, extent.z);
            }
            float3 delta = core - p;
            float gap = length(delta);
            if (!(gap < reach)) continue;
            float weight = 1.0 - gap / reach;
            float3 push = float3(0.0, 0.0, 0.0);
            if (mode > 1.5) push = LiberaWorldFieldNormalize(cross(pushAxis, p - at));
            else if (mode > 0.5) push = pushAxis;
            else if (gap > 0.0) push = delta / gap;
            else push = LiberaWorldFieldNormalize(at - p);
            push *= strength * weight;
            inside = 1.0;
            found += 1.0;
            if (gap < distanceOut || found == 1.0) { distanceOut = gap; worldNearest = core; }
            float measure = weight * abs(strength);
            if (combine == 0u) { influence = max(influence, weight); worldForce += push; }
            else if (!any || (combine == 1u ? measure > chosen : measure < chosen))
            {
                any = true;
                chosen = measure;
                influence = weight;
                worldForce = push;
            }
        }
        if (inside != 0.0 && distanceOut > 0.0) worldDirection = (worldNearest - p) / distanceOut;
        // Lingering wind (shared grid): trilinear lookup of the block at word 20, added to Force.
        uint block = LiberaWorldFieldWord(d + 20u LIBERA_CONTEXT_ARGS);
        if (block != 0u)
        {
            float3 lingerOrigin = LiberaWorldFieldFloat3(block LIBERA_CONTEXT_ARGS);
            float lingerCell = LiberaWorldFieldFloat(block + 3u LIBERA_CONTEXT_ARGS);
            int3 lingerDims = int3(int(LiberaWorldFieldWord(block + 4u LIBERA_CONTEXT_ARGS)), int(LiberaWorldFieldWord(block + 5u LIBERA_CONTEXT_ARGS)),
                int(LiberaWorldFieldWord(block + 6u LIBERA_CONTEXT_ARGS)));
            float3 u = (p - lingerOrigin) / lingerCell - 0.5;
            if (u.x > -1.0 && u.y > -1.0 && u.z > -1.0 && u.x < float(lingerDims.x) && u.y < float(lingerDims.y) && u.z < float(lingerDims.z))
            {
                int3 i0 = int3(floor(u));
                float3 f = u - float3(i0);
                for (uint corner = 0u; corner < 8u; ++corner)
                {
                    int3 c = i0 + int3(int(corner & 1u), int((corner >> 1u) & 1u), int((corner >> 2u) & 1u));
                    float3 w3 = float3((corner & 1u) != 0u ? f.x : 1.0 - f.x, (corner & 2u) != 0u ? f.y : 1.0 - f.y,
                        (corner & 4u) != 0u ? f.z : 1.0 - f.z);
                    if (c.x < 0 || c.y < 0 || c.z < 0 || c.x >= lingerDims.x || c.y >= lingerDims.y || c.z >= lingerDims.z) continue;
                    uint cellIndex = uint((c.z * lingerDims.y + c.y) * lingerDims.x + c.x);
                    worldForce += LiberaWorldFieldFloat3(block + 8u + cellIndex * 4u LIBERA_CONTEXT_ARGS) * (w3.x * w3.y * w3.z);
                }
            }
        }
    }
    else if (kind == 4u)
    {
        // External shapes (20 floats each): signed distance to the nearest surface, outward normal, push out.
        float strength = LiberaWorldFieldFloat(d + 19u LIBERA_CONTEXT_ARGS);
        float best = 3.402823e38;
        LIBERA_LOOP for (uint i = 0u; i < count && i < 4096u; ++i)
        {
            uint e = data + i * 20u;
            float3 center = LiberaWorldFieldFloat3(e LIBERA_CONTEXT_ARGS);
            float type = LiberaWorldFieldFloat(e + 3u LIBERA_CONTEXT_ARGS);
            float3 axis0 = LiberaWorldFieldFloat3(e + 4u LIBERA_CONTEXT_ARGS);
            float3 axis1 = LiberaWorldFieldFloat3(e + 8u LIBERA_CONTEXT_ARGS);
            float3 axis2 = LiberaWorldFieldFloat3(e + 12u LIBERA_CONTEXT_ARGS);
            float3 extent = float3(LiberaWorldFieldFloat(e + 7u LIBERA_CONTEXT_ARGS), LiberaWorldFieldFloat(e + 11u LIBERA_CONTEXT_ARGS),
                LiberaWorldFieldFloat(e + 15u LIBERA_CONTEXT_ARGS));
            float3 r = p - center;
            float3 l = float3(dot(r, axis0), dot(r, axis1), dot(r, axis2));
            float gap = 0.0;
            float3 normal = axis2;
            float3 surface = center;
            if (type > 1.5)
            {
                float3 q = clamp(l, -extent, extent);
                float3 outside = l - q;
                float outsideLength = length(outside);
                if (outsideLength > 0.0)
                {
                    float3 n = outside / outsideLength;
                    normal = axis0 * n.x + axis1 * n.y + axis2 * n.z;
                    surface = center + axis0 * q.x + axis1 * q.y + axis2 * q.z;
                    gap = outsideLength;
                }
                else
                {
                    // Nearest face, without dynamic vector indexing (D3D11 cannot keep the loop otherwise).
                    float3 room = extent - abs(l);
                    float3 pick = room.x <= room.y && room.x <= room.z ? float3(1.0, 0.0, 0.0)
                        : (room.y <= room.z ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0));
                    float3 n = pick * float3(l.x < 0.0 ? -1.0 : 1.0, l.y < 0.0 ? -1.0 : 1.0, l.z < 0.0 ? -1.0 : 1.0);
                    float3 s = l * (float3(1.0, 1.0, 1.0) - pick) + n * extent;
                    normal = axis0 * n.x + axis1 * n.y + axis2 * n.z;
                    surface = center + axis0 * s.x + axis1 * s.y + axis2 * s.z;
                    gap = -dot(room, pick);
                }
            }
            else
            {
                float3 core = center;
                if (type > 0.5) core += axis2 * clamp(l.z, -extent.z, extent.z);
                float3 offset = p - core;
                float outLength = length(offset);
                normal = outLength > 0.0 ? offset / outLength : axis2;
                surface = core + normal * extent.x;
                gap = outLength - extent.x;
            }
            if (!(gap < radius)) continue;
            float weight = gap <= 0.0 ? 1.0 : 1.0 - gap / radius;
            float3 push = normal * strength * weight;
            found += 1.0;
            if (gap < best)
            {
                best = gap;
                worldNearest = surface;
                worldDirection = normal;
                worldVelocity = LiberaWorldFieldFloat3(e + 16u LIBERA_CONTEXT_ARGS);
            }
            float measure = weight * abs(strength);
            if (combine == 0u) { influence = max(influence, weight); worldForce += push; }
            else if (!any || (combine == 1u ? measure > chosen : measure < chosen))
            {
                any = true;
                chosen = measure;
                influence = weight;
                worldForce = push;
            }
        }
        if (found > 0.0)
        {
            distanceOut = best;
            inside = best <= 0.0 ? 1.0 : 0.0;
        }
    }

    if (selector == 0u) return float4(influence, 0.0, 0.0, 0.0);
    if (selector == 1u) return float4(inside, 0.0, 0.0, 0.0);
    if (selector == 2u) return float4(distanceOut, 0.0, 0.0, 0.0);
    if (selector == 3u) return float4(found, 0.0, 0.0, 0.0);
    if (selector == 4u) return float4(LiberaWorldFieldNormalize(LiberaWorldFieldVector(14u, worldDirection LIBERA_CONTEXT_ARGS)), 0.0);
    if (selector == 7u) return float4(LiberaWorldFieldPoint(14u, worldNearest LIBERA_CONTEXT_ARGS), 0.0);
    if (selector == 10u) return float4(LiberaWorldFieldVector(14u, worldForce LIBERA_CONTEXT_ARGS), 0.0);
    if (selector == 13u) return float4(along, 0.0, 0.0, 0.0);
    if (selector == 14u)
        return hasTangent ? float4(LiberaWorldFieldNormalize(LiberaWorldFieldVector(14u, worldTangent LIBERA_CONTEXT_ARGS)), 0.0) : zero;
    if (selector == 17u) return float4(captured, 0.0, 0.0, 0.0);
    if (selector == 18u) return float4(sinceCaptured, 0.0, 0.0, 0.0);
    if (selector == 19u) return float4(captureOrder, 0.0, 0.0, 0.0);
    if (selector == 20u) return float4(LiberaWorldFieldVector(14u, worldVelocity LIBERA_CONTEXT_ARGS), 0.0);
    if (selector == 23u) return carried;
    return zero;
}
