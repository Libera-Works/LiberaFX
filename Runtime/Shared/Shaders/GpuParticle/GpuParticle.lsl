// The GPU particle simulation interpreter. Shared operations come from GpuInterpreterCore.lsl;
// this kernel adds particle attributes (with custom attributes), emitter globals, flow maps,
// 2D and volume fields (op 52/53), World Fields (op 54), Scene Depth (op 55/56) and the recorded-frame trace.
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

// #128: the first of the six Owner Discontinuity rows in FieldMappings, after the 4 x 64 flow-map / field rows:
// +0 (Happened, Kind, Distance, 0), +1 (Offset, 0), +2..+5 the Delta Matrix rows. FieldMappings holds 262 rows.
uint LiberaGpuDiscontinuityRow()
{
    return 256u;
}

uint LiberaGpuCustomCount()
{
    return LIBERA_LOAD(Instructions, 3u).y;
}

uint LiberaGpuWidth(uint type)
{
    return type >= 4u ? type - 2u : 1u;
}

uint4 LiberaGpuAttribute(LiberaParticle p, uint slot, uint particle, uint type)
{
    if (slot < 12u) return LiberaGpuParticleAttribute(p, slot);
    uint4 result = uint4(0u, 0u, 0u, 0u);
    uint base = particle * LiberaGpuCustomCount() + slot - 12u;
    for (uint c = 0u; c < LiberaGpuWidth(type); ++c) result[c] = LIBERA_LOAD(CustomData, base + c);
    if (type == 3u) result.x = result.x != 0u ? 1u : 0u;
    return result;
}

void LiberaGpuStoreAttribute(inout LiberaParticle p, uint slot, uint4 bits, uint particle, uint type)
{
    if (slot >= 12u)
    {
        uint base = particle * LiberaGpuCustomCount() + slot - 12u;
        for (uint c = 0u; c < LiberaGpuWidth(type); ++c)
            LIBERA_STORE(CustomData, base + c, type == 3u ? (bits[c] != 0u ? 1u : 0u) : bits[c]);
        return;
    }
    float4 v = asfloat(bits);
    if (slot == 0u) p.positionAge.xyz = v.xyz;
    else if (slot == 1u) p.velocityLifetime.xyz = v.xyz;
    else if (slot == 2u) p.color = v;
    else if (slot == 3u) p.sizeRotation.xy = v.xy;
    else if (slot == 4u) p.sizeRotation.z = v.x;
    else if (slot == 5u) p.positionAge.w = v.x;
    else if (slot == 6u) p.velocityLifetime.w = v.x;
    else if (slot == 7u) p.seedAlive.y = bits.x != 0u ? 1u : 0u;
    else if (slot == 9u) p.sizeRotation.w = v.x;
    else if (slot == 10u) p.seedAlive.z = bits.x;
    else if (slot == 11u) p.seedAlive.w = bits.x;
    else p.seedAlive.x = bits.x;
}

