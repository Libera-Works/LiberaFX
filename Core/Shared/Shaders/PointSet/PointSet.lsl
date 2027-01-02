// Point Sets for GPU particles (docs/design/point-sets-attributes.md): the GPU twin of
// point_set::PointSet::sample and read (Core/Source/PointSets/LbPointSet.cpp), reading the block that
// point_set::packGpu appends to the World Field data (header word 26). Keep the two in step.
// A Location holds (set * 4 + domain, index, u, v); domain 0 is a point, 1 a triangle (a segment for
// lines and curves, u along it).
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
    return block + 1u + set * 26u;
}

// #101 pick list of a domain (header word 25): the word holding its count, or 0 when the set is unweighted (or no
// element of the domain weighs above 0); the indices follow the count.
uint LiberaPointSetPicks(uint block, uint header, uint domain LIBERA_CONTEXT_PARAMS)
{
    uint table = LiberaPointSetWord(header + 25u LIBERA_CONTEXT_ARGS);
    if (table == 0u) return 0u;
    uint list = LiberaPointSetWord(block + table + domain LIBERA_CONTEXT_ARGS);
    return list == 0u ? 0u : block + list;
}

// The elements an index pick counts through: the selected part of a weighted set, else all.
float LiberaPointSetCount(uint set, uint domain LIBERA_CONTEXT_PARAMS)
{
    uint block = LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS);
    uint header = LiberaPointSetHeader(block, set LIBERA_CONTEXT_ARGS);
    if (header == 0u || domain > 1u) return 0.0;
    uint picks = LiberaPointSetPicks(block, header, domain LIBERA_CONTEXT_ARGS);
    return float(picks != 0u ? LiberaPointSetWord(picks LIBERA_CONTEXT_ARGS) : LiberaPointSetWord(header + domain LIBERA_CONTEXT_ARGS));
}

// Picks a Location: an index >= 0 picks that element (wrapped; a weighted set counts only its selected part, #101);
// otherwise points are uniform and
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
    // #213: the particle's Seed with the reserved Point Set sample (0xffffff02), as the CPU.
    uint s = uint(max(stream, 0.0)) * 3u;
    float r0 = LiberaRandomUnit(seed, 0xffffff02u, s);
    float r1 = LiberaRandomUnit(seed, 0xffffff02u, s + 1u);
    float r2 = LiberaRandomUnit(seed, 0xffffff02u, s + 2u);
    uint picked = 0u;
    if (index >= 0.0)
    {
        uint picks = LiberaPointSetPicks(block, header, domain LIBERA_CONTEXT_ARGS);
        uint selected = picks != 0u ? LiberaPointSetWord(picks LIBERA_CONTEXT_ARGS) : 0u;
        picked = selected != 0u ? LiberaPointSetWord(picks + 1u + uint(floor(index)) % selected LIBERA_CONTEXT_ARGS) : uint(floor(index)) % count;
    }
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

// Curve sets (#105, header word 11 bit 8; point_set::PointSet::configureCurve and appendGpuCurve in
// Core/Source/PointSets/LbPointSetCurve.cpp). Word 22: 145 floats a segment: the running length at its end,
// P0-P3 of its cubic Bezier, then 33 step ends (equal lengths) of (t, transported normal). Word 23:
// twist, total length, then 5 floats a knot (up roll, roll, scale xyz).
float3 LiberaPointSetCurvePoint(uint controls, float t LIBERA_CONTEXT_PARAMS)
{
    float s = 1.0 - t;
    return LiberaPointSetLanes(controls, 0u, 3u LIBERA_CONTEXT_ARGS).xyz * (s * s * s) +
        LiberaPointSetLanes(controls, 1u, 3u LIBERA_CONTEXT_ARGS).xyz * (3.0 * s * s * t) +
        LiberaPointSetLanes(controls, 2u, 3u LIBERA_CONTEXT_ARGS).xyz * (3.0 * s * t * t) +
        LiberaPointSetLanes(controls, 3u, 3u LIBERA_CONTEXT_ARGS).xyz * (t * t * t);
}

