// A GPU ribbon's Render Graph (#128): the GPU twin of LbRibbonAdapter::evaluateRenderGraph and the strip frame of
// Core/include/liberafx/LbRibbonFrame.h. Each built point is a particle with the point's position (effect world),
// size (width, width) and colour; Tangent is its unit strip direction (the CPU's libera_ribbon_tangents walk: the
// next distinct point minus the previous one, one-sided at the strip ends, zero for a single point). Measure walks each
// strip once and leaves Age and Life (RibbonStripLength.lsl) in the output rows. Evaluate writes
// the outputs only (neighbours are read while other points evaluate); Frame then walks each strip on one thread, keeps
// the sides of points with a Normal continuous (a side that would turn more than 90 degrees from the previous one is
// reversed, a Normal parallel to the tangent takes the previous side) and writes the points back. A Width Direction (#494, in
// rows of 15 floats: a graph without one has 12) is the side itself and wins over the Normal.
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

uint LiberaRenderPointCount()
{
    return min(LIBERA_LOAD(Counters, 0u), LIBERA_CONST(PointCapacity));
}

// A point's position: as built (fromOutputs false) or as the Render Graph placed it (true).
float3 LiberaRenderPosition(uint index, bool fromOutputs)
{
    if (!fromOutputs) return LIBERA_LOAD(Points, index * 3u).xyz;
    uint base = index * LIBERA_CONST(OutputStride);
    return float3(LIBERA_LOAD(Outputs, base), LIBERA_LOAD(Outputs, base + 1u), LIBERA_LOAD(Outputs, base + 2u));
}

bool LiberaRenderDistinct(float3 a, float3 b)
{
    return length(a - b) > 0.000001;
}

// The strip direction at i (LbRibbonFrame tangentAt over distinct neighbours; runs of repeated points share it).
// #186: on a ring (closed) the first point's previous is the point before the seam (the last point, which is the first
// again); the last ring point's next is the seam, so it turns toward the first.
float3 LiberaRenderTangent(uint i, uint first, uint last, bool closed, bool fromOutputs)
{
    float3 p = LiberaRenderPosition(i, fromOutputs);
    uint run = i;
    LIBERA_LOOP for (uint back = 0u; back < 16u; ++back)
    {
        if (run <= first) break;
        if (LiberaRenderDistinct(LiberaRenderPosition(run - 1u, fromOutputs), p)) break;
        run -= 1u;
    }
    uint next = i + 1u;
    LIBERA_LOOP for (uint ahead = 0u; ahead < 16u; ++ahead)
    {
        if (next > last) break;
        if (LiberaRenderDistinct(p, LiberaRenderPosition(next, fromOutputs))) break;
        next += 1u;
    }
    bool hasNext = next <= last;
    uint previousIndex = run > first ? run - 1u : (last > first + 1u ? last - 1u : first);
    bool hasPrevious = run > first || (closed && last > first + 1u);
    float3 direction = float3(0.0, 0.0, 0.0);
    if (hasNext) direction = LiberaRenderPosition(next, fromOutputs) - p;
    else if (hasPrevious) direction = p - LiberaRenderPosition(previousIndex, fromOutputs);
    if (hasNext && hasPrevious)
    {
        float3 central = LiberaRenderPosition(next, fromOutputs) - LiberaRenderPosition(previousIndex, fromOutputs);
        if (length(central) > 0.000000000001) direction = central;
    }
    return LiberaTopologyStripSafeNormal(direction, float3(0.0, 0.0, 0.0));
}

// The strip a built point belongs to, or false for a point outside the built range; closed (#186) for a ring.
bool LiberaRenderStrip(uint i, out uint first, out uint last, out bool closed)
{
    float4 strip = LIBERA_LOAD(Points, i * 3u + 2u);
    first = LiberaTopologyStripFirst(strip);
    last = asuint(strip.w);
    closed = LiberaTopologyStripClosed(strip);
    return first <= i && i <= last && last < LiberaRenderPointCount();
}