float4 LiberaGpuSampleFlowMap(uint textureIndex, float2 uv)
{
    switch (textureIndex)
    {
        case 0u: return LIBERA_SAMPLE_LEVEL(FlowMap0, uv, 0.0);
        case 1u: return LIBERA_SAMPLE_LEVEL(FlowMap1, uv, 0.0);
        case 2u: return LIBERA_SAMPLE_LEVEL(FlowMap2, uv, 0.0);
        case 3u: return LIBERA_SAMPLE_LEVEL(FlowMap3, uv, 0.0);
        case 4u: return LIBERA_SAMPLE_LEVEL(FlowMap4, uv, 0.0);
        case 5u: return LIBERA_SAMPLE_LEVEL(FlowMap5, uv, 0.0);
        case 6u: return LIBERA_SAMPLE_LEVEL(FlowMap6, uv, 0.0);
        case 7u: return LIBERA_SAMPLE_LEVEL(FlowMap7, uv, 0.0);
        case 8u: return LIBERA_SAMPLE_LEVEL(FlowMap8, uv, 0.0);
        case 9u: return LIBERA_SAMPLE_LEVEL(FlowMap9, uv, 0.0);
        case 10u: return LIBERA_SAMPLE_LEVEL(FlowMap10, uv, 0.0);
        case 11u: return LIBERA_SAMPLE_LEVEL(FlowMap11, uv, 0.0);
        case 12u: return LIBERA_SAMPLE_LEVEL(FlowMap12, uv, 0.0);
        case 13u: return LIBERA_SAMPLE_LEVEL(FlowMap13, uv, 0.0);
        case 14u: return LIBERA_SAMPLE_LEVEL(FlowMap14, uv, 0.0);
        case 15u: return LIBERA_SAMPLE_LEVEL(FlowMap15, uv, 0.0);
        case 16u: return LIBERA_SAMPLE_LEVEL(FlowMap16, uv, 0.0);
        case 17u: return LIBERA_SAMPLE_LEVEL(FlowMap17, uv, 0.0);
        case 18u: return LIBERA_SAMPLE_LEVEL(FlowMap18, uv, 0.0);
        case 19u: return LIBERA_SAMPLE_LEVEL(FlowMap19, uv, 0.0);
        case 20u: return LIBERA_SAMPLE_LEVEL(FlowMap20, uv, 0.0);
        case 21u: return LIBERA_SAMPLE_LEVEL(FlowMap21, uv, 0.0);
        case 22u: return LIBERA_SAMPLE_LEVEL(FlowMap22, uv, 0.0);
        case 23u: return LIBERA_SAMPLE_LEVEL(FlowMap23, uv, 0.0);
        case 24u: return LIBERA_SAMPLE_LEVEL(FlowMap24, uv, 0.0);
        case 25u: return LIBERA_SAMPLE_LEVEL(FlowMap25, uv, 0.0);
        case 26u: return LIBERA_SAMPLE_LEVEL(FlowMap26, uv, 0.0);
        case 27u: return LIBERA_SAMPLE_LEVEL(FlowMap27, uv, 0.0);
        case 28u: return LIBERA_SAMPLE_LEVEL(FlowMap28, uv, 0.0);
        case 29u: return LIBERA_SAMPLE_LEVEL(FlowMap29, uv, 0.0);
        case 30u: return LIBERA_SAMPLE_LEVEL(FlowMap30, uv, 0.0);
        case 31u: return LIBERA_SAMPLE_LEVEL(FlowMap31, uv, 0.0);
        case 32u: return LIBERA_SAMPLE_LEVEL(FlowMap32, uv, 0.0);
        case 33u: return LIBERA_SAMPLE_LEVEL(FlowMap33, uv, 0.0);
        case 34u: return LIBERA_SAMPLE_LEVEL(FlowMap34, uv, 0.0);
        case 35u: return LIBERA_SAMPLE_LEVEL(FlowMap35, uv, 0.0);
        case 36u: return LIBERA_SAMPLE_LEVEL(FlowMap36, uv, 0.0);
        case 37u: return LIBERA_SAMPLE_LEVEL(FlowMap37, uv, 0.0);
        case 38u: return LIBERA_SAMPLE_LEVEL(FlowMap38, uv, 0.0);
        case 39u: return LIBERA_SAMPLE_LEVEL(FlowMap39, uv, 0.0);
        case 40u: return LIBERA_SAMPLE_LEVEL(FlowMap40, uv, 0.0);
        case 41u: return LIBERA_SAMPLE_LEVEL(FlowMap41, uv, 0.0);
        case 42u: return LIBERA_SAMPLE_LEVEL(FlowMap42, uv, 0.0);
        case 43u: return LIBERA_SAMPLE_LEVEL(FlowMap43, uv, 0.0);
        case 44u: return LIBERA_SAMPLE_LEVEL(FlowMap44, uv, 0.0);
        case 45u: return LIBERA_SAMPLE_LEVEL(FlowMap45, uv, 0.0);
        case 46u: return LIBERA_SAMPLE_LEVEL(FlowMap46, uv, 0.0);
        case 47u: return LIBERA_SAMPLE_LEVEL(FlowMap47, uv, 0.0);
        case 48u: return LIBERA_SAMPLE_LEVEL(FlowMap48, uv, 0.0);
        case 49u: return LIBERA_SAMPLE_LEVEL(FlowMap49, uv, 0.0);
        case 50u: return LIBERA_SAMPLE_LEVEL(FlowMap50, uv, 0.0);
        case 51u: return LIBERA_SAMPLE_LEVEL(FlowMap51, uv, 0.0);
        case 52u: return LIBERA_SAMPLE_LEVEL(FlowMap52, uv, 0.0);
        case 53u: return LIBERA_SAMPLE_LEVEL(FlowMap53, uv, 0.0);
        case 54u: return LIBERA_SAMPLE_LEVEL(FlowMap54, uv, 0.0);
        case 55u: return LIBERA_SAMPLE_LEVEL(FlowMap55, uv, 0.0);
        case 56u: return LIBERA_SAMPLE_LEVEL(FlowMap56, uv, 0.0);
        case 57u: return LIBERA_SAMPLE_LEVEL(FlowMap57, uv, 0.0);
        case 58u: return LIBERA_SAMPLE_LEVEL(FlowMap58, uv, 0.0);
        case 59u: return LIBERA_SAMPLE_LEVEL(FlowMap59, uv, 0.0);
        case 60u: return LIBERA_SAMPLE_LEVEL(FlowMap60, uv, 0.0);
        case 61u: return LIBERA_SAMPLE_LEVEL(FlowMap61, uv, 0.0);
        case 62u: return LIBERA_SAMPLE_LEVEL(FlowMap62, uv, 0.0);
        case 63u: return LIBERA_SAMPLE_LEVEL(FlowMap63, uv, 0.0);
        default: return float4(0.0, 0.0, 0.0, 0.0);
    }
}

