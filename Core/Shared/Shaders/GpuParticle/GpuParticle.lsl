// The GPU particle simulation interpreter. Shared operations come from GpuInterpreterCore.lsl;
// this kernel adds particle attributes (with custom attributes), emitter globals,
// World Fields (op 54; fluids and Flow Maps too) and Scene Depth (op 55/56).
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

// #128: the first of the six Owner Discontinuity rows in FieldMappings, after the 4 x 4 texture-slot rows:
// +0 (Happened, Kind, Distance, 0), +1 (Offset, 0), +2..+5 the Delta Matrix rows.
uint LiberaGpuDiscontinuityRow()
{
    return 16u;
}

// #182: the five Emitter Delta rows after the discontinuity rows: +0..+3 the Emitter Delta Matrix rows,
// +4 (Delta Position, 0). The host computes them from the Emitter Matrix each sim. Update reads them.
uint LiberaGpuEmitterDeltaRow()
{
    return 22u;
}

// #437 (docs/design/spread-births.md): the eight rows of births spread along the way of the Emitter Matrix, all zero when
// they are not: +0 (births to spread, fraction at the start, 1 / amount, angle), +1..+3 the matrix at the start, +4..+6 at
// the end turned back by the angle, +7 (axis, 1 for an emitter that stands still, #624). Core birth_spread::pack makes them. FieldMappings holds 40 rows.
uint LiberaGpuBirthRow()
{
    return 27u;
}

// #632: the same five rows for Spawn. They differ from those of Update when not all of the emitter's way was gone in the time of this step:
// the effect rested, or a long frame dropped time.
uint LiberaGpuSpawnDeltaRow()
{
    return 35u;
}

uint4 LiberaGpuAttribute(LiberaParticle p, uint slot, uint particle, uint type)
{
    if (slot < LIBERA_PARTICLE_NAMED_SLOT) return LiberaParticleAttribute(p, slot);
    uint word = slot - LIBERA_PARTICLE_NAMED_SLOT;
    return LiberaParticleNamedGet(LIBERA_LOAD_ROW(Particles, particle, word / 4u), word % 4u, type);
}

void LiberaGpuStoreAttribute(inout LiberaParticle p, uint slot, uint4 bits, uint particle, uint type)
{
    if (type == 0u || type >= 4u) bits = LiberaGpuLeaving(bits); // #581
    if (slot >= LIBERA_PARTICLE_NAMED_SLOT)
    {
        // The other lanes of the row are other attributes of this particle, which no other thread writes.
        uint word = slot - LIBERA_PARTICLE_NAMED_SLOT;
        LIBERA_STORE_ROW(Particles, particle, word / 4u, LiberaParticleNamedSet(LIBERA_LOAD_ROW(Particles, particle, word / 4u), word % 4u, type, bits));
        return;
    }
    LiberaParticleSetAttribute(p, slot, bits);
}

// The 4 texture slots of a GPU Particle program (limit gpu-texture-slots, kGpuMaxFlowResources); Scene Depth is the one that is read.
float4 LiberaGpuSampleFlowMap(uint textureIndex, float2 uv)
{
    switch (textureIndex)
    {
        case 0u: return LIBERA_SAMPLE_LEVEL(FlowMap0, uv, 0.0);
        case 1u: return LIBERA_SAMPLE_LEVEL(FlowMap1, uv, 0.0);
        case 2u: return LIBERA_SAMPLE_LEVEL(FlowMap2, uv, 0.0);
        case 3u: return LIBERA_SAMPLE_LEVEL(FlowMap3, uv, 0.0);
        default: return float4(0.0, 0.0, 0.0, 0.0);
    }
}

// Scene Depth (W7c, op 55/56). The slot's texture is the engine's linear view depth; its mapping
// rows 0-2 take effect space to view space (x right, y up, z forward, effect units) and row 3 is
// (P00, P11, depth scale, 1 / width): depth * scale is in effect units, scale 0 = no depth. Negative P00 and P11 mark a view
// without perspective (#627).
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

// How far the view reaches to the side at this depth, for one unit of the picture: a view without perspective is as wide everywhere. It
// goes into the products below, not beside them: a choice between two results would give a view with perspective other bits.
float LiberaGpuSceneSpread(float4 projection, float depth)
{
    return projection.x < 0.0 ? 1.0 : depth;
}

// The view-space point the depth texture shows at uv (texel-snapped, no filtering across silhouettes).
float3 LiberaGpuScenePoint(uint aux, float4 projection, float2 texel, float2 uv)
{
    float2 size = 1.0 / texel;
    float2 snapped = (min(floor(saturate(uv) * size), size - 1.0) + 0.5) * texel;
    float depth = LiberaGpuSampleFlowMap(aux, snapped).r * projection.z;
    float2 ndc = float2(snapped.x * 2.0 - 1.0, 1.0 - snapped.y * 2.0);
    float spread = LiberaGpuSceneSpread(projection, depth);
    return float3(ndc.x * spread / abs(projection.x), ndc.y * spread / abs(projection.y), depth);
}

