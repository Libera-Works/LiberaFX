// GPU constraint solver kernels (#108 stage 1): Begin, Solve (one Jacobi XPBD iteration), Finish.
// The C# twin in Gpu/LiberaGpu.Core.Tests/ConstraintTests.cs runs the same steps. Portable Libera shader source.
struct LiberaConstraintParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

bool LiberaConstraintFinite(float3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

uint LiberaConstraintWord(uint slot, uint offset)
{
    return LIBERA_LOAD(CustomData, slot * LIBERA_CONST(CustomStride) + offset);
}

void LiberaConstraintStoreWord(uint slot, uint offset, uint value)
{
    LIBERA_STORE(CustomData, slot * LIBERA_CONST(CustomStride) + offset, value);
}

// InvMass of a particle: finite and 0 or more (a non-finite value moves freely, as the default 1).
float LiberaConstraintInvMass(uint slot)
{
    float w = asfloat(LiberaConstraintWord(slot, LIBERA_CONST(InvMassOffset)));
    return isfinite(w) ? max(w, 0.0) : 1.0;
}

// The partner spawn id of link slot `link` of spawn id k, or 0xffffffff when the slot has no partner.
uint LiberaConstraintPartner(uint k, uint link)
{
    uint none = 0xffffffffu;
    if (link >= 4u && LIBERA_CONST(Bend) == 0u) return none;
    if (LIBERA_CONST(Pattern) == 0u)
    {
        uint strand = max(LIBERA_CONST(Strand), 2u);
        uint along = k % strand;
        if (link == 0u) return along >= 1u ? k - 1u : none;
        if (link == 1u) return along + 1u < strand ? k + 1u : none;
        if (link == 4u) return along >= 2u ? k - 2u : none;
        if (link == 5u) return along + 2u < strand ? k + 2u : none;
        return none;
    }
    uint width = max(LIBERA_CONST(Width), 2u);
    uint column = k % width;
    if (link == 0u) return column >= 1u ? k - 1u : none;
    if (link == 1u) return column + 1u < width ? k + 1u : none;
    if (link == 2u) return k >= width ? k - width : none;
    if (link == 3u) return k + width;
    if (link == 4u) return column >= 2u ? k - 2u : none;
    if (link == 5u) return column + 2u < width ? k + 2u : none;
    if (link == 6u) return k >= 2u * width ? k - 2u * width : none;
    return k + 2u * width;
}

// The position this pass reads: pass 0 reads the particles (after Update), later passes the previous pass's half.
float3 LiberaConstraintSource(uint slot)
{
    uint passIndex = LIBERA_CONST(Pass);
    if (passIndex == 0u) return LIBERA_LOAD(Particles, slot).positionAge.xyz;
    return LIBERA_LOAD(Positions, ((passIndex - 1u) & 1u) * LIBERA_CONST(Capacity) + slot).xyz;
}

LIBERA_KERNELS

// Before Update: a live particle not bound yet (custom words zeroed by Spawn) takes the spawn id of its
// slot's latest spawn (the newest id <= SpawnTotal - 1 that is congruent to the slot) and fresh links;
// every live bound particle stores its step-start position.
void BeginMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint i = id.x;
    if (i >= capacity) return;
    LiberaConstraintParticle p = LIBERA_LOAD(Particles, i);
    if (p.seedAlive.y == 0u) return;
    if (LiberaConstraintWord(i, LIBERA_CONST(IdOffset)) == 0u)
    {
        uint total = LIBERA_CONST(SpawnTotal);
        if (total == 0u || i > total - 1u) return;
        uint k = total - 1u - ((total - 1u - i) % capacity);
        LiberaConstraintStoreWord(i, LIBERA_CONST(IdOffset), k + 1u);
        for (uint link = 0u; link < 8u; ++link)
            LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + link, asuint(-1.0));
    }
    LiberaConstraintStoreWord(i, LIBERA_CONST(PrevOffset), asuint(p.positionAge.x));
    LiberaConstraintStoreWord(i, LIBERA_CONST(PrevOffset) + 1u, asuint(p.positionAge.y));
    LiberaConstraintStoreWord(i, LIBERA_CONST(PrevOffset) + 2u, asuint(p.positionAge.z));
}