// Render uniforms: 1 time, 13-16 view rows, 17-20 the identity draw rows, 22 quality tier, 23 projection, 24 tangent,
// 64-66 Finish State (#290).
uint4 LiberaRenderUniform(uint aux, float3 tangent)
{
    if (aux == 1u) return asuint(float4(LIBERA_CONST(Time), 0.0, 0.0, 0.0));
    // Constant indices: Unreal (D3D12/DXC) reads a constant array wrongly through a dynamic index.
    if (aux == 13u) return asuint(LIBERA_CONST(ViewRows)[0]);
    if (aux == 14u) return asuint(LIBERA_CONST(ViewRows)[1]);
    if (aux == 15u) return asuint(LIBERA_CONST(ViewRows)[2]);
    if (aux == 16u) return asuint(LIBERA_CONST(ViewRows)[3]);
    if (aux == 17u) return asuint(float4(1.0, 0.0, 0.0, 0.0));
    if (aux == 18u) return asuint(float4(0.0, 1.0, 0.0, 0.0));
    if (aux == 19u) return asuint(float4(0.0, 0.0, 1.0, 0.0));
    if (aux == 20u) return asuint(float4(0.0, 0.0, 0.0, 1.0));
    if (aux == 22u) return asuint(float4(LIBERA_CONST(QualityTier) == 0u ? 2.0 : float(min(LIBERA_CONST(QualityTier) - 1u, 4u)), 0.0, 0.0, 0.0));
    if (aux == 23u) return asuint(LIBERA_CONST(ViewProjection));
    if (aux == 24u) return asuint(float4(tangent, 0.0));
    if (aux >= 26u && aux <= 30u) return LiberaGpuClockUniform(aux, LIBERA_CONST(Clock), LIBERA_CONST(NormalizedAge));
    if (aux >= 64u) return LiberaGpuFinishUniform(aux, LIBERA_CONST(FinishTime), LIBERA_CONST(FinishProgress));
    return uint4(0u, 0u, 0u, 0u);
}

// #225: a lane of a built point's value rows (0 past the last).
uint4 LiberaRenderPointLane(uint index, uint lane)
{
    uint rows = LIBERA_CONST(ValueRows);
    uint row = 1u + lane / 4u;
    if (row >= rows) return uint4(0u, 0u, 0u, 0u);
    float4 lanes = LIBERA_LOAD(Points, LIBERA_CONST(PointCapacity) * 3u + index * rows + row);
    return uint4(asuint(lanes[lane % 4u]), 0u, 0u, 0u);
}

LIBERA_KERNELS

// One thread per strip (its first point's).
void MeasureMain(uint3 id)
{
    uint i = id.x;
    if (i >= LiberaRenderPointCount()) return;
    uint first;
    uint last;
    bool closed;
    if (!LiberaRenderStrip(i, first, last, closed) || first != i) return;
    LiberaRibbonStoreLengths(first, last, closed, LIBERA_CONST(OutputStride));
}

void EvaluateMain(uint3 id)
{
    uint i = id.x;
    if (i >= LiberaRenderPointCount()) return;
    uint first;
    uint last;
    bool closed;
    if (!LiberaRenderStrip(i, first, last, closed)) return;
    // #186: a ring's seam (its last point) is evaluated as its first point, so both give the same outputs.
    uint self = closed && i == last ? first : i;
    float4 head = LIBERA_LOAD(Points, self * 3u);
    float3 tangent = LiberaRenderTangent(self, first, last, closed, false);
    // #149: Measure left them in this point's own output row.
    float age = LIBERA_LOAD(Outputs, i * LIBERA_CONST(OutputStride));
    float life = LIBERA_LOAD(Outputs, i * LIBERA_CONST(OutputStride) + 1u);
    // The point as a particle (RenderParticle defaults otherwise: no velocity).
    LiberaParticle p = LiberaParticleEmpty();
    LiberaParticleSetAlive(p, true);
    LiberaParticleSetSeed(p, self);
    LiberaParticleSetPosition(p, head.xyz);
    LiberaParticleSetAge(p, age);
    LiberaParticleSetLifetime(p, life);
    LiberaParticleSetColor(p, LIBERA_LOAD(Points, self * 3u + 1u));
    LiberaParticleSetSize(p, float2(head.w, head.w));
    LIBERA_LOOP for (uint n = 0u; n < LiberaGpuInstructionCount(); ++n)
    {
        uint4 first4 = LIBERA_LOAD(Instructions, 4u + n * 2u);
        uint4 second = LIBERA_LOAD(Instructions, 5u + n * 2u);
        uint op = first4.x & 0xffffu;
        uint type = (first4.x >> 16u) & 0xffu;
        uint aux = second.z;
        uint4 a = LiberaGpuLoadOperand(first4.z, LIBERA_CONST(PointCapacity), i);
        uint4 b = LiberaGpuLoadOperand(first4.w, LIBERA_CONST(PointCapacity), i);
        uint4 c = LiberaGpuLoadOperand(second.x, LIBERA_CONST(PointCapacity), i);
        uint4 d = LiberaGpuLoadOperand(second.y, LIBERA_CONST(PointCapacity), i);
        uint4 result = uint4(0u, 0u, 0u, 0u);
        if (LiberaGpuPureOperation(op, type, first4, second, a, b, c, d, result)) { }
        else if (op == LIBERA_OP_READ_ATTRIBUTE)
        {
            if (aux < LIBERA_PARTICLE_NAMED_SLOT) result = LiberaParticleAttribute(p, aux);
            else result = LiberaRenderPointLane(self, aux - LIBERA_PARTICLE_NAMED_SLOT);
        }
        else if (op == LIBERA_OP_READ_UNIFORM) result = LiberaRenderUniform(aux, tangent);
        else if (op == LIBERA_OP_WRITE_ATTRIBUTE)
        {
            float4 v = asfloat(type == 0u || type >= 4u ? LiberaGpuLeaving(a) : a); // #581
            uint width = type >= 4u ? type - 2u : 1u;
            uint base = i * LIBERA_CONST(OutputStride) + aux;
            LIBERA_STORE(Outputs, base, v.x);
            if (width > 1u) LIBERA_STORE(Outputs, base + 1u, v.y);
            if (width > 2u) LIBERA_STORE(Outputs, base + 2u, v.z);
            if (width > 3u) LIBERA_STORE(Outputs, base + 3u, v.w);
        }
        if (op != LIBERA_OP_WRITE_ATTRIBUTE) LiberaGpuStoreResult(first4.y, type, LIBERA_CONST(PointCapacity), i, result);
    }
}