LiberaSceneHit LiberaGpuSceneDepth(uint mapBase, uint aux, float3 effectPosition, bool skip)
{
    LiberaSceneHit hit;
    hit.surface = effectPosition;
    hit.normal = float3(0.0, 0.0, 0.0);
    hit.distance = 1e6;
    hit.valid = false;
    if (skip) return hit; // #521: the reader does not want it
    uint row = mapBase + aux * 4u;
    float4 position = float4(effectPosition, 1.0);
    float3 view = float3(dot(LIBERA_LOAD(FieldMappings, row), position), dot(LIBERA_LOAD(FieldMappings, row + 1u), position),
        dot(LIBERA_LOAD(FieldMappings, row + 2u), position));
    float4 projection = LIBERA_LOAD(FieldMappings, row + 3u);
    if (!(projection.z > 0.0) || !(projection.x * projection.y > 0.0) || !(projection.w > 0.0) || !(view.z > 1e-4)) return hit;
    float spread = LiberaGpuSceneSpread(projection, view.z);
    float2 ndc = float2(view.x * abs(projection.x) / spread, view.y * abs(projection.y) / spread);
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
    // Toward the viewer: against the ray from the eye, or against the view where there is no perspective.
    if (dot(normal, projection.x < 0.0 ? float3(0.0, 0.0, 1.0) : center) > 0.0) normal = -normal;
    // The surface point on the particle's view ray; the distance is along the view direction.
    float side = LiberaGpuSceneSpread(projection, center.z) / spread;
    float3 surface = view * float3(side, side, center.z / view.z);
    hit.surface = LiberaGpuSceneToEffect(row, surface, false);
    float3 effectNormal = LiberaGpuSceneToEffect(row, normal, true);
    hit.normal = effectNormal * rsqrt(max(dot(effectNormal, effectNormal), 1e-20));
    hit.distance = (center.z - view.z) / sqrt(max(dot(LIBERA_LOAD(FieldMappings, row).xyz, LIBERA_LOAD(FieldMappings, row).xyz), 1e-20));
    hit.valid = true;
    return hit;
}

// Op 55: integer.x = 1 inside, 2 distance, 4 normal, 7 surface point; immediate.x = thickness.
uint4 LiberaGpuSceneDepthRead(uint mapBase, uint aux, uint selector, float thickness, float3 effectPosition, bool skip)
{
    LiberaSceneHit hit = LiberaGpuSceneDepth(mapBase, aux, effectPosition, skip);
    if (selector == 1u) return asuint(float4(hit.valid && hit.distance < 0.0 && hit.distance > -thickness ? 1.0 : 0.0, 0.0, 0.0, 0.0));
    if (selector == 2u) return asuint(float4(hit.distance, 0.0, 0.0, 0.0));
    if (selector == 4u) return asuint(float4(hit.normal, 0.0));
    return asuint(float4(hit.surface, 0.0));
}

// Op 56: a = position, b = velocity, c = (radius, bounce, friction); integer.x = 0 position, 1 velocity, 2 hit.
// stepTime: the seconds that the particle has moved before this look (0 in Spawn).
uint4 LiberaGpuSceneCollide(uint mapBase, uint aux, uint selector, float thickness, float3 position, float3 velocity, float3 settings, float stepTime)
{
    LiberaSceneHit hit = LiberaGpuSceneDepth(mapBase, aux, position, false);
    float radius = max(settings.x, 0.0);
    // #175: contact and push-out along the surface normal (the plane through the surface point), as the CPU
    // Collide Scene Depth: a resting particle keeps its place along the surface.
    float height = dot(position - hit.surface, hit.normal);
    float normalSpeed = dot(velocity, hit.normal);
    // #496: a particle that was in front of the surface one step ago has hit it, however far behind it is now.
    float reach = max(thickness, -normalSpeed * stepTime);
    bool touching = hit.valid && height < radius && height > -reach;
    if (selector == 2u) return asuint(float4(touching ? 1.0 : 0.0, 0.0, 0.0, 0.0));
    if (selector == 0u) return asuint(float4(touching ? position + hit.normal * (radius - height) : position, 0.0));
    float3 tangent = velocity - hit.normal * normalSpeed;
    float3 bounced = tangent * (1.0 - saturate(settings.z)) - hit.normal * (normalSpeed * max(settings.y, 0.0));
    return asuint(float4(touching && normalSpeed < 0.0 ? bounced : velocity, 0.0));
}

// #175 GPU Event Points: header word 14 = 1 when an Event Points set reads this system.
bool LiberaGpuRecordsEvents()
{
    return (LIBERA_LOAD(Instructions, 3u).z & 1u) != 0u;
}
// `names`: a bit for the name of an Emit Event, 1 for a death. A slot has one copy, which keeps the names of all its events of the frame (#347).
void LiberaGpuRecordEvent(uint index, LiberaParticle p, uint names)
{
    LIBERA_STORE(Events, index, LiberaEventCopy(p, names | LiberaEventGetNames(LIBERA_LOAD(Events, index))));
}

// #274 (docs/design/gpu-children.md): the values of one system's sim. One system reads them from the constants; the
// instances of one template run together (SpawnCount 0xfffffffe, SpawnStart = the number of slots) read them from
// their slot's 8 Instances rows: (SpawnStart, SpawnCount, SpawnTotal, EmitterSeed), (DeltaTime, Time, QualityTier, active),
// EmitterPosition, the 4 Emitter rows, (FieldMappings row base, first spawn thread (#309), 0, 0). Slot s owns particles
// [s * Capacity, (s + 1) * Capacity) and FieldMappings rows [40 s, 40 s + 40); register words are strided by the
// dispatch's thread count. #278: the slots of a dispatch are a range of one pool; a slot whose row says not active (another
// system's slot, or a system without a step in this round) is left as it is.
struct LiberaGpuStep
{
    uint spawnStart;
    uint spawnCount;
    uint spawnTotal;
    uint seed;
    float deltaTime;
    float time;
    uint qualityTier;
    uint mapBase;
    uint local;
    uint stride;
    bool inStep;
    float4 emitterPosition;
    float4 emitterRow0;
    float4 emitterRow1;
    float4 emitterRow2;
    float4 emitterRow3;
};

