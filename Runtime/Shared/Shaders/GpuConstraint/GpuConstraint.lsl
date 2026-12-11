// GPU constraint solver kernels (#108 stage 1): Begin, Solve (one Jacobi XPBD iteration with accumulated
// Lagrange multipliers; substeps re-predict positions), Finish.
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

// InvMass of a particle, as the CPU solver reads it: a finite value above 0 moves it; 0, a negative or a
// non-finite value pins it (0).
float LiberaConstraintInvMass(uint slot)
{
    float w = asfloat(LiberaConstraintWord(slot, LIBERA_CONST(InvMassOffset)));
    return isfinite(w) && w > 0.0 ? w : 0.0;
}

// The step solves only with a finite step time above 0 (else links still bind and capture their rest).
bool LiberaConstraintSolving()
{
    float dt = LIBERA_CONST(DeltaTime);
    float h = LIBERA_CONST(SubstepTime);
    return isfinite(dt) && dt > 0.0 && isfinite(h) && h > 0.0;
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

// Scratch rows (Capacity four-lane entries each): 0-1 ping-pong positions, 2-3 the eight link multipliers (owner-only),
// 4 the substep's start position in xyz and, in w, 1 when the particle has a live link this step (owner-only).
uint LiberaConstraintRow(uint row, uint slot)
{
    return row * LIBERA_CONST(Capacity) + slot;
}

float3 LiberaConstraintStepStart(uint slot)
{
    return float3(asfloat(LiberaConstraintWord(slot, LIBERA_CONST(PrevOffset))),
        asfloat(LiberaConstraintWord(slot, LIBERA_CONST(PrevOffset) + 1u)),
        asfloat(LiberaConstraintWord(slot, LIBERA_CONST(PrevOffset) + 2u)));
}

// The position this pass reads. Pass 0 predicts substep 0 from the step start x0 and the Update position:
// x0 + (x_update - x0) / Substeps (a bound particle; others read the Update position). Later passes read the
// previous pass's half, where the last pass of a substep left the next substep's prediction.
float3 LiberaConstraintSource(uint slot)
{
    uint passIndex = LIBERA_CONST(Pass);
    if (passIndex != 0u) return LIBERA_LOAD(Positions, LiberaConstraintRow((passIndex - 1u) & 1u, slot)).xyz;
    float3 updated = LIBERA_LOAD(Particles, slot).positionAge.xyz;
    if (LiberaConstraintWord(slot, LIBERA_CONST(IdOffset)) == 0u) return updated;
    float3 start = LiberaConstraintStepStart(slot);
    if (!LiberaConstraintFinite(start)) return updated;
    return start + (updated - start) / float(max(LIBERA_CONST(Substeps), 1u));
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

// One Jacobi iteration of XPBD: every live link (i, j) with rest r, d = x_i - x_j, C = |d| - r and
// alpha~ = compliance / h^2 updates its multiplier and moves i:
//   dlambda = omega * (-C - alpha~ * lambda) / (w_i + w_j + alpha~),  lambda += dlambda,  dx_i = w_i * dlambda * d / |d|.
// Both ends see the same positions, weights and lambda, so each keeps its own copy of the link's lambda.
// omega = Relaxation / (links a particle has in the pattern) keeps the Jacobi sum from overshooting; it changes
// only how fast an iteration converges, not the solution (C + alpha~ * lambda = 0). Multipliers restart at each
// substep. Positions update only in the other half (order-independent).
// Binding, as on CPU (LbCpuParticleConstraints.cpp): a partner not born yet waits; a partner that died (its slot
// no longer holds it) breaks the link for good; a link captures its rest length the first step both ends are
// alive, from both ends' positions after that step's Update (so both ends capture the same value). A link
// breaks for good when stretched past rest * BreakStretch (both ends see the same positions, so both break it
// in the same pass). Pass 0 records in row 4's w whether the particle has a live link this step; Finish solves
// only those particles. Without a step time above 0 the links only bind.
// The last pass of a substep stores the substep's solved position as the next start and writes the
// prediction x + (x - start) for the next substep.
void SolveMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint i = id.x;
    if (i >= capacity) return;
    float3 xi = LiberaConstraintSource(i);
    uint passIndex = LIBERA_CONST(Pass);
    uint targetIndex = LiberaConstraintRow(passIndex & 1u, i);
    uint boundId = LiberaConstraintWord(i, LIBERA_CONST(IdOffset));
    if (LIBERA_LOAD(Particles, i).seedAlive.y == 0u || boundId == 0u)
    {
        LIBERA_STORE(Positions, targetIndex, float4(xi, 1.0));
        return;
    }
    uint iterations = max(LIBERA_CONST(Iterations), 1u);
    bool firstIteration = passIndex % iterations == 0u;
    bool lastIteration = passIndex % iterations == iterations - 1u;
    bool lastPass = passIndex + 1u >= iterations * max(LIBERA_CONST(Substeps), 1u);
    bool solving = LiberaConstraintSolving();
    // Row 4: xyz the substep's start, w 1 when the particle has a live link this step (written in pass 0).
    float4 startRow = passIndex == 0u ? float4(0.0, 0.0, 0.0, 0.0) : LIBERA_LOAD(Positions, LiberaConstraintRow(4u, i));
    // A scalar array: FXC indexes it dynamically, not the components of a vector.
    float4 lowLinks = firstIteration ? float4(0.0, 0.0, 0.0, 0.0) : LIBERA_LOAD(Positions, LiberaConstraintRow(2u, i));
    float4 highLinks = firstIteration ? float4(0.0, 0.0, 0.0, 0.0) : LIBERA_LOAD(Positions, LiberaConstraintRow(3u, i));
    float multipliers[8];
    multipliers[0] = lowLinks.x; multipliers[1] = lowLinks.y; multipliers[2] = lowLinks.z; multipliers[3] = lowLinks.w;
    multipliers[4] = highLinks.x; multipliers[5] = highLinks.y; multipliers[6] = highLinks.z; multipliers[7] = highLinks.w;
    uint k = boundId - 1u;
    float3 updated = LIBERA_LOAD(Particles, i).positionAge.xyz;
    float wi = LiberaConstraintInvMass(i);
    float h = LIBERA_CONST(SubstepTime);
    float inverseH2 = h > 0.0 ? 1.0 / (h * h) : 0.0;
    float degree = (LIBERA_CONST(Pattern) == 1u ? 4.0 : 2.0) * (LIBERA_CONST(Bend) != 0u ? 2.0 : 1.0);
    float omega = LIBERA_CONST(Relaxation) / degree;
    float3 sum = float3(0.0, 0.0, 0.0);
    bool linked = false;
    LIBERA_LOOP for (uint link = 0u; link < 8u; ++link)
    {
        float rest = asfloat(LiberaConstraintWord(i, LIBERA_CONST(RestOffset) + link));
        if (rest < -1.5) continue;
        uint partner = LiberaConstraintPartner(k, link);
        if (partner == 0xffffffffu || partner >= LIBERA_CONST(SpawnTotal)) continue;
        uint j = partner % capacity;
        if (LIBERA_LOAD(Particles, j).seedAlive.y == 0u || LiberaConstraintWord(j, LIBERA_CONST(IdOffset)) != partner + 1u)
        {
            // The partner died (or its slot holds another particle): the link never binds another particle.
            LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + link, asuint(-2.0));
            continue;
        }
        if (rest < -0.5)
        {
            float captured = length(updated - LIBERA_LOAD(Particles, j).positionAge.xyz);
            if (!isfinite(captured)) continue;
            rest = captured;
            LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + link, asuint(rest));
        }
        linked = true;
        if (!solving) continue;
        float3 d = xi - LiberaConstraintSource(j);
        float len = length(d);
        if (LIBERA_CONST(BreakStretch) > 0.0 && len > rest * LIBERA_CONST(BreakStretch))
        {
            LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + link, asuint(-2.0));
            continue;
        }
        if (!(len > 0.0)) continue;
        float alpha = (link >= 4u ? LIBERA_CONST(BendCompliance) : LIBERA_CONST(Compliance)) * inverseH2;
        float denominator = wi + LiberaConstraintInvMass(j) + alpha;
        if (!(denominator > 0.0)) continue;
        float lambda = multipliers[link];
        float dlambda = omega * (-(len - rest) - alpha * lambda) / denominator;
        if (!isfinite(dlambda)) continue;
        multipliers[link] = lambda + dlambda;
        sum += d * (wi * dlambda / len);
    }
    LIBERA_STORE(Positions, LiberaConstraintRow(2u, i), float4(multipliers[0], multipliers[1], multipliers[2], multipliers[3]));
    LIBERA_STORE(Positions, LiberaConstraintRow(3u, i), float4(multipliers[4], multipliers[5], multipliers[6], multipliers[7]));
    if (passIndex == 0u)
    {
        float3 x0 = LiberaConstraintStepStart(i);
        startRow = float4(LiberaConstraintFinite(x0) ? x0 : xi, linked ? 1.0 : 0.0);
    }
    // A non-finite correction is dropped for this pass.
    float3 result = xi + sum;
    if (!LiberaConstraintFinite(result)) result = xi;
    bool advance = lastIteration && !lastPass;
    if (advance)
    {
        // The next substep: velocity from this substep's motion, then predict again.
        float3 predicted = result + (result - startRow.xyz);
        startRow = float4(result, startRow.w);
        if (LiberaConstraintFinite(predicted)) result = predicted;
    }
    if (passIndex == 0u || advance) LIBERA_STORE(Positions, LiberaConstraintRow(4u, i), startRow);
    LIBERA_STORE(Positions, targetIndex, float4(result, 1.0));
}