float3 LiberaPointSetCurveDerivative(uint controls, float t LIBERA_CONTEXT_PARAMS)
{
    float s = 1.0 - t;
    float3 p0 = LiberaPointSetLanes(controls, 0u, 3u LIBERA_CONTEXT_ARGS).xyz;
    float3 p1 = LiberaPointSetLanes(controls, 1u, 3u LIBERA_CONTEXT_ARGS).xyz;
    float3 p2 = LiberaPointSetLanes(controls, 2u, 3u LIBERA_CONTEXT_ARGS).xyz;
    float3 p3 = LiberaPointSetLanes(controls, 3u, 3u LIBERA_CONTEXT_ARGS).xyz;
    return (p1 - p0) * (3.0 * s * s) + (p2 - p1) * (6.0 * s * t) + (p3 - p2) * (3.0 * t * t);
}

// The unit direction of travel; where the derivative vanishes, a nearby one, then the chord, then +Z.
float3 LiberaPointSetCurveTangent(uint controls, float t LIBERA_CONTEXT_PARAMS)
{
    float3 d = LiberaPointSetCurveDerivative(controls, t LIBERA_CONTEXT_ARGS);
    if (length(d) > 1e-12) return normalize(d);
    float nearby = t < 0.5 ? t + 0.001 : t - 0.001;
    d = LiberaPointSetCurveDerivative(controls, clamp(nearby, 0.0, 1.0) LIBERA_CONTEXT_ARGS);
    if (length(d) > 1e-12) return normalize(d);
    d = LiberaPointSetLanes(controls, 3u, 3u LIBERA_CONTEXT_ARGS).xyz - LiberaPointSetLanes(controls, 0u, 3u LIBERA_CONTEXT_ARGS).xyz;
    if (length(d) > 1e-12) return normalize(d);
    return float3(0.0, 0.0, 1.0);
}

// v without its part along unit t, normalised; any perpendicular when v is parallel to t.
float3 LiberaPointSetPerpendicular(float3 v, float3 t)
{
    float3 p = v - t * dot(v, t);
    if (length(p) > 1e-6) return normalize(p);
    float3 other = float3(0.0, 1.0, 0.0);
    if (abs(t.y) >= 0.9) other = float3(1.0, 0.0, 0.0);
    return normalize(other - t * dot(other, t));
}

// Several curves in one set (#116; bit 9 of header word 21): the word of their table, which follows the last knot, or 0 for
// one curve. It holds their count, then 4 words a curve and once more for the end: first knot, first segment, closed, twist.
uint LiberaPointSetStrips(uint block, uint header LIBERA_CONTEXT_PARAMS)
{
    if ((LiberaPointSetWord(header + 21u LIBERA_CONTEXT_ARGS) & 512u) == 0u) return 0u;
    return block + LiberaPointSetWord(header + 23u LIBERA_CONTEXT_ARGS) + 2u + LiberaPointSetWord(header LIBERA_CONTEXT_ARGS) * 5u;
}

// The curve that a number means: numbers past the last one begin again.
uint LiberaPointSetStripNumber(uint strips, float number LIBERA_CONTEXT_PARAMS)
{
    if (strips == 0u) return 0u;
    uint count = LiberaPointSetWord(strips LIBERA_CONTEXT_ARGS);
    float many = float(count);
    float whole = floor(number);
    float rest = whole - floor(whole / many) * many;
    if (!(rest >= 0.0 && rest < many)) return 0u;
    return min(uint(rest), count - 1u);
}

// The curve that holds knot (word 0) or segment (word 1) `index`: the last one that starts at or before it.
uint LiberaPointSetStripOf(uint strips, uint index, uint word LIBERA_CONTEXT_PARAMS)
{
    if (strips == 0u) return 0u;
    uint low = 0u;
    uint high = LiberaPointSetWord(strips LIBERA_CONTEXT_ARGS);
    LIBERA_LOOP for (uint search = 0u; search < 32u && low < high; ++search)
    {
        uint middle = (low + high) / 2u;
        if (LiberaPointSetWord(strips + 1u + middle * 4u + word LIBERA_CONTEXT_ARGS) > index) high = middle;
        else low = middle + 1u;
    }
    return max(low, 1u) - 1u;
}

// A curve's first knot, first segment, knots and segments. It is closed when it has as many segments as knots.
uint4 LiberaPointSetStripPart(uint header, uint strips, uint strip LIBERA_CONTEXT_PARAMS)
{
    if (strips == 0u) return uint4(0u, 0u, LiberaPointSetWord(header LIBERA_CONTEXT_ARGS), LiberaPointSetWord(header + 1u LIBERA_CONTEXT_ARGS));
    uint entry = strips + 1u + strip * 4u;
    uint knot = LiberaPointSetWord(entry LIBERA_CONTEXT_ARGS);
    uint segment = LiberaPointSetWord(entry + 1u LIBERA_CONTEXT_ARGS);
    return uint4(knot, segment, LiberaPointSetWord(entry + 4u LIBERA_CONTEXT_ARGS) - knot, LiberaPointSetWord(entry + 5u LIBERA_CONTEXT_ARGS) - segment);
}