bool LiberaGpuBatched()
{
    return LIBERA_CONST(SpawnCount) == 0xfffffffeu;
}

// The step of thread `i` (its slot's values when the instances run together).
LiberaGpuStep LiberaGpuLoadStep(uint i)
{
    LiberaGpuStep sim;
    uint capacity = LIBERA_CONST(Capacity);
    if (LiberaGpuBatched())
    {
        uint slot = i / max(capacity, 1u);
        uint row = slot * 8u;
        uint4 counts = asuint(LIBERA_LOAD(Instances, row));
        float4 times = LIBERA_LOAD(Instances, row + 1u);
        sim.spawnStart = counts.x;
        sim.spawnCount = counts.y;
        sim.spawnTotal = counts.z;
        sim.seed = counts.w;
        sim.deltaTime = times.x;
        sim.time = times.y;
        sim.qualityTier = asuint(times.z);
        sim.inStep = times.w != 0.0;
        sim.emitterPosition = LIBERA_LOAD(Instances, row + 2u);
        sim.emitterRow0 = LIBERA_LOAD(Instances, row + 3u);
        sim.emitterRow1 = LIBERA_LOAD(Instances, row + 4u);
        sim.emitterRow2 = LIBERA_LOAD(Instances, row + 5u);
        sim.emitterRow3 = LIBERA_LOAD(Instances, row + 6u);
        sim.mapBase = asuint(LIBERA_LOAD(Instances, row + 7u).x);
        sim.local = i - slot * capacity;
        sim.stride = LIBERA_CONST(SpawnStart) * capacity;
        return sim;
    }
    sim.spawnStart = LIBERA_CONST(SpawnStart);
    sim.spawnCount = LIBERA_CONST(SpawnCount);
    sim.spawnTotal = LIBERA_CONST(SpawnTotal);
    sim.seed = LIBERA_CONST(EmitterSeed);
    sim.deltaTime = LIBERA_CONST(DeltaTime);
    sim.time = LIBERA_CONST(Time);
    sim.qualityTier = LIBERA_CONST(QualityTier);
    sim.inStep = true;
    // Constant indices: Unreal (D3D12/DXC) read the root constant array wrongly through a dynamic index,
    // which spawned some particles at garbage positions once an Emitter Matrix was connected.
    sim.emitterPosition = LIBERA_CONST(EmitterPosition);
    sim.emitterRow0 = LIBERA_CONST(EmitterRows)[0];
    sim.emitterRow1 = LIBERA_CONST(EmitterRows)[1];
    sim.emitterRow2 = LIBERA_CONST(EmitterRows)[2];
    sim.emitterRow3 = LIBERA_CONST(EmitterRows)[3];
    sim.mapBase = 0u;
    sim.local = i;
    sim.stride = capacity;
    return sim;
}

// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): SpawnCount 0xffffffff = the range PrepareSpawn decided.
bool LiberaGpuRangeFromState()
{
    return LIBERA_CONST(SpawnCount) == 0xffffffffu;
}
uint LiberaGpuRangeStart(LiberaGpuStep sim)
{
    return LiberaGpuRangeFromState() ? LIBERA_LOAD(SpawnState, 1u) : sim.spawnStart;
}
uint LiberaGpuRangeCount(LiberaGpuStep sim)
{
    return LiberaGpuRangeFromState() ? LIBERA_LOAD(SpawnState, 2u) : sim.spawnCount;
}

// #213 particle ids: particles born before this step. PrepareSpawn has already added this step's range to the
// births (word 3), so the GPU-decided range takes it back off.
uint LiberaGpuRangeBornBefore(LiberaGpuStep sim)
{
    return LiberaGpuRangeFromState() ? LIBERA_LOAD(SpawnState, 3u) - LIBERA_LOAD(SpawnState, 2u) : sim.spawnTotal;
}