// After the last Solve (Pass = passes run), for a particle with a live link this step only: the solved position
// and the last substep's velocity, v = (x - x_substep_start) / SubstepTime * (1 - Damping). A non-finite solved
// position drops the step's corrections (the Update position stays, v = (x - x0) / dt * (1 - Damping)).
// Particles without a live link (unlinked, all links broken or partners gone) keep their Update position and
// velocity, like particles of a system without constraints.
void FinishMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint i = id.x;
    uint passIndex = LIBERA_CONST(Pass);
    if (i >= capacity || passIndex == 0u || !LiberaConstraintSolving()) return;
    LiberaConstraintParticle p = LIBERA_LOAD(Particles, i);
    if (p.seedAlive.y == 0u || LiberaConstraintWord(i, LIBERA_CONST(IdOffset)) == 0u) return;
    float4 startRow = LIBERA_LOAD(Positions, LiberaConstraintRow(4u, i));
    if (!(startRow.w > 0.5)) return;
    float3 x = LIBERA_LOAD(Positions, LiberaConstraintRow((passIndex - 1u) & 1u, i)).xyz;
    float3 start = startRow.xyz;
    float time = LIBERA_CONST(SubstepTime);
    if (!LiberaConstraintFinite(x))
    {
        x = p.positionAge.xyz;
        start = LiberaConstraintStepStart(i);
        time = LIBERA_CONST(DeltaTime);
    }
    if (time > 0.0 && LiberaConstraintFinite(start))
    {
        float3 velocity = (x - start) * ((1.0 - saturate(LIBERA_CONST(Damping))) / time);
        if (LiberaConstraintFinite(velocity)) p.velocityLifetime.xyz = velocity;
    }
    p.positionAge.xyz = x;
    LIBERA_STORE(Particles, i, p);
}