float4 LiberaGpuLoadVolumeField(uint3 cell, uint3 size, uint cells, uint channel)
{
    uint index = cell.x + size.x * (cell.y + size.y * cell.z);
    if (channel == 3u) return float4(LIBERA_LOAD(VolumeFields, cells + index).x, 0.0, 0.0, 0.0);
    float4 value = LIBERA_LOAD(VolumeFields, index);
    return channel == 2u ? float4(value.w, 0.0, 0.0, 0.0) : float4(value.xyz, 0.0);
}

// mapping = (W, H, D, cells); uvw in [0, 1] across the domain. Cell-centred trilinear or nearest.
float4 LiberaGpuSampleVolumeField(float4 mapping, float3 uvw, uint channel, bool nearest)
{
    uint3 size = uint3(max(mapping.xyz, float3(1.0, 1.0, 1.0)));
    uint cells = uint(mapping.w);
    float3 extent = float3(size);
    if (nearest) return LiberaGpuLoadVolumeField(uint3(min(floor(uvw * extent), extent - 1.0)), size, cells, channel);
    float3 g = clamp(uvw * extent - 0.5, float3(0.0, 0.0, 0.0), extent - 1.0);
    uint3 c0 = uint3(floor(g));
    uint3 c1 = min(c0 + 1u, size - 1u);
    float3 f = g - float3(c0);
    float4 x00 = lerp(LiberaGpuLoadVolumeField(uint3(c0.x, c0.y, c0.z), size, cells, channel), LiberaGpuLoadVolumeField(uint3(c1.x, c0.y, c0.z), size, cells, channel), f.x);
    float4 x10 = lerp(LiberaGpuLoadVolumeField(uint3(c0.x, c1.y, c0.z), size, cells, channel), LiberaGpuLoadVolumeField(uint3(c1.x, c1.y, c0.z), size, cells, channel), f.x);
    float4 x01 = lerp(LiberaGpuLoadVolumeField(uint3(c0.x, c0.y, c1.z), size, cells, channel), LiberaGpuLoadVolumeField(uint3(c1.x, c0.y, c1.z), size, cells, channel), f.x);
    float4 x11 = lerp(LiberaGpuLoadVolumeField(uint3(c0.x, c1.y, c1.z), size, cells, channel), LiberaGpuLoadVolumeField(uint3(c1.x, c1.y, c1.z), size, cells, channel), f.x);
    return lerp(lerp(x00, x10, f.y), lerp(x01, x11, f.y), f.z);
}