// #437: where in the step this step's birth `birth` comes, 1 at its end, or -1 when it is not spread. With a range that the
// GPU decided, the host does not know which births are its own, so none is.
float LiberaGpuBirthPart(LiberaGpuStep sim, uint birth)
{
    float4 head = LIBERA_LOAD(FieldMappings, sim.mapBase + LiberaGpuBirthRow());
    if (LiberaGpuRangeFromState() || float(birth) >= head.x) return -1.0;
    return clamp((float(birth) + 1.0 - head.y) * head.z, 0.0, 1.0);
}
// Whether the emitter moved in this step. If not (#624), the births differ in their time only.
bool LiberaGpuBirthMoves(LiberaGpuStep sim)
{
    return LIBERA_LOAD(FieldMappings, sim.mapBase + LiberaGpuBirthRow() + 7u).w == 0.0;
}
// A column of the matrix turned about a unit axis.
float3 LiberaGpuBirthTurn(float3 v, float3 axis, float sine, float cosine)
{
    return v * cosine + cross(axis, v) * sine + axis * (dot(axis, v) * (1.0 - cosine));
}
// The Emitter Matrix at `part` of its way (Core birth_spread::Way::at). Not the Emitter Position: a Spawn writes its Position in
// the emitter's space, and the matrix is applied to it afterwards.
void LiberaGpuPlaceBirth(inout LiberaGpuStep sim, float part)
{
    uint row = sim.mapBase + LiberaGpuBirthRow();
    float4 r0 = lerp(LIBERA_LOAD(FieldMappings, row + 1u), LIBERA_LOAD(FieldMappings, row + 4u), part);
    float4 r1 = lerp(LIBERA_LOAD(FieldMappings, row + 2u), LIBERA_LOAD(FieldMappings, row + 5u), part);
    float4 r2 = lerp(LIBERA_LOAD(FieldMappings, row + 3u), LIBERA_LOAD(FieldMappings, row + 6u), part);
    float3 axis = LIBERA_LOAD(FieldMappings, row + 7u).xyz;
    float turn = LIBERA_LOAD(FieldMappings, row).w * part;
    float sine = LiberaMathSin(turn);
    float cosine = LiberaMathCos(turn);
    float3 x = LiberaGpuBirthTurn(float3(r0.x, r1.x, r2.x), axis, sine, cosine);
    float3 y = LiberaGpuBirthTurn(float3(r0.y, r1.y, r2.y), axis, sine, cosine);
    float3 z = LiberaGpuBirthTurn(float3(r0.z, r1.z, r2.z), axis, sine, cosine);
    sim.emitterRow0 = float4(x.x, y.x, z.x, r0.w);
    sim.emitterRow1 = float4(x.y, y.y, z.y, r1.w);
    sim.emitterRow2 = float4(x.z, y.z, z.z, r2.w);
}
// The Emitter Delta rows (0-3 the matrix, 4 the position) of a spread birth's first Update: what is left of the way from its
// place (Core birth_spread::Way::rest).
float4 LiberaGpuBirthDelta(LiberaGpuStep sim, float part, uint row)
{
    LiberaGpuStep from = sim;
    LiberaGpuPlaceBirth(from, part);
    float3 start = float3(from.emitterRow0.w, from.emitterRow1.w, from.emitterRow2.w);
    if (row == 4u) return float4(sim.emitterRow0.w - start.x, sim.emitterRow1.w - start.y, sim.emitterRow2.w - start.z, 0.0);
    if (row == 3u) return float4(0.0, 0.0, 0.0, 1.0);
    float3 x = float3(from.emitterRow0.x, from.emitterRow1.x, from.emitterRow2.x);
    float3 y = float3(from.emitterRow0.y, from.emitterRow1.y, from.emitterRow2.y);
    float3 z = float3(from.emitterRow0.z, from.emitterRow1.z, from.emitterRow2.z);
    float volume = dot(x, cross(y, z));
    if (volume == 0.0) return float4(row == 0u ? 1.0 : 0.0, row == 1u ? 1.0 : 0.0, row == 2u ? 1.0 : 0.0, 0.0);
    float4 end = row == 0u ? sim.emitterRow0 : row == 1u ? sim.emitterRow1 : sim.emitterRow2;
    float3 left = (cross(y, z) * end.x + cross(z, x) * end.y + cross(x, y) * end.z) / volume;
    return float4(left, end.w - dot(left, start));
}

// #562 Read Particle By ID: other particles are read as they were before the step, as on the CPU. A dispatch before the step keeps what the
// packet reads in the first register words of every thread, which no value of a kernel of the program uses: word 0 the Particle ID (0: no living
// particle), then the attributes.
void LiberaGpuKeepForOthers(uint i, LiberaGpuStep sim)
{
    if (sim.local >= LIBERA_CONST(Capacity) || i >= sim.stride || !sim.inStep) return;
    uint at = LIBERA_CONST(ParticleBase) + i;
    LiberaParticle p = LIBERA_LOAD(Particles, at);
    LIBERA_STORE(Registers, i, 0u);
    if (!LiberaParticleGetAlive(p)) return;
    LIBERA_LOOP for (uint n = 0u; n < LiberaGpuInstructionCount(); ++n)
    {
        uint4 first = LIBERA_LOAD(Instructions, 4u + n * 2u);
        uint4 second = LIBERA_LOAD(Instructions, 5u + n * 2u);
        uint op = first.x & 0xffffu;
        if (op != LIBERA_OP_READ_ATTRIBUTE_BY_ID && op != LIBERA_OP_READ_PARTICLE_FOUND) continue;
        LIBERA_STORE(Registers, i, LiberaGpuAttribute(p, second.w >> 16u, at, 2u).x);
        uint type = (first.x >> 16u) & 0xffu;
        if (op == LIBERA_OP_READ_ATTRIBUTE_BY_ID) LiberaGpuStoreResult(second.w & 0xffffu, type, sim.stride, i, LiberaGpuAttribute(p, second.z, at, type));
    }
}

// The nearest whole number of a Particle ID; 0, which no particle has, for anything that is none.
uint LiberaGpuWholeId(uint operand, uint bits)
{
    uint type = LiberaGpuOperandType(operand);
    if (type == 2u) return bits;
    if (type != 0u) return (bits & 0x80000000u) != 0u ? 0u : bits;
    float value = asfloat(bits);
    if (!(value > 0.0 && value < 4294967296.0)) return 0u;
    float below = floor(value);
    return uint(below) + (value - below >= 0.5 ? 1u : 0u);
}

