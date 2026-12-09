// Point Sets for GPU particles (docs/design/point-sets-attributes.md): the GPU twin of
// point_set::PointSet::sample and read (Runtime/Core/LbPointSet.cpp), reading the block that
// point_set::packGpu appends to the World Field data (header word 26). Keep the two in step.
// A Location holds (set * 4 + domain, index, u, v); domain 0 is a point, 1 a triangle.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

uint LiberaPointSetWord(uint index LIBERA_CONTEXT_PARAMS) { return LIBERA_LOAD(WorldFieldData, index); }
float LiberaPointSetFloat(uint index LIBERA_CONTEXT_PARAMS) { return asfloat(LIBERA_LOAD(WorldFieldData, index)); }

// The block's word offset, or 0 when the scope packed no Point Set.
uint LiberaPointSetBlock(uint unused LIBERA_CONTEXT_PARAMS)
{
    uint words = LIBERA_CONST(WorldFieldWordCount);
    if (words < 32u || LiberaPointSetWord(0u LIBERA_CONTEXT_ARGS) != 0x3146574Cu) return 0u;
    uint block = LiberaPointSetWord(26u LIBERA_CONTEXT_ARGS);
    return block < words ? block : 0u;
}

// The header word of set `set`, or 0 when there is no such set.
uint LiberaPointSetHeader(uint block, uint set LIBERA_CONTEXT_PARAMS)
{
    if (block == 0u || set >= LiberaPointSetWord(block LIBERA_CONTEXT_ARGS)) return 0u;
    return block + 1u + set * 21u;
}

float LiberaPointSetCount(uint set, uint domain LIBERA_CONTEXT_PARAMS)
{
    uint header = LiberaPointSetHeader(LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS), set LIBERA_CONTEXT_ARGS);
    return header == 0u || domain > 1u ? 0.0 : float(LiberaPointSetWord(header + domain LIBERA_CONTEXT_ARGS));
}

// Picks a Location: an index >= 0 picks that element (wrapped); otherwise points are uniform and
// triangles are picked by area (upper bound in the running area table), with uniform barycentrics.
// The three random values come from the particle seed and the stream, so Spawn and Update agree.
float4 LiberaPointSetSample(uint set, uint domain, float index, uint seed, float stream LIBERA_CONTEXT_PARAMS)
{
    float4 empty = float4(float(set * 4u + min(domain, 1u)), 0.0, 0.0, 0.0);
    uint block = LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS);
    uint header = LiberaPointSetHeader(block, set LIBERA_CONTEXT_ARGS);
    if (header == 0u || domain > 1u) return empty;
    uint count = LiberaPointSetWord(header + domain LIBERA_CONTEXT_ARGS);
    if (count == 0u) return empty;
    uint s = uint(max(stream, 0.0)) * 3u;
    float r0 = LiberaGpuRandom(seed ^ LiberaGpuHash(s + 1u));
    float r1 = LiberaGpuRandom(seed ^ LiberaGpuHash(s + 2u));
    float r2 = LiberaGpuRandom(seed ^ LiberaGpuHash(s + 3u));
    uint picked = 0u;
    if (index >= 0.0) picked = uint(floor(index)) % count;
    else if (domain == 0u && LiberaPointSetWord(header + 16u LIBERA_CONTEXT_ARGS) == 0u) picked = min(uint(r0 * float(count)), count - 1u);
    else
    {
        // Running tables: triangle area (times weight when weighted, words 9-10) or point weight (words 16-17).
        float area = LiberaPointSetFloat(header + (domain == 0u ? 17u : 10u) LIBERA_CONTEXT_ARGS);
        if (!(area > 0.0)) return empty;
        float target = r0 * area;
        uint table = block + LiberaPointSetWord(header + (domain == 0u ? 16u : 9u) LIBERA_CONTEXT_ARGS);
        uint low = 0u;
        uint high = count;
        LIBERA_LOOP for (uint step = 0u; step < 32u && low < high; ++step)
        {
            uint middle = (low + high) / 2u;
            if (LiberaPointSetFloat(table + middle LIBERA_CONTEXT_ARGS) > target) high = middle;
            else low = middle + 1u;
        }
        picked = min(low, count - 1u);
    }
    float u = 0.0;
    float v = 0.0;
    // Lines (header word 11 bit 1, Topology Points): uniform along the segment (a, b, b).
    if (domain == 1u && (LiberaPointSetWord(header + 11u LIBERA_CONTEXT_ARGS) & 1u) != 0u) u = r1;
    else if (domain == 1u)
    {
        float root = sqrt(r1);
        u = root * (1.0 - r2);
        v = root * r2;
    }
    return float4(float(set * 4u + domain), float(picked), u, v);
}