// The running length before segment `segment` of the segment table. An if, not ?:, so nothing loads below the table.
float LiberaPointSetLengthBefore(uint table, uint segment LIBERA_CONTEXT_PARAMS)
{
    float before = 0.0;
    if (segment > 0u) before = LiberaPointSetFloat(table + (segment - 1u) * 145u LIBERA_CONTEXT_ARGS);
    return before;
}

// A curve segment at u (by length): 0 Position, 1 Normal, 2 Tangent (w 1), 3 UV0 = (global u, u),
// 4 UV1 = (length, roll), 6 Binormal, 7 Scale. Normal and Binormal include the roll.
float4 LiberaPointSetCurveRead(uint block, uint header, uint segment, float u, uint column LIBERA_CONTEXT_PARAMS)
{
    uint segments = block + LiberaPointSetWord(header + 22u LIBERA_CONTEXT_ARGS);
    uint table = segments + segment * 145u;
    uint knots = block + LiberaPointSetWord(header + 23u LIBERA_CONTEXT_ARGS);
    float at = clamp(u, 0.0, 1.0);
    float x = at * 32.0;
    uint j = min(uint(x), 31u);
    float f = x - float(j);
    uint step = table + 13u + j * 4u;
    float t0 = LiberaPointSetFloat(step LIBERA_CONTEXT_ARGS);
    float t = t0 + (LiberaPointSetFloat(step + 4u LIBERA_CONTEXT_ARGS) - t0) * f;
    float begin = LiberaPointSetLengthBefore(segments, segment LIBERA_CONTEXT_ARGS);
    float along = begin + (LiberaPointSetFloat(table LIBERA_CONTEXT_ARGS) - begin) * at;
    float twist = LiberaPointSetFloat(knots LIBERA_CONTEXT_ARGS);
    float total = LiberaPointSetFloat(knots + 1u LIBERA_CONTEXT_ARGS);
    uint strips = LiberaPointSetStrips(block, header LIBERA_CONTEXT_ARGS);
    uint strip = LiberaPointSetStripOf(strips, segment, 1u LIBERA_CONTEXT_ARGS);
    uint4 part = LiberaPointSetStripPart(header, strips, strip LIBERA_CONTEXT_ARGS);
    if (strips != 0u)
    {
        // Lengths, u and the twist are those of the segment's own curve.
        float before = LiberaPointSetLengthBefore(segments, part.y LIBERA_CONTEXT_ARGS);
        twist = LiberaPointSetFloat(strips + 4u + strip * 4u LIBERA_CONTEXT_ARGS);
        total = LiberaPointSetLengthBefore(segments, part.y + part.w LIBERA_CONTEXT_ARGS) - before;
        along = along - before;
    }
    if (column == 0u) return float4(LiberaPointSetCurvePoint(table + 1u, t LIBERA_CONTEXT_ARGS), 0.0);
    if (column == 3u) return float4(total > 0.0 ? along / total : 0.0, at, 0.0, 0.0);
    uint place = segment - part.y;
    uint a = knots + 2u + (part.x + place) * 5u;
    uint b = knots + 2u + (part.x + (place + 1u) % max(part.z, 1u)) * 5u;
    if (column == 7u)
        return float4(lerp(LiberaPointSetLanes(a + 2u, 0u, 3u LIBERA_CONTEXT_ARGS).xyz, LiberaPointSetLanes(b + 2u, 0u, 3u LIBERA_CONTEXT_ARGS).xyz, at), 0.0);
    // Up rolls blend the shorter way round; knot rolls blend as given.
    float upA = LiberaPointSetFloat(a LIBERA_CONTEXT_ARGS);
    float upDelta = LiberaPointSetFloat(b LIBERA_CONTEXT_ARGS) - upA;
    upDelta -= 6.28318530718 * floor(upDelta / 6.28318530718 + 0.5);
    float rollA = LiberaPointSetFloat(a + 1u LIBERA_CONTEXT_ARGS);
    float roll = upA + upDelta * at + rollA + (LiberaPointSetFloat(b + 1u LIBERA_CONTEXT_ARGS) - rollA) * at;
    if (column == 4u) return float4(along, roll, 0.0, 0.0);
    float3 tangent = LiberaPointSetCurveTangent(table + 1u, t LIBERA_CONTEXT_ARGS);
    if (column == 2u) return float4(tangent, 1.0);
    float3 transported = lerp(LiberaPointSetLanes(step + 1u, 0u, 3u LIBERA_CONTEXT_ARGS).xyz,
        LiberaPointSetLanes(step + 5u, 0u, 3u LIBERA_CONTEXT_ARGS).xyz, f);
    float angle = roll + (total > 0.0 ? twist * along / total : 0.0);
    // Rodrigues about the unit tangent; the normal is perpendicular to it, so the axis term vanishes.
    float3 n = LiberaPointSetPerpendicular(transported, tangent);
    n = n * LiberaMathCos(angle) + cross(tangent, n) * LiberaMathSin(angle);
    if (column == 6u) return float4(cross(tangent, n), 0.0);
    return float4(n, 0.0);
}