// The thread that kept the particle with this ID, or 0xffffffff. The births take the places of the ring in turn, so the ID gives the place;
// a later birth may have it by now, or the particle is dead: then the kept ID is another one.
uint LiberaGpuRememberedBy(uint i, uint id, LiberaGpuStep sim)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint born = LiberaGpuRangeBornBefore(sim);
    if (id == 0u || id > born) return 0xffffffffu;
    uint place = (LiberaGpuRangeStart(sim) % capacity + capacity - 1u - (born - id) % capacity) % capacity;
    uint thread = i - sim.local + place;
    return LIBERA_LOAD(Registers, thread) == id ? thread : 0xffffffffu;
}

// A uniform of the packet, by its slot (GpuUniformSlot), for particle p at `at` in Particles. deltaTime, birth, bornNow and part are of the particle's own
// step (LiberaGpuRunParticle). A shader written from a program (Converter/Gpu/GpuVela.cs) calls it too.
uint4 LiberaGpuParticleUniform(uint aux, uint integer, LiberaParticle p, uint at, LiberaGpuStep sim, float deltaTime, uint birth, bool bornNow, float part)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint4 result = uint4(0u, 0u, 0u, 0u);
    if (aux == 0u) result = asuint(float4(deltaTime, 0.0, 0.0, 0.0));
    else if (aux == 1u) result = asuint(float4(sim.time, 0.0, 0.0, 0.0));
    else if (aux == 2u) result = asuint(float4(sim.emitterPosition.xyz, 0.0));
    else if (aux == 12u) result = asuint(float4(float(sim.local), 0.0, 0.0, 0.0));
    // #212 Spawn Index: the particle's place among this step's spawns (Spawn packet), else -1.
    else if (aux == 13u)
        result = asuint(float4(LIBERA_LOAD(Instructions, 1u).y == 0u ? float((sim.local + capacity - LiberaGpuRangeStart(sim)) % capacity) : -1.0, 0.0, 0.0, 0.0));
    // #562 Particle ID, the number that a particle's Seed is made of: Spawn has it (15: as a whole number, which GpuBirthNumber
    // stores), Update reads the stored one (integer = its attribute slot). Only the Float of the pin is rounded.
    else if (aux == 14u)
        result = asuint(float4(LiberaParticleIdValue(LIBERA_LOAD(Instructions, 1u).y == 0u
            ? LiberaGpuRangeBornBefore(sim) + birth + 1u : LiberaGpuAttribute(p, integer, at, 2u).x), 0.0, 0.0, 0.0));
    else if (aux == 15u) result = uint4(LiberaGpuRangeBornBefore(sim) + birth + 1u, 0u, 0u, 0u);
    // #109: QualityTier is tier + 1; 0 (not provided) reads as High.
    else if (aux == 22u) result = asuint(float4(sim.qualityTier == 0u ? 2.0 : float(min(sim.qualityTier - 1u, 4u)), 0.0, 0.0, 0.0));
    else if (aux >= 3u && aux <= 6u) result = asuint(aux == 3u ? sim.emitterRow0 :
        aux == 4u ? sim.emitterRow1 : aux == 5u ? sim.emitterRow2 : sim.emitterRow3);
    // #182 Emitter Delta Matrix rows (7-10, Float4) and Delta Position (11, Float3), FieldMappings rows 22-26.
    else if (aux >= 7u && aux <= 11u && part >= 0.0 && LIBERA_LOAD(Instructions, 1u).y != 0u && LiberaGpuBirthMoves(sim))
        result = asuint(LiberaGpuBirthDelta(sim, part, aux - 7u)); // #437
    // #502: any other birth is where the emitter is now, which has not moved since.
    else if (aux >= 7u && aux <= 11u && bornNow && LIBERA_LOAD(Instructions, 1u).y != 0u)
        result = asuint(float4(aux == 7u ? 1.0 : 0.0, aux == 8u ? 1.0 : 0.0, aux == 9u ? 1.0 : 0.0, aux == 10u ? 1.0 : 0.0));
    else if (aux >= 7u && aux <= 11u)
    {
        uint first = LIBERA_LOAD(Instructions, 1u).y == 0u ? LiberaGpuSpawnDeltaRow() : LiberaGpuEmitterDeltaRow();
        result = asuint(LIBERA_LOAD(FieldMappings, sim.mapBase + first + aux - 7u));
    }
    // #128 Owner Discontinuity (FieldMappings rows LiberaGpuDiscontinuityRow() + 0..5): 24 Happened, 25 Kind,
    // 26 Distance (row 0 lanes), 27 Offset (row 1), 28-31 the Delta Matrix rows (rows 2-5).
    else if (aux >= 24u && aux <= 26u)
    {
        float4 row = LIBERA_LOAD(FieldMappings, sim.mapBase + LiberaGpuDiscontinuityRow());
        result = asuint(float4(aux == 24u ? row.x : aux == 25u ? row.y : row.z, 0.0, 0.0, 0.0));
    }
    // #290 Finish State: the w lanes of the same rows 0 (progress) and 1 (time + 1 while finishing, else 0).
    else if (aux >= 64u)
        result = LiberaGpuFinishUniform(aux, LIBERA_LOAD(FieldMappings, sim.mapBase + LiberaGpuDiscontinuityRow() + 1u).w,
            LIBERA_LOAD(FieldMappings, sim.mapBase + LiberaGpuDiscontinuityRow()).w);
    else if (aux >= 27u && aux <= 31u) result = asuint(LIBERA_LOAD(FieldMappings, sim.mapBase + LiberaGpuDiscontinuityRow() + aux - 26u));
    return result;
}