void FrameMain(uint3 id)
{
    uint i = id.x;
    if (i >= LiberaRenderPointCount()) return;
    uint first;
    uint last;
    bool closed;
    if (!LiberaRenderStrip(i, first, last, closed) || first != i) return;
    // Points of this strip whose outputs are not finite (or a negative width) keep their built values.
    float3 previousSide = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (uint k = first; k <= last; ++k)
    {
        uint base = k * LIBERA_CONST(OutputStride);
        float3 position = LiberaRenderPosition(k, true);
        float width = LIBERA_LOAD(Outputs, base + 3u);
        float4 color = float4(LIBERA_LOAD(Outputs, base + 5u), LIBERA_LOAD(Outputs, base + 6u), LIBERA_LOAD(Outputs, base + 7u),
            LIBERA_LOAD(Outputs, base + 8u));
        float3 normal = float3(LIBERA_LOAD(Outputs, base + 9u), LIBERA_LOAD(Outputs, base + 10u), LIBERA_LOAD(Outputs, base + 11u));
        float3 given = float3(0.0, 0.0, 0.0);
        if (LIBERA_CONST(OutputStride) >= 15u)
            given = float3(LIBERA_LOAD(Outputs, base + 12u), LIBERA_LOAD(Outputs, base + 13u), LIBERA_LOAD(Outputs, base + 14u));
        if (!LiberaGpuIsFinite(float4(position, width)) || !LiberaGpuIsFinite(color) || !LiberaGpuIsFinite(float4(normal, 0.0)) ||
            !LiberaGpuIsFinite(float4(given, 0.0)) || width < 0.0)
        {
            previousSide = float3(0.0, 0.0, 0.0);
            continue;
        }
        uint bits = 0u;
        if (length(given) > 0.000000000001)
        {
            bits = LiberaTopologyStripPackWidth(given);
            previousSide = LiberaTopologyStripSafeNormal(given, previousSide);
        }
        else if (length(normal) > 0.000000000001)
        {
            float3 tangent = LiberaRenderTangent(k, first, last, closed, true);
            bool hasPrevious = length(previousSide) > 0.000000000001;
            float3 side = float3(0.0, 0.0, 0.0);
            if (!hasPrevious || !LiberaTopologyStripParallel(tangent, normal)) side = LiberaTopologyStripSafeNormal(cross(tangent, normal), side);
            if (length(side) <= 0.000000000001 && hasPrevious)
                side = LiberaTopologyStripSafeNormal(previousSide - tangent * dot(previousSide, tangent), float3(0.0, 0.0, 0.0));
            if (length(side) <= 0.000000000001) side = LiberaTopologyStripSide(tangent, float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0), 0u);
            if (hasPrevious && dot(side, previousSide) < 0.0) side = -side;
            // The draw takes side = tangent x reference, so the reference is side x tangent (a zero tangent keeps the Normal).
            float3 reference = cross(side, tangent);
            bits = LiberaTopologyStripPackNormal(length(reference) > 0.000000000001 ? reference : normal);
            previousSide = side;
        }
        else
        {
            previousSide = float3(0.0, 0.0, 0.0);
        }
        float4 strip = LIBERA_LOAD(Points, k * 3u + 2u);
        LIBERA_STORE(Points, k * 3u, float4(position, width));
        LIBERA_STORE(Points, k * 3u + 1u, color);
        LIBERA_STORE(Points, k * 3u + 2u, float4(strip.x, asfloat(bits), strip.z, strip.w));
    }
    // #301: the points may have moved, so the spare directions Build stored are made again (points whose side is not settled).
    LiberaRibbonStoreSpares(first, last, closed, LIBERA_CONST(CurvePieces));
    if (closed && last > first)
    {
        // #186: the seam is the first point again (its side too, so the loop does not twist there); only U stays its own.
        float4 seam = LIBERA_LOAD(Points, last * 3u + 2u);
        LIBERA_STORE(Points, last * 3u, LIBERA_LOAD(Points, first * 3u));
        LIBERA_STORE(Points, last * 3u + 1u, LIBERA_LOAD(Points, first * 3u + 1u));
        LIBERA_STORE(Points, last * 3u + 2u, float4(seam.x, LIBERA_LOAD(Points, first * 3u + 2u).y, seam.z, seam.w));
    }
}