// The Location at global u (0 to 1 by length; wrapped when closed, clamped when open) of curve number `curve`, or an empty one.
float4 LiberaPointSetCurveLocation(uint set, float curve, float u LIBERA_CONTEXT_PARAMS)
{
    float4 empty = float4(float(set * 4u + 1u), 0.0, 0.0, 0.0);
    uint block = LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS);
    uint header = LiberaPointSetHeader(block, set LIBERA_CONTEXT_ARGS);
    if (header == 0u || (LiberaPointSetWord(header + 11u LIBERA_CONTEXT_ARGS) & 8u) == 0u) return empty;
    uint table = block + LiberaPointSetWord(header + 22u LIBERA_CONTEXT_ARGS);
    uint strips = LiberaPointSetStrips(block, header LIBERA_CONTEXT_ARGS);
    uint4 part = LiberaPointSetStripPart(header, strips, LiberaPointSetStripNumber(strips, curve LIBERA_CONTEXT_ARGS) LIBERA_CONTEXT_ARGS);
    // A curve without knots: a place past the last segment, which reads zeros.
    if (part.w == 0u) return float4(empty.x, float(LiberaPointSetWord(header + 1u LIBERA_CONTEXT_ARGS)), 0.0, 0.0);
    float before = LiberaPointSetLengthBefore(table, part.y LIBERA_CONTEXT_ARGS);
    float total = LiberaPointSetLengthBefore(table, part.y + part.w LIBERA_CONTEXT_ARGS) - before;
    float wrapped = part.w == part.z ? u - floor(u) : clamp(u, 0.0, 1.0);
    float target = before + wrapped * total;
    uint low = part.y;
    uint high = part.y + part.w;
    LIBERA_LOOP for (uint search = 0u; search < 32u && low < high; ++search)
    {
        uint middle = (low + high) / 2u;
        if (LiberaPointSetFloat(table + middle * 145u LIBERA_CONTEXT_ARGS) > target) high = middle;
        else low = middle + 1u;
    }
    uint segment = min(low, part.y + part.w - 1u);
    float begin = LiberaPointSetLengthBefore(table, segment LIBERA_CONTEXT_ARGS);
    float span = LiberaPointSetFloat(table + segment * 145u LIBERA_CONTEXT_ARGS) - begin;
    return float4(float(set * 4u + 1u), float(segment), span > 0.0 ? clamp((target - begin) / span, 0.0, 1.0) : 0.0, 0.0);
}

// Curve picks (#105): mode 2 at global u, 3 Sweep (effect time / duration), 4 Uniform: spread over the
// particles spawned in this step (closed curves leave the end free, open ones reach it). `curve` (#116) is the number of the
// curve in a set of several.
float4 LiberaPointSetCurvePick(uint set, uint mode, float curve, float u, float duration, float time, uint spawnIndex, uint spawnCount LIBERA_CONTEXT_PARAMS)
{
    float at = u;
    if (mode == 3u)
    {
        at = 0.0;
        if (duration > 0.0) at = time / duration;
    }
    else if (mode == 4u)
    {
        uint block = LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS);
        uint header = LiberaPointSetHeader(block, set LIBERA_CONTEXT_ARGS);
        float spans = float(spawnCount) - 1.0;
        if (header != 0u && (LiberaPointSetWord(header + 11u LIBERA_CONTEXT_ARGS) & 8u) != 0u)
        {
            uint strips = LiberaPointSetStrips(block, header LIBERA_CONTEXT_ARGS);
            uint4 part = LiberaPointSetStripPart(header, strips, LiberaPointSetStripNumber(strips, curve LIBERA_CONTEXT_ARGS) LIBERA_CONTEXT_ARGS);
            if (part.w == part.z) spans = float(spawnCount);
        }
        at = 0.0;
        if (spans > 0.0 && spawnIndex < spawnCount) at = float(spawnIndex) / spans;
    }
    return LiberaPointSetCurveLocation(set, curve, at LIBERA_CONTEXT_ARGS);
}