// The operations that need the particle or its step. The interpreter below and a shader written from a program (Converter/Gpu/GpuVela.cs) both call them.

// How long the particle has moved before this look: not at all in its Spawn.
float LiberaGpuMovedTime(float deltaTime) { return LIBERA_LOAD(Instructions, 1u).y == 0u ? 0.0 : deltaTime; }

// Point Sets: a place in a set. domain 0 and 1: a point or a triangle, by an index or by the particle's Seed and a stream. Curve picks (#105): 2 at index,
// 3 Sweep (stream = its duration), 4 Uniform over this step's spawns; curve = its number in a set of several (#116).
float4 LiberaGpuPointSetPlace(uint set, uint domain, float index, float curve, float stream, LiberaParticle p, LiberaGpuStep sim)
{
    if (domain < 2u) return LiberaPointSetSample(set, domain, index, LiberaParticleGetSeed(p), stream);
    uint capacity = LIBERA_CONST(Capacity);
    return LiberaPointSetCurvePick(set, domain, curve, index, stream, sim.time, (sim.local + capacity - LiberaGpuRangeStart(sim)) % capacity, LiberaGpuRangeCount(sim));
}

// #562 Read Particle By ID: whether that particle lived before the step, and its attribute (word = the first kept word, LiberaGpuKeepForOthers).
bool LiberaGpuLived(uint id, uint i, LiberaGpuStep sim) { return LiberaGpuRememberedBy(i, id, sim) != 0xffffffffu; }
uint4 LiberaGpuAttributeOf(uint id, uint word, uint type, uint i, LiberaGpuStep sim)
{
    uint thread = LiberaGpuRememberedBy(i, id, sim);
    if (thread == 0xffffffffu) return uint4(0u, 0u, 0u, 0u);
    return LiberaGpuLoadOperand((word & 0xffffu) | (type << 24u), sim.stride, thread);
}

// #175 Emit Event: the particle as it is now becomes an event when the condition is above 0.5 (one per slot and step); name = the number of its name.
// The value of the operation is 0.
float LiberaGpuEmitEvent(uint i, LiberaParticle p, float condition, uint name)
{
    if (condition > 0.5 && LiberaGpuRecordsEvents()) LiberaGpuRecordEvent(i, p, 1u << (name & 7u));
    return 0.0;
}

// World Field (#82 W6-1): one output of a Field at an effect-space position. #523: found keeps everything that the search gave, and the
// other outputs of the same node take theirs from it (LiberaWorldFieldOutput). #521: with skip, no search runs.
float4 LiberaGpuFieldRead(uint field, uint selector, float3 position, bool skip, inout LiberaWorldFieldSample found)
{
    if (skip) found = LiberaWorldFieldNothingNear(field, position);
    else found = LiberaWorldFieldSearch(field, position);
    return LiberaWorldFieldOutput(field, selector, found);
}