// One Jacobi iteration: every live link (i, j) with rest r gives
//   dx_i = -(w_i / (w_i + w_j + alpha / h^2)) * (|d| - r) * d / |d|,  d = x_i - x_j,
// averaged over the links that corrected; positions update only in the other half (order-independent).
// A link captures its rest length the first time both ends are alive, and breaks for good when stretched
// past rest * BreakStretch (both ends see the same positions, so both break it in the same pass).
void SolveMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint i = id.x;
    if (i >= capacity) return;
    float3 xi = LiberaConstraintSource(i);
    uint targetIndex = (LIBERA_CONST(Pass) & 1u) * capacity + i;
    uint bound = LiberaConstraintWord(i, LIBERA_CONST(IdOffset));
    if (LIBERA_LOAD(Particles, i).seedAlive.y == 0u || bound == 0u)
    {
        LIBERA_STORE(Positions, targetIndex, float4(xi, 1.0));
        return;
    }
    uint k = bound - 1u;
    float wi = LiberaConstraintInvMass(i);
    float h = LIBERA_CONST(SubstepTime);
    float inverseH2 = h > 0.0 ? 1.0 / (h * h) : 0.0;
    float3 sum = float3(0.0, 0.0, 0.0);
    float corrected = 0.0;
    LIBERA_LOOP for (uint link = 0u; link < 8u; ++link)
    {
        uint partner = LiberaConstraintPartner(k, link);
        if (partner == 0xffffffffu || partner >= LIBERA_CONST(SpawnTotal)) continue;
        uint j = partner % capacity;
        if (LIBERA_LOAD(Particles, j).seedAlive.y == 0u || LiberaConstraintWord(j, LIBERA_CONST(IdOffset)) != partner + 1u) continue;
        float rest = asfloat(LiberaConstraintWord(i, LIBERA_CONST(RestOffset) + link));
        if (rest < -1.5) continue;
        float3 d = xi - LiberaConstraintSource(j);
        float len = length(d);
        if (!isfinite(len)) continue;
        if (rest < -0.5)
        {
            rest = len;
            LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + link, asuint(rest));
        }
        if (LIBERA_CONST(BreakStretch) > 0.0 && len > rest * LIBERA_CONST(BreakStretch))
        {
            LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + link, asuint(-2.0));
            continue;
        }
        if (!(len > 0.0)) continue;
        float alpha = (link >= 4u ? LIBERA_CONST(BendCompliance) : LIBERA_CONST(Compliance)) * inverseH2;
        float denominator = wi + LiberaConstraintInvMass(j) + alpha;
        if (!(denominator > 0.0)) continue;
        float3 correction = d * (-(wi / denominator) * (len - rest) / len);
        if (!LiberaConstraintFinite(correction)) continue;
        sum += correction;
        corrected += 1.0;
    }
    float3 result = corrected > 0.0 ? xi + sum * (LIBERA_CONST(Relaxation) / corrected) : xi;
    LIBERA_STORE(Positions, targetIndex, float4(LiberaConstraintFinite(result) ? result : xi, 1.0));
}

// After the last Solve (Pass = passes run): the solved position, v = (x - x0) / dt, v *= 1 - Damping.
// A non-finite solved position drops the step's corrections (the Update position stays).
void FinishMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint i = id.x;
    uint passIndex = LIBERA_CONST(Pass);
    if (i >= capacity || passIndex == 0u) return;
    LiberaConstraintParticle p = LIBERA_LOAD(Particles, i);
    if (p.seedAlive.y == 0u || LiberaConstraintWord(i, LIBERA_CONST(IdOffset)) == 0u) return;
    float3 x = LIBERA_LOAD(Positions, ((passIndex - 1u) & 1u) * capacity + i).xyz;
    if (!LiberaConstraintFinite(x)) x = p.positionAge.xyz;
    float3 start = float3(asfloat(LiberaConstraintWord(i, LIBERA_CONST(PrevOffset))),
        asfloat(LiberaConstraintWord(i, LIBERA_CONST(PrevOffset) + 1u)),
        asfloat(LiberaConstraintWord(i, LIBERA_CONST(PrevOffset) + 2u)));
    float dt = LIBERA_CONST(DeltaTime);
    if (dt > 0.0 && LiberaConstraintFinite(start))
    {
        float3 velocity = (x - start) * ((1.0 - saturate(LIBERA_CONST(Damping))) / dt);
        if (LiberaConstraintFinite(velocity)) p.velocityLifetime.xyz = velocity;
    }
    p.positionAge.xyz = x;
    LIBERA_STORE(Particles, i, p);
}