// An attribute column at a Location (0 Position, 1 Normal, 2 Tangent, 3 UV0, 4 UV1, 5 Color; on a segment of a curve 6 Binormal, 7 Scale too). Triangles
// blend their corners; normals are renormalised, falling back to the geometric normal (triangles)
// or +Y (points). Zero for a Location outside the set.
float4 LiberaPointSetReadColumn(float4 location, uint column LIBERA_CONTEXT_PARAMS)
{
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    if (!(location.x >= 0.0) || !(location.y >= 0.0) || column > 7u) return zero;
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
    else if (column != 5u && (LiberaPointSetWord(header + 11u LIBERA_CONTEXT_ARGS) & 8u) != 0u)
        return LiberaPointSetCurveRead(block, header, index, location.z, column LIBERA_CONTEXT_ARGS);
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

// #107 user column k (runtime attribute 10 + k) at a Location: header word 24 points at a count and as many offsets (0 = the
// set has no such column), each column 4 floats a point. Triangles blend their corners, segments their two ends.
// Zero when the set has no such column or the Location is outside the set.
float4 LiberaPointSetReadUser(float4 location, uint column LIBERA_CONTEXT_PARAMS)
{
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    if (!(location.x >= 0.0) || !(location.y >= 0.0)) return zero;
    uint packed = uint(location.x);
    uint domain = packed % 4u;
    uint block = LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS);
    uint header = LiberaPointSetHeader(block, packed / 4u LIBERA_CONTEXT_ARGS);
    if (header == 0u || domain > 1u) return zero;
    uint table = LiberaPointSetWord(header + 24u LIBERA_CONTEXT_ARGS);
    if (table == 0u || column >= LiberaPointSetWord(block + table LIBERA_CONTEXT_ARGS)) return zero;
    uint offset = LiberaPointSetWord(block + table + 1u + column LIBERA_CONTEXT_ARGS);
    uint index = uint(location.y);
    if (offset == 0u || index >= LiberaPointSetWord(header + domain LIBERA_CONTEXT_ARGS)) return zero;
    uint values = block + offset;
    if (domain == 0u) return LiberaPointSetLanes(values + index * 4u, 0u, 4u LIBERA_CONTEXT_ARGS);
    uint faceWord = block + LiberaPointSetWord(header + 8u LIBERA_CONTEXT_ARGS) + index * 3u;
    uint a = LiberaPointSetWord(faceWord LIBERA_CONTEXT_ARGS);
    uint b = LiberaPointSetWord(faceWord + 1u LIBERA_CONTEXT_ARGS);
    uint c = LiberaPointSetWord(faceWord + 2u LIBERA_CONTEXT_ARGS);
    float4 va = LiberaPointSetLanes(values + a * 4u, 0u, 4u LIBERA_CONTEXT_ARGS);
    float4 vb = LiberaPointSetLanes(values + b * 4u, 0u, 4u LIBERA_CONTEXT_ARGS);
    if ((LiberaPointSetWord(header + 11u LIBERA_CONTEXT_ARGS) & 1u) != 0u)
    {
        float u = clamp(location.z, 0.0, 1.0);
        return va + (vb - va) * u;
    }
    float4 vc = LiberaPointSetLanes(values + c * 4u, 0u, 4u LIBERA_CONTEXT_ARGS);
    return va * (1.0 - location.z - location.w) + vb * location.z + vc * location.w;
}