// i: the thread (its register words); at = ParticleBase + i its particle in Particles (#278 pools);
// sim.local its index in its own ring.
void LiberaGpuRunParticle(uint i, LiberaGpuStep sim)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint local = sim.local;
    if (local >= capacity || i >= sim.stride || !sim.inStep) return;
    uint at = LIBERA_CONST(ParticleBase) + i;
    LiberaParticle p = LIBERA_LOAD(Particles, at);
    float deltaTime = sim.deltaTime;
    uint birth = (local + capacity - LiberaGpuRangeStart(sim)) % capacity;
    bool bornNow = birth < LiberaGpuRangeCount(sim);
    float part = bornNow ? LiberaGpuBirthPart(sim, birth) : -1.0;
    float lastPart = 0.0; // of the Lifetime: a particle ends in the step that ends within it (below)
    // Packet stage (header word 5): 0 Spawn, 1 Update.
    if (LIBERA_LOAD(Instructions, 1u).y == 0u)
    {
        // The spawn range [SpawnStart, SpawnStart + SpawnCount) wraps around the ring.
        if (!bornNow || LiberaParticleGetAlive(p)) return;
        if (part >= 0.0 && LiberaGpuBirthMoves(sim)) LiberaGpuPlaceBirth(sim, part);
        p = LiberaParticleEmpty();
        LiberaParticleSetAlive(p, true);
        LiberaParticleSetPosition(p, sim.emitterPosition.xyz);
        // #562: 2 seconds, as on the CPU (GpuLifetimeBound.DefaultLifetime).
        LiberaParticleSetLifetime(p, 2.0);
        LiberaParticleSetColor(p, float4(1.0, 1.0, 1.0, 1.0));
        LiberaParticleSetSize(p, float2(1.0, 1.0));
        // #213: the CPU's particle Seed: the system Seed (packet header word 15) and the particle's id, the 1-based
        // order of its birth (SpawnTotal = particles born before this frame, then the place in this frame's range;
        // #212: with the GPU-decided range, SpawnState's births before this step).
        uint systemSeed = LiberaInstanceSystemSeed(LIBERA_LOAD(Instructions, 3u).w, sim.seed);
        LiberaParticleSetSeed(p, LiberaParticleSeed(systemSeed, LiberaGpuRangeBornBefore(sim) + birth + 1u));
        uint shape = LIBERA_LAYOUT(Particles);
        for (uint row = LiberaParticle_FIXED_ROWS(shape); row < LiberaParticle_ROWS(shape); ++row)
            LIBERA_STORE_ROW(Particles, at, row, uint4(0u, 0u, 0u, 0u));
    }
    else
    {
        if (!LiberaParticleGetAlive(p)) return;
        if (!LiberaGpuFiniteParticle(p) || !(LiberaParticleGetLifetime(p) > 0.0))
        {
            LiberaParticleSetAlive(p, false);
            LIBERA_STORE(Particles, at, p);
            // A death with its last values (the publisher skips a copy that is not finite, as the CPU does).
            if (LiberaGpuRecordsEvents()) LiberaGpuRecordEvent(capacity + i, p, 1u);
            return;
        }
        // Its Seed tells a birth from a particle that kept the slot. #437: a spread one has lived only from its place on the way.
        if (bornNow && LiberaParticleGetSeed(p) != LiberaParticleSeed(
                LiberaInstanceSystemSeed(LIBERA_LOAD(Instructions, 3u).w, sim.seed), LiberaGpuRangeBornBefore(sim) + birth + 1u))
        {
            bornNow = false;
            part = -1.0;
        }
        // #562: any other birth is at the end of the step, so its first Update has no time yet, as on the CPU.
        // #562: 1/20 of a step, as System::over in LbCpuParticlesInternal.h: a life of whole steps ends with its last step on both,
        // however the sum of the steps is rounded. A birth never ends early, nor does a particle that stays (#465, word 12 = 2: its Age
        // is held just before the Lifetime).
        if (!bornNow && LIBERA_LOAD(Instructions, 3u).x != 2u && LiberaGpuIsFinite(deltaTime)) lastPart = max(deltaTime, 0.0) * 0.05;
        if (bornNow) deltaTime = part >= 0.0 ? deltaTime * (1.0 - part) : 0.0;
        // Header word 12: 1 = Update ages particles by DeltaTime before the packet runs.
        if (LIBERA_LOAD(Instructions, 3u).x == 1u)
            LiberaParticleSetAge(p, LiberaParticleGetAge(p) + (LiberaGpuIsFinite(deltaTime) ? max(deltaTime, 0.0) : 0.0));
    }
    LiberaWorldFieldSample found = LiberaWorldFieldEmptySample(); // what the last search of a World Field gave
    // BEGIN Program: a shader written from a program has its statements here (Converter/Gpu/GpuVela.cs).
    LIBERA_LOOP for (uint n = 0u; n < LiberaGpuInstructionCount(); ++n)
    {
        uint4 first = LIBERA_LOAD(Instructions, 4u + n * 2u);
        uint4 second = LIBERA_LOAD(Instructions, 5u + n * 2u);
        uint op = first.x & 0xffffu;
        uint type = (first.x >> 16u) & 0xffu;
        uint aux = second.z;
        uint integer = second.w;
        uint4 a = LiberaGpuLoadOperand(first.z, sim.stride, i);
        uint4 b = LiberaGpuLoadOperand(first.w, sim.stride, i);
        uint4 c = LiberaGpuLoadOperand(second.x, sim.stride, i);
        // Ops 41, 52, 53, 55, 56 and 57: d is the Float4 immediate constant (bounds, default value, thickness, stream).
        uint4 d = LiberaGpuLoadOperand(second.y, sim.stride, i);
        uint4 result = uint4(0u, 0u, 0u, 0u);
        if (LiberaGpuPureOperation(op, type, first, second, a, b, c, d, result)) { }
        else if (op == LIBERA_OP_READ_ATTRIBUTE) result = LiberaGpuAttribute(p, aux, at, type);
        else if (op == LIBERA_OP_READ_UNIFORM) result = LiberaGpuParticleUniform(aux, integer, p, at, sim, deltaTime, birth, bornNow, part);
        else if (op == LIBERA_OP_WRITE_ATTRIBUTE) LiberaGpuStoreAttribute(p, aux, a, at, type);
        // World Field: aux = Field index, integer = output selector.
        else if (op == LIBERA_OP_WORLD_FIELD) result = asuint(LiberaGpuFieldRead(aux, integer, asfloat(a).xyz, b.x != 0u, found));
        else if (op == LIBERA_OP_WORLD_FIELD_OUTPUT) result = asuint(LiberaWorldFieldOutput(aux, integer, found));
        else if (op == LIBERA_OP_SCENE_DEPTH) result = LiberaGpuSceneDepthRead(sim.mapBase, aux, integer, asfloat(d).x, asfloat(a).xyz, b.x != 0u);
        else if (op == LIBERA_OP_SCENE_COLLIDE) result = LiberaGpuSceneCollide(sim.mapBase, aux, integer, asfloat(d).x, asfloat(a).xyz, asfloat(b).xyz, asfloat(c).xyz, LiberaGpuMovedTime(deltaTime));
        // Point Sets: aux = set, integer.x = domain or attribute, immediate.x = random stream.
        else if (op == LIBERA_OP_POINT_SET_SAMPLE) result = asuint(LiberaGpuPointSetPlace(aux, integer, asfloat(a).x, asfloat(b).x, asfloat(d).x, p, sim));
        else if (op == LIBERA_OP_POINT_SET_READ) result = asuint(LiberaPointSetRead(asfloat(a), integer));
        else if (op == LIBERA_OP_POINT_SET_COUNT) result = asuint(float4(LiberaPointSetCount(aux, integer), 0.0, 0.0, 0.0));
        else if (op == LIBERA_OP_READ_ATTRIBUTE_BY_ID) result = LiberaGpuAttributeOf(LiberaGpuWholeId(first.z, a.x), integer, type, i, sim);
        else if (op == LIBERA_OP_READ_PARTICLE_FOUND) result.x = LiberaGpuLived(LiberaGpuWholeId(first.z, a.x), i, sim) ? 1u : 0u;
        else if (op == LIBERA_OP_EMIT_EVENT) result.x = asuint(LiberaGpuEmitEvent(i, p, asfloat(a).x, integer));
        if (op != LIBERA_OP_WRITE_ATTRIBUTE) LiberaGpuStoreResult(first.y, type, sim.stride, i, result);
    }
    // END Program
    LiberaParticleSetAge(p, max(LiberaParticleGetAge(p), 0.0));
    if (!LiberaGpuFiniteParticle(p) || !(LiberaParticleGetLifetime(p) > 0.0) || LiberaParticleGetAge(p) >= LiberaParticleGetLifetime(p) - lastPart)
        LiberaParticleSetAlive(p, false);
    LiberaParticleSetAlive(p, LiberaParticleGetAlive(p));
    // #581: as on the CPU, a size below 0 is 0.
    LiberaParticleSetSize(p, max(LiberaParticleGetSize(p), float2(0.0, 0.0)));
    LIBERA_STORE(Particles, at, p);
    // A particle that was alive (or spawned) this step and is dead now: a death with its last values.
    if (!LiberaParticleGetAlive(p) && LiberaGpuRecordsEvents()) LiberaGpuRecordEvent(capacity + i, p, 1u);
}