// Field2D (#82): integer.x = channel | outOfBounds << 4 | nearest << 8 | volume << 9; immediate = default value.
uint4 LiberaGpuField(uint op, uint type, uint aux, uint4 immediate, uint4 integer, float3 effectPosition)
{
    float4 position = float4(effectPosition, 1.0);
    uint row = aux * 4u;
    float2 raw = float2(dot(LIBERA_LOAD(FieldMappings, row), position), dot(LIBERA_LOAD(FieldMappings, row + 1u), position));
    uint channel = integer.x & 15u;
    uint policy = (integer.x >> 4u) & 15u;
    bool nearest = (integer.x & 0x100u) != 0u;
    bool volume = (integer.x & 0x200u) != 0u;
    // A Fluid 3D volume: rows 0-2 map effect space to the normalized domain, row 3 = (W, H, D, cells).
    float3 rawVolume = float3(raw, dot(LIBERA_LOAD(FieldMappings, row + 2u), position));
    bool inside = raw.x >= 0.0 && raw.y >= 0.0 && raw.x <= 1.0 && raw.y <= 1.0 &&
        (!volume || (rawVolume.z >= 0.0 && rawVolume.z <= 1.0));
    if (op == 53u) return uint4(inside ? 1u : 0u, 0u, 0u, 0u);
    if (!inside && policy == 1u) return uint4(0u, 0u, 0u, 0u);
    if (!inside && policy == 2u) return immediate;
    if (volume) return asuint(LiberaGpuSampleVolumeField(LIBERA_LOAD(FieldMappings, row + 3u), saturate(rawVolume), channel, nearest));
    float2 uv = saturate(raw);
    if (nearest)
    {
        float2 size = max(float2(LIBERA_LOAD(FieldMappings, row + 2u).w, LIBERA_LOAD(FieldMappings, row + 3u).w), float2(1.0, 1.0));
        uv = (min(floor(uv * size), size - 1.0) + 0.5) / size;
    }
    float4 sampled = LiberaGpuSampleFlowMap(aux, uv);
    if (channel == 2u) return asuint(float4(sampled.b, 0.0, 0.0, 0.0));
    if (channel == 3u) return asuint(float4(sampled.a, 0.0, 0.0, 0.0));
    if (type == 5u) return asuint(float4(LIBERA_LOAD(FieldMappings, row + 2u).xyz * sampled.r + LIBERA_LOAD(FieldMappings, row + 3u).xyz * sampled.g, 0.0));
    return asuint(float4(sampled.rg, 0.0, 0.0));
}

// Flow map (op 41): a two-lane uv input (type 4), or a three-lane position projected on two axes
// (dIndex bits: axis u, axis v << 2) through bounds = (min u, min v, size u, size v).
uint4 LiberaGpuFlowMap(uint type, uint aux, uint dIndex, uint4 immediate, float4 a)
{
    if (type == 4u)
    {
        float2 flow = LiberaGpuSampleFlowMap(aux, saturate(a.xy)).rg * 2.0 - 1.0;
        return asuint(float4(flow, 0.0, 0.0));
    }
    uint axisU = dIndex & 3u;
    uint axisV = (dIndex >> 2u) & 3u;
    float4 bounds = asfloat(immediate);
    float2 uv = saturate((float2(a[axisU], a[axisV]) - bounds.xy) / bounds.zw);
    float2 flow = LiberaGpuSampleFlowMap(aux, uv).rg * 2.0 - 1.0;
    // SM5 cannot dynamically write a temporary's lanes in the instruction loop.
    float3 flowVector = float3(
        axisV == 0u ? flow.y : (axisU == 0u ? flow.x : 0.0),
        axisV == 1u ? flow.y : (axisU == 1u ? flow.x : 0.0),
        axisV == 2u ? flow.y : (axisU == 2u ? flow.x : 0.0));
    return asuint(float4(flowVector, 0.0));
}