// A column at a Location: the built-in columns, then 6 Binormal and 7 Scale, 8 and 9 the bones, then user columns from 10 (#107). Curves read their frame and
// knot scale (a knot as the start of its segment, the last one as the end of the curve); other sets give
// normal x tangent.xyz * tangent.w and a scale of 1.
// #101 Bone Indices (8) / Bone Weights (9): a skinned set's four bones and weights of a point; a triangle reads its
// corner with the largest barycentric weight. Zeros on sets without a skin.
float4 LiberaPointSetReadBones(float4 location, uint column LIBERA_CONTEXT_PARAMS)
{
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    if (!(location.x >= 0.0) || !(location.y >= 0.0)) return zero;
    uint packed = uint(location.x);
    uint domain = packed % 4u;
    uint block = LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS);
    uint header = LiberaPointSetHeader(block, packed / 4u LIBERA_CONTEXT_ARGS);
    if (header == 0u || domain > 1u || (LiberaPointSetWord(header + 11u LIBERA_CONTEXT_ARGS) & 2u) == 0u) return zero;
    uint index = uint(location.y);
    if (index >= LiberaPointSetWord(header + domain LIBERA_CONTEXT_ARGS)) return zero;
    uint vertex = index;
    if (domain == 1u)
    {
        float w0 = 1.0 - location.z - location.w;
        uint corner = location.z > w0 && location.z >= location.w ? 1u : (location.w > w0 ? 2u : 0u);
        vertex = LiberaPointSetWord(block + LiberaPointSetWord(header + 8u LIBERA_CONTEXT_ARGS) + index * 3u + corner LIBERA_CONTEXT_ARGS);
    }
    if (column == 9u) return LiberaPointSetLanes(block + LiberaPointSetWord(header + 13u LIBERA_CONTEXT_ARGS), vertex, 4u LIBERA_CONTEXT_ARGS);
    uint bones = block + LiberaPointSetWord(header + 12u LIBERA_CONTEXT_ARGS) + vertex * 2u;
    uint low = LiberaPointSetWord(bones LIBERA_CONTEXT_ARGS);
    uint high = LiberaPointSetWord(bones + 1u LIBERA_CONTEXT_ARGS);
    return float4(float(low & 0xffffu), float(low >> 16u), float(high & 0xffffu), float(high >> 16u));
}

float4 LiberaPointSetRead(float4 location, uint column LIBERA_CONTEXT_PARAMS)
{
    if (column == 8u || column == 9u) return LiberaPointSetReadBones(location, column LIBERA_CONTEXT_ARGS);
    if (column >= 10u) return LiberaPointSetReadUser(location, column - 10u LIBERA_CONTEXT_ARGS);
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    uint first = column;
    uint count = 1u;
    if (column > 5u)
    {
        if (!(location.x >= 0.0) || !(location.y >= 0.0)) return zero;
        uint packed = uint(location.x);
        uint domain = packed % 4u;
        uint block = LiberaPointSetBlock(0u LIBERA_CONTEXT_ARGS);
        uint header = LiberaPointSetHeader(block, packed / 4u LIBERA_CONTEXT_ARGS);
        if (header == 0u || domain > 1u) return zero;
        uint index = uint(location.y);
        if (index >= LiberaPointSetWord(header + domain LIBERA_CONTEXT_ARGS)) return zero;
        if ((LiberaPointSetWord(header + 11u LIBERA_CONTEXT_ARGS) & 8u) != 0u)
        {
            if (domain == 0u)
            {
                // A knot is the start of its segment; the last one of an open curve is the end of the segment before.
                uint strips = LiberaPointSetStrips(block, header LIBERA_CONTEXT_ARGS);
                uint4 part = LiberaPointSetStripPart(header, strips, LiberaPointSetStripOf(strips, index, 0u LIBERA_CONTEXT_ARGS) LIBERA_CONTEXT_ARGS);
                uint segment = part.y + (index - part.x);
                float u = 0.0;
                if (segment >= part.y + part.w)
                {
                    segment = part.y + part.w - 1u;
                    u = 1.0;
                }
                location = float4(float(packed + 1u), float(segment), u, 0.0);
            }
        }
        else if (column == 7u) return float4(1.0, 1.0, 1.0, 0.0);
        else
        {
            first = 1u;
            count = 2u;
        }
    }
    // One call for the one or two columns: FXC compiles a function again for each place that calls it (#577).
    float4 one = zero;
    float4 two = zero;
    LIBERA_LOOP for (uint turn = 0u; turn < count; ++turn)
    {
        float4 value = LiberaPointSetReadColumn(location, first + turn LIBERA_CONTEXT_ARGS);
        if (turn == 0u) one = value;
        else two = value;
    }
    if (count == 1u) return one;
    return float4(cross(one.xyz, two.xyz) * two.w, 0.0);
}