float4 LiberaPointSetLanes(uint column, uint index, uint width LIBERA_CONTEXT_PARAMS)
{
    uint base = column + index * width;
    float4 value = float4(0.0, 0.0, 0.0, 0.0);
    value.x = LiberaPointSetFloat(base LIBERA_CONTEXT_ARGS);
    value.y = LiberaPointSetFloat(base + 1u LIBERA_CONTEXT_ARGS);
    if (width > 2u) value.z = LiberaPointSetFloat(base + 2u LIBERA_CONTEXT_ARGS);
    if (width > 3u) value.w = LiberaPointSetFloat(base + 3u LIBERA_CONTEXT_ARGS);
    return value;
}

// One point's attribute; skinned sets (header word 11 bit 2) skin Position (as a point) and Normal and
// Tangent (as directions) with the point's four bones: sum of weight * pose matrix (3x4, row-major).
float4 LiberaPointSetCorner(uint block, uint header, uint column, uint index, uint width LIBERA_CONTEXT_PARAMS)
{
    uint values = block + LiberaPointSetWord(header + 2u + column LIBERA_CONTEXT_ARGS);
    float4 value = LiberaPointSetLanes(values, index, width LIBERA_CONTEXT_ARGS);
    // Morphs (words 18-20) move Position and Normal by sum(weight * delta) before skinning.
    uint morphs = LiberaPointSetWord(header + 19u LIBERA_CONTEXT_ARGS);
    if (morphs != 0u && column <= 1u)
    {
        uint points = LiberaPointSetWord(header LIBERA_CONTEXT_ARGS);
        uint deltas = block + LiberaPointSetWord(header + 18u LIBERA_CONTEXT_ARGS) + index * 6u + column * 3u;
        uint morphWeights = block + LiberaPointSetWord(header + 20u LIBERA_CONTEXT_ARGS);
        LIBERA_LOOP for (uint morph = 0u; morph < morphs && morph < 256u; ++morph)
        {
            float morphWeight = LiberaPointSetFloat(morphWeights + morph LIBERA_CONTEXT_ARGS);
            if (morphWeight == 0.0) continue;
            value.xyz += morphWeight * LiberaPointSetLanes(deltas + morph * points * 6u, 0u, 3u LIBERA_CONTEXT_ARGS).xyz;
        }
    }
    if (column > 2u || (LiberaPointSetWord(header + 11u LIBERA_CONTEXT_ARGS) & 2u) == 0u) return value;
    uint bones = block + LiberaPointSetWord(header + 12u LIBERA_CONTEXT_ARGS) + index * 2u;
    uint weights = block + LiberaPointSetWord(header + 13u LIBERA_CONTEXT_ARGS) + index * 4u;
    uint pose = block + LiberaPointSetWord(header + 14u LIBERA_CONTEXT_ARGS);
    float4 rest = float4(value.xyz, column == 0u ? 1.0 : 0.0);
    float3 skinned = float3(0.0, 0.0, 0.0);
    bool any = false;
    LIBERA_LOOP for (uint lane = 0u; lane < 4u; ++lane)
    {
        float weight = LiberaPointSetFloat(weights + lane LIBERA_CONTEXT_ARGS);
        if (weight == 0.0) continue;
        any = true;
        uint pair = LiberaPointSetWord(bones + lane / 2u LIBERA_CONTEXT_ARGS);
        uint boneWord = pose + ((lane % 2u) == 0u ? (pair & 0xFFFFu) : (pair >> 16u)) * 12u;
        skinned.x += weight * dot(LiberaPointSetLanes(boneWord, 0u, 4u LIBERA_CONTEXT_ARGS), rest);
        skinned.y += weight * dot(LiberaPointSetLanes(boneWord + 4u, 0u, 4u LIBERA_CONTEXT_ARGS), rest);
        skinned.z += weight * dot(LiberaPointSetLanes(boneWord + 8u, 0u, 4u LIBERA_CONTEXT_ARGS), rest);
    }
    if (any) value.xyz = skinned;
    return value;
}