// Scene Depth (W7c, op 55/56). The slot's texture is the engine's linear view depth; its mapping
// rows 0-2 take effect space to view space (x right, y up, z forward, effect units) and row 3 is
// (P00, P11, depth scale, 1 / width): depth * scale is in effect units, scale 0 = no depth.
struct LiberaSceneHit
{
    float3 surface;
    float3 normal;
    float distance;
    bool valid;
};

float3 LiberaGpuSceneToEffect(uint row, float3 view, bool direction)
{
    float4 r0 = LIBERA_LOAD(FieldMappings, row);
    float4 r1 = LIBERA_LOAD(FieldMappings, row + 1u);
    float4 r2 = LIBERA_LOAD(FieldMappings, row + 2u);
    float3 local = direction ? view : view - float3(r0.w, r1.w, r2.w);
    // The rows are a rotation with a uniform scale: the inverse is the transpose over the squared scale.
    return (r0.xyz * local.x + r1.xyz * local.y + r2.xyz * local.z) / max(dot(r0.xyz, r0.xyz), 1e-20);
}

// The view-space point the depth texture shows at uv (texel-snapped, no filtering across silhouettes).
float3 LiberaGpuScenePoint(uint aux, float4 projection, float2 texel, float2 uv)
{
    float2 size = 1.0 / texel;
    float2 snapped = (min(floor(saturate(uv) * size), size - 1.0) + 0.5) * texel;
    float depth = LiberaGpuSampleFlowMap(aux, snapped).r * projection.z;
    float2 ndc = float2(snapped.x * 2.0 - 1.0, 1.0 - snapped.y * 2.0);
    return float3(ndc.x * depth / projection.x, ndc.y * depth / projection.y, depth);
}

LiberaSceneHit LiberaGpuSceneDepth(uint aux, float3 effectPosition)
{
    LiberaSceneHit hit;
    hit.surface = effectPosition;
    hit.normal = float3(0.0, 0.0, 0.0);
    hit.distance = 1e6;
    hit.valid = false;
    uint row = aux * 4u;
    float4 position = float4(effectPosition, 1.0);
    float3 view = float3(dot(LIBERA_LOAD(FieldMappings, row), position), dot(LIBERA_LOAD(FieldMappings, row + 1u), position),
        dot(LIBERA_LOAD(FieldMappings, row + 2u), position));
    float4 projection = LIBERA_LOAD(FieldMappings, row + 3u);
    if (!(projection.z > 0.0) || !(projection.x > 0.0) || !(projection.y > 0.0) || !(projection.w > 0.0) || !(view.z > 1e-4)) return hit;
    float2 ndc = float2(view.x * projection.x / view.z, view.y * projection.y / view.z);
    if (abs(ndc.x) > 1.0 || abs(ndc.y) > 1.0) return hit;
    float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    float2 texel = float2(projection.w, projection.w * projection.y / projection.x);
    float3 center = LiberaGpuScenePoint(aux, projection, texel, uv);
    if (!(center.z > 1e-4)) return hit;
    // Normal from the neighbours on the side with the smaller depth step (keeps silhouettes sharp).
    float3 left = LiberaGpuScenePoint(aux, projection, texel, uv - float2(texel.x, 0.0));
    float3 right = LiberaGpuScenePoint(aux, projection, texel, uv + float2(texel.x, 0.0));
    float3 up = LiberaGpuScenePoint(aux, projection, texel, uv - float2(0.0, texel.y));
    float3 down = LiberaGpuScenePoint(aux, projection, texel, uv + float2(0.0, texel.y));
    float3 du = abs(right.z - center.z) < abs(center.z - left.z) ? right - center : center - left;
    float3 dv = abs(down.z - center.z) < abs(center.z - up.z) ? down - center : center - up;
    float3 normal = cross(du, dv);
    float lengthSquared = dot(normal, normal);
    normal = lengthSquared > 1e-20 ? normal * rsqrt(lengthSquared) : float3(0.0, 0.0, -1.0);
    if (dot(normal, center) > 0.0) normal = -normal;
    // The surface point on the particle's view ray; the distance is along the view direction.
    float3 surface = view * (center.z / view.z);
    hit.surface = LiberaGpuSceneToEffect(row, surface, false);
    float3 effectNormal = LiberaGpuSceneToEffect(row, normal, true);
    hit.normal = effectNormal * rsqrt(max(dot(effectNormal, effectNormal), 1e-20));
    hit.distance = (center.z - view.z) / sqrt(max(dot(LIBERA_LOAD(FieldMappings, row).xyz, LIBERA_LOAD(FieldMappings, row).xyz), 1e-20));
    hit.valid = true;
    return hit;
}