// #309 (docs/design/gpu-live-particles.md §6): the particle of spawn thread n when only the spawn ranges are dispatched:
// the n-th spawn of the range, or of the systems' ranges one after another; 0xffffffff past the last one
// (Core gpu_batch::spawnThread).
uint LiberaGpuSpawnThread(uint n)
{
    uint capacity = LIBERA_CONST(Capacity);
    if (capacity == 0u) return 0xffffffffu;
    if (!LiberaGpuBatched())
        return n < min(LIBERA_CONST(SpawnCount), capacity) ? (LIBERA_CONST(SpawnStart) + n) % capacity : 0xffffffffu;
    // The last slot whose first thread is not past n; a slot without spawns shares its first thread with the next one.
    uint slot = 0u;
    uint end = LIBERA_CONST(SpawnStart);
    LIBERA_LOOP while (end - slot > 1u)
    {
        uint middle = slot + (end - slot) / 2u;
        if (asuint(LIBERA_LOAD(Instances, middle * 8u + 7u).y) <= n) slot = middle;
        else end = middle;
    }
    uint offset = n - asuint(LIBERA_LOAD(Instances, slot * 8u + 7u).y);
    uint4 counts = asuint(LIBERA_LOAD(Instances, slot * 8u));
    return offset < min(counts.y, capacity) ? slot * capacity + (counts.x + offset) % capacity : 0xffffffffu;
}

LIBERA_KERNELS

void SimulateMain(uint3 id)
{
    if (LIBERA_CONST(Remember) != 0u)
    {
        LiberaGpuKeepForOthers(id.x, LiberaGpuLoadStep(id.x));
        return;
    }
    uint i = LIBERA_CONST(SpawnRange) == 0xffffffffu ? LiberaGpuSpawnThread(id.x) : id.x;
    if (i == 0xffffffffu) return;
    LiberaGpuRunParticle(i, LiberaGpuLoadStep(i));
}

// #212: one thread decides this step's range (docs/design/gpu-event-spawn.md §3; Core gpu_event_spawn::prepare).
// SpawnCount = the host's own count c, with bit 31 set on the first step after the scope installed this frame's
// Event Points: only that step takes the events n (word 4 counts those steps).
void PrepareSpawnMain(uint3 id)
{
    if (id.x != 0u) return;
    uint capacity = LIBERA_CONST(Capacity);
    if (capacity == 0u) return;
    uint host = LIBERA_CONST(SpawnCount);
    uint events = 0u;
    if ((host & 0x80000000u) != 0u)
    {
        events = min(uint(max(LiberaPointSetCount(LIBERA_LOAD(SpawnState, 6u), 0u), 0.0)), 65536u);
        LIBERA_STORE(SpawnState, 4u, LIBERA_LOAD(SpawnState, 4u) + 1u);
    }
    uint perEvent = min(LIBERA_LOAD(SpawnState, 7u), 1024u);
    uint want = events * perEvent + min(host & 0x7fffffffu, capacity);
    uint count = min(want, capacity);
    uint head = LIBERA_LOAD(SpawnState, 0u) % capacity;
    LIBERA_STORE(SpawnState, 1u, head);
    LIBERA_STORE(SpawnState, 2u, count);
    LIBERA_STORE(SpawnState, 0u, (head + count) % capacity);
    LIBERA_STORE(SpawnState, 3u, LIBERA_LOAD(SpawnState, 3u) + count);
    LIBERA_STORE(SpawnState, 5u, LIBERA_LOAD(SpawnState, 5u) + (want - count));
    LIBERA_STORE(SpawnState, 8u, LIBERA_LOAD(SpawnState, 8u) + events);
}

void ClearEventsMain(uint3 id)
{
    if (id.x >= LIBERA_CONST(Capacity) * 2u) return;
    LIBERA_STORE(Events, id.x, LiberaParticleEmpty());
}