// An attribute column at a Location (0 Position, 1 Normal, 2 Tangent, 3 UV0, 4 UV1, 5 Color). Triangles
// blend their corners; normals are renormalised, falling back to the geometric normal (triangles)
// or +Y (points). Zero for a Location outside the set.
float4 LiberaPointSetRead(float4 location, uint column LIBERA_CONTEXT_PARAMS)
{
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    if (!(location.x >= 0.0) || !(location.y >= 0.0) || column > 5u) return zero;
    uint packed = uint(location.x);
    uint domain = packed % 4u;
    uint block = LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS);
    uint header = LiberaPointSetHeader(block, packed / 4u LIBERA_CONTEXT_ARGS);
    if (header == 0u || domain > 1u) return zero;
    uint index = uint(location.y);
    if (index >= LiberaPointSetWord(header + domain LIBERA_CONTEXT_ARGS)) return zero;
    uint width = column <= 1u ? 3u : (column == 3u || column == 4u ? 2u : 4u);
    float4 value = zero;
    uint a = index;
    uint b = index;
    uint c = index;
    if (domain == 0u) value = LiberaPointSetCorner(block, header, column, index, width LIBERA_CONTEXT_ARGS);
    else
    {
        uint faceWord = block + LiberaPointSetWord(header + 8u LIBERA_CONTEXT_ARGS) + index * 3u;
        a = LiberaPointSetWord(faceWord LIBERA_CONTEXT_ARGS);
        b = LiberaPointSetWord(faceWord + 1u LIBERA_CONTEXT_ARGS);
        c = LiberaPointSetWord(faceWord + 2u LIBERA_CONTEXT_ARGS);
        value = LiberaPointSetCorner(block, header, column, a, width LIBERA_CONTEXT_ARGS) * (1.0 - location.z - location.w) +
            LiberaPointSetCorner(block, header, column, b, width LIBERA_CONTEXT_ARGS) * location.z +
            LiberaPointSetCorner(block, header, column, c, width LIBERA_CONTEXT_ARGS) * location.w;
    }
    if (column == 1u)
    {
        float magnitude = length(value.xyz);
        if (magnitude > 0.0) value.xyz = value.xyz / magnitude;
        else if (domain == 0u) value.xyz = float3(0.0, 1.0, 0.0);
        else
        {
            float3 pa = LiberaPointSetCorner(block, header, 0u, a, 3u LIBERA_CONTEXT_ARGS).xyz;
            float3 face = cross(LiberaPointSetCorner(block, header, 0u, b, 3u LIBERA_CONTEXT_ARGS).xyz - pa,
                LiberaPointSetCorner(block, header, 0u, c, 3u LIBERA_CONTEXT_ARGS).xyz - pa);
            float faceLength = length(face);
            value.xyz = faceLength > 0.0 ? face / faceLength : float3(0.0, 1.0, 0.0);
        }
        value.w = 0.0;
    }
    return value;
}