// Op 55: integer.x = 1 inside, 2 distance, 4 normal, 7 surface point; immediate.x = thickness.
uint4 LiberaGpuSceneDepthRead(uint aux, uint selector, float thickness, float3 effectPosition)
{
    LiberaSceneHit hit = LiberaGpuSceneDepth(aux, effectPosition);
    if (selector == 1u) return asuint(float4(hit.valid && hit.distance < 0.0 && hit.distance > -thickness ? 1.0 : 0.0, 0.0, 0.0, 0.0));
    if (selector == 2u) return asuint(float4(hit.distance, 0.0, 0.0, 0.0));
    if (selector == 4u) return asuint(float4(hit.normal, 0.0));
    return asuint(float4(hit.surface, 0.0));
}

// Op 56: a = position, b = velocity, c = (radius, bounce, friction); integer.x = 0 position, 1 velocity, 2 hit.
uint4 LiberaGpuSceneCollide(uint aux, uint selector, float thickness, float3 position, float3 velocity, float3 settings)
{
    LiberaSceneHit hit = LiberaGpuSceneDepth(aux, position);
    float radius = max(settings.x, 0.0);
    bool touching = hit.valid && hit.distance < radius && hit.distance > -thickness;
    if (selector == 2u) return asuint(float4(touching ? 1.0 : 0.0, 0.0, 0.0, 0.0));
    if (selector == 0u) return asuint(float4(touching ? hit.surface + hit.normal * radius : position, 0.0));
    float normalSpeed = dot(velocity, hit.normal);
    float3 tangent = velocity - hit.normal * normalSpeed;
    float3 bounced = tangent * (1.0 - saturate(settings.z)) - hit.normal * (normalSpeed * max(settings.y, 0.0));
    return asuint(float4(touching && normalSpeed < 0.0 ? bounced : velocity, 0.0));
}

// The recorded-frame trace (Trace: per slot passes, births; [2 * capacity] failure flags).
bool LiberaGpuTraceAdmission(uint capacity)
{
    return capacity != 0u && LIBERA_CONST(TraceCount) == capacity + 1u;
}
void LiberaGpuTraceFail(uint capacity)
{
    LIBERA_ATOMIC_OR(Trace, capacity * 2u, 1u);
}
void LiberaGpuTraceBirth(uint i, uint capacity)
{
    if (LIBERA_ATOMIC_ADD(Trace, i * 2u + 1u, 1u) != 0u) LiberaGpuTraceFail(capacity);
}
void LiberaGpuTraceComplete(uint i, uint capacity)
{
    // Not a queue fence. A later consumer still needs an API/UAV barrier.
    DeviceMemoryBarrier();
    uint tracePass = LIBERA_CONST(TracePass);
    uint previous = LIBERA_ATOMIC_COMPARE_EXCHANGE(Trace, i * 2u, tracePass - 1u, tracePass);
    if (tracePass == 0u || previous != tracePass - 1u) LiberaGpuTraceFail(capacity);
}

void LiberaGpuRunParticle(uint i, bool tracing)
{
    uint capacity = LIBERA_CONST(Capacity);
    if (i >= capacity) return;
    LiberaParticle p = LIBERA_LOAD(Particles, i);
    float deltaTime = LIBERA_CONST(DeltaTime);
    // Packet stage (header word 5): 0 Spawn, 1 Update.
    if (LIBERA_LOAD(Instructions, 1u).y == 0u)
    {
        // The spawn range [SpawnStart, SpawnStart + SpawnCount) wraps around the ring.
        if ((i + capacity - LIBERA_CONST(SpawnStart)) % capacity >= LIBERA_CONST(SpawnCount) || p.seedAlive.y != 0u) return;
        if (tracing) LiberaGpuTraceBirth(i, capacity);
        p.positionAge = float4(LIBERA_CONST(EmitterPosition).xyz, 0.0);
        p.velocityLifetime = float4(0.0, 0.0, 0.0, 1.0);
        p.color = float4(1.0, 1.0, 1.0, 1.0);
        p.sizeRotation = float4(1.0, 1.0, 0.0, 0.0);
        p.seedAlive = uint4(LiberaGpuHash(i ^ LIBERA_CONST(EmitterSeed) ^ LiberaGpuHash(LIBERA_CONST(FrameIndex))), 1u, 0u, 0u);
        uint customCount = LiberaGpuCustomCount();
        for (uint c = 0u; c < customCount; ++c) LIBERA_STORE(CustomData, i * customCount + c, 0u);
    }
    else
    {
        if (p.seedAlive.y == 0u) return;
        if (!LiberaGpuFiniteParticle(p) || !(p.velocityLifetime.w > 0.0))
        {
            p.seedAlive.y = 0u;
            LIBERA_STORE(Particles, i, p);
            return;
        }
        // Header word 12: Update ages particles by DeltaTime before the packet runs.
        if (LIBERA_LOAD(Instructions, 3u).x != 0u)
            p.positionAge.w += LiberaGpuIsFinite(deltaTime) ? max(deltaTime, 0.0) : 0.0;
    }
    uint registerBase = i * LiberaGpuRegisterCount();
    LIBERA_LOOP for (uint n = 0u; n < LiberaGpuInstructionCount(); ++n)
    {
        uint4 first = LIBERA_LOAD(Instructions, 4u + n * 4u);
        uint4 second = LIBERA_LOAD(Instructions, 5u + n * 4u);
        uint4 immediate = LIBERA_LOAD(Instructions, 6u + n * 4u);
        uint4 integer = LIBERA_LOAD(Instructions, 7u + n * 4u);
        uint op = first.x;
        uint type = second.y;
        uint aux = second.z;
        uint dIndex = second.w;
        uint4 a = LiberaGpuLoadRegister(i, first.z);
        uint4 b = LiberaGpuLoadRegister(i, first.w);
        uint4 c = LiberaGpuLoadRegister(i, second.x);
        uint4 d = op == 41u || (op >= 52u && op <= 59u) ? uint4(0u, 0u, 0u, 0u) : LiberaGpuLoadRegister(i, dIndex);
        uint4 result = uint4(0u, 0u, 0u, 0u);
        if (LiberaGpuPureOperation(op, first, second, immediate, integer, a, b, c, d, result)) { }
        else if (op == 1u) result = LiberaGpuAttribute(p, aux, i, type);
        else if (op == 2u)
        {
            if (aux == 0u) result = asuint(float4(deltaTime, 0.0, 0.0, 0.0));
            else if (aux == 1u) result = asuint(float4(LIBERA_CONST(Time), 0.0, 0.0, 0.0));
            else if (aux == 2u) result = asuint(float4(LIBERA_CONST(EmitterPosition).xyz, 0.0));
            else if (aux == 12u) result = asuint(float4(float(i), 0.0, 0.0, 0.0));
            // #109: QualityTier is tier + 1; 0 (not provided) reads as High.
            else if (aux == 22u) result = asuint(float4(LIBERA_CONST(QualityTier) == 0u ? 2.0 : float(min(LIBERA_CONST(QualityTier) - 1u, 4u)), 0.0, 0.0, 0.0));
            // Constant indices: Unreal (D3D12/DXC) read the root constant array wrongly through a dynamic index,
            // which spawned some particles at garbage positions once an Emitter Matrix was connected.
            else if (aux >= 3u && aux <= 6u) result = asuint(aux == 3u ? LIBERA_CONST(EmitterRows)[0] :
                aux == 4u ? LIBERA_CONST(EmitterRows)[1] : aux == 5u ? LIBERA_CONST(EmitterRows)[2] : LIBERA_CONST(EmitterRows)[3]);
            // #128 Owner Discontinuity (FieldMappings rows LiberaGpuDiscontinuityRow() + 0..5): 24 Happened, 25 Kind,
            // 26 Distance (row 0 lanes), 27 Offset (row 1), 28-31 the Delta Matrix rows (rows 2-5).
            else if (aux >= 24u && aux <= 26u)
            {
                float4 row = LIBERA_LOAD(FieldMappings, LiberaGpuDiscontinuityRow());
                result = asuint(float4(aux == 24u ? row.x : aux == 25u ? row.y : row.z, 0.0, 0.0, 0.0));
            }
            else if (aux >= 27u && aux <= 31u) result = asuint(LIBERA_LOAD(FieldMappings, LiberaGpuDiscontinuityRow() + aux - 26u));
        }
        else if (op == 18u) LiberaGpuStoreAttribute(p, aux, a, i, type);
        else if (op == 41u) result = LiberaGpuFlowMap(type, aux, dIndex, immediate, asfloat(a));
        else if (op == 52u || op == 53u) result = LiberaGpuField(op, type, aux, immediate, integer, asfloat(a).xyz);
        // World Field (#82 W6-1): aux = Field index, integer.x = output selector; positions in effect space.
        else if (op == 54u) result = asuint(LiberaWorldFieldRead(aux, integer.x, asfloat(a).xyz));
        else if (op == 55u) result = LiberaGpuSceneDepthRead(aux, integer.x, asfloat(immediate).x, asfloat(a).xyz);
        else if (op == 56u) result = LiberaGpuSceneCollide(aux, integer.x, asfloat(immediate).x, asfloat(a).xyz, asfloat(b).xyz, asfloat(c).xyz);
        // Point Sets: aux = set, integer.x = domain or attribute, immediate.x = random stream.
        // Curve picks (#105): integer.x 2 at u, 3 Sweep (immediate.x = duration), 4 Uniform over this step's spawns.
        else if (op == 57u && integer.x >= 2u)
            result = asuint(LiberaPointSetCurvePick(aux, integer.x, asfloat(a).x, asfloat(immediate).x, LIBERA_CONST(Time),
                (i + capacity - LIBERA_CONST(SpawnStart)) % capacity, LIBERA_CONST(SpawnCount)));
        else if (op == 57u) result = asuint(LiberaPointSetSample(aux, integer.x, asfloat(a).x, p.seedAlive.x, asfloat(immediate).x));
        else if (op == 58u) result = asuint(LiberaPointSetRead(asfloat(a), integer.x));
        else if (op == 59u) result = asuint(float4(LiberaPointSetCount(aux, integer.x), 0.0, 0.0, 0.0));
        if (op != 18u)
        {
            LIBERA_STORE(Registers, registerBase + first.y, result);
            DeviceMemoryBarrier();
        }
    }
    p.positionAge.w = max(p.positionAge.w, 0.0);
    if (!LiberaGpuFiniteParticle(p) || !(p.velocityLifetime.w > 0.0) || p.positionAge.w >= p.velocityLifetime.w)
        p.seedAlive.y = 0u;
    p.seedAlive.y = p.seedAlive.y != 0u ? 1u : 0u;
    LIBERA_STORE(Particles, i, p);
}

LIBERA_KERNELS

void SimulateMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    bool tracing = LIBERA_CONST(TraceCount) != 0u;
    if (tracing && (id.x >= capacity || !LiberaGpuTraceAdmission(capacity))) return;
    LiberaGpuRunParticle(id.x, tracing);
    if (tracing) LiberaGpuTraceComplete(id.x, capacity);
}
