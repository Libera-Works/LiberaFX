// GPU constraint solver kernels (#108, #193 stage C): Begin, Solve (one Jacobi XPBD iteration with accumulated
// Lagrange multipliers; substeps re-predict positions), Finish, and the link kernels Reset, Gather and Link that turn
// the link topologies into each particle's link slots. A step (#469): Begin, the links of the first Constraint, Update,
// Solve, Finish; then for each further Constraint its links, Solve and Finish. A Constraint has link words of its own.
// The C# twin in Converter/Gpu.Tests/ConstraintTests.cs runs the same steps. Portable Libera shader source.
LIBERA_DECLARATIONS

bool LiberaConstraintFinite(float3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

// A word of the particle's named attributes, counted from the start of the particle.
uint LiberaConstraintWord(uint slot, uint offset)
{
    return LiberaParticleNamedGet(LIBERA_LOAD_ROW(Particles, slot, offset / 4u), offset % 4u, 2u).x;
}

// Only the thread of the slot writes its words, so the other lanes of the row keep their values, also for a thread that reads them.
void LiberaConstraintStoreWord(uint slot, uint offset, uint value)
{
    LIBERA_STORE_ROW(Particles, slot, offset / 4u,
        LiberaParticleNamedSet(LIBERA_LOAD_ROW(Particles, slot, offset / 4u), offset % 4u, 2u, uint4(value, 0u, 0u, 0u)));
}

// InvMass of a particle, as the CPU solver reads it: a finite value above 0 moves it; 0, a negative or a
// non-finite value pins it (0).
float LiberaConstraintInvMass(uint slot)
{
    float w = asfloat(LiberaConstraintWord(slot, LIBERA_CONST(InvMassOffset)));
    return isfinite(w) && w > 0.0 ? w : 0.0;
}

// RestScale of a particle, as the CPU reads it (ConstraintCore::restScaleOf): 1 without the attribute or when it is not
// finite, as unwritten; a negative value counts as 0.
float LiberaConstraintRestScale(uint slot)
{
    if (LIBERA_CONST(RestScaleOffset) == 0xffffffffu) return 1.0;
    float s = asfloat(LiberaConstraintWord(slot, LIBERA_CONST(RestScaleOffset)));
    return isfinite(s) ? max(s, 0.0) : 1.0;
}

// The step solves only with a finite step time above 0 (else links still bind and capture their rest).
bool LiberaConstraintSolving()
{
    float dt = LIBERA_CONST(DeltaTime);
    float h = LIBERA_CONST(SubstepTime);
    return isfinite(dt) && dt > 0.0 && isfinite(h) && h > 0.0;
}

bool LiberaConstraintAlive(uint slot)
{
    return LiberaParticleGetAlive(LIBERA_LOAD(Particles, slot));
}

// Whether slot `slot` holds the live particle with spawn id + 1 = `idPlusOne`.
bool LiberaConstraintHolds(uint slot, uint idPlusOne)
{
    return LiberaConstraintAlive(slot) && LiberaConstraintWord(slot, LIBERA_CONST(IdOffset)) == idPlusOne;
}

// The first word of a slot's gathered row in Links (count, then 8 entries).
uint LiberaConstraintLinkRow(uint slot)
{
    return 4u + slot * 9u;
}

// The most live links any particle has this step (Link sets bit d of Links[0]); at least 1.
float LiberaConstraintMaxDegree()
{
    uint bits = LIBERA_LOAD(Links, 0u);
    float degree = 1.0;
    LIBERA_UNROLL for (uint d = 2u; d <= 8u; ++d)
        if ((bits & (1u << d)) != 0u) degree = float(d);
    return degree;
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
    float3 updated = LiberaParticleGetPosition(LIBERA_LOAD(Particles, slot));
    if (LiberaConstraintWord(slot, LIBERA_CONST(IdOffset)) == 0u) return updated;
    float3 start = LiberaConstraintStepStart(slot);
    if (!LiberaConstraintFinite(start)) return updated;
    return start + (updated - start) / float(max(LIBERA_CONST(Substeps), 1u));
}

// Appends one gathered entry to a slot's row (entries past 8 are dropped; the count keeps growing).
void LiberaConstraintAppend(uint slot, uint entry)
{
    uint row = LiberaConstraintLinkRow(slot);
    uint index = LIBERA_ATOMIC_ADD(Links, row, 1u);
    if (index < 8u) LIBERA_STORE(Links, row + 1u + index, entry);
}

// The unit direction of a, or straight up when a is (nearly) zero.
float3 LiberaConstraintDirection(float3 a)
{
    float size = length(a);
    return size > 1e-6 ? a * (1.0 / size) : float3(0.0, 1.0, 0.0);
}

// Where a point meets Constraint Shape `shape`: xyz the normal away from the solid side, w the distance from the surface
// along it. The steps of the Collide nodes (Core collideContact, GpuCollideLowering.cs). While Solve runs, TopologyPoints
// holds two vectors a shape: center xyz with the kind in w (0 Plane, 1 Sphere, 2 Box; + 4 inside), then the size xyz.
float4 LiberaConstraintContact(uint shape, float3 position)
{
    float4 first = LIBERA_LOAD(TopologyPoints, shape * 2u);
    float3 size = LIBERA_LOAD(TopologyPoints, shape * 2u + 1u).xyz;
    uint kind = uint(first.w);
    bool inside = (kind & 4u) != 0u;
    kind = kind & 3u;
    float3 local = position - first.xyz;
    if (kind == 0u)
    {
        float3 up = LiberaConstraintDirection(size);
        return float4(up, dot(local, up));
    }
    if (kind == 1u)
    {
        float3 away = LiberaConstraintDirection(local);
        float reach = length(local);
        return inside ? float4(away * -1.0, size.x - reach) : float4(away, reach - size.x);
    }
    // The nearest face: x before y before z where they are as near.
    float3 room = float3(size.x - abs(local.x), size.y - abs(local.y), size.z - abs(local.z));
    float least = min(room.x, min(room.y, room.z));
    float3 face = float3(0.0, 0.0, local.z < 0.0 ? -1.0 : 1.0);
    if (!(least < room.x)) face = float3(local.x < 0.0 ? -1.0 : 1.0, 0.0, 0.0);
    else if (!(least < room.y)) face = float3(0.0, local.y < 0.0 ? -1.0 : 1.0, 0.0);
    if (inside) return float4(face * -1.0, least);
    float3 outside = float3(local.x - max(min(local.x, size.x), -size.x), local.y - max(min(local.y, size.y), -size.y),
        local.z - max(min(local.z, size.z), -size.z));
    float gap = length(outside);
    return gap > 1e-6 ? float4(outside * (1.0 / gap), gap) : float4(face, -least);
}

// x pushed out of every shape, in their order (the last one wins where two disagree).
float3 LiberaConstraintPushOut(float3 x)
{
    float radius = LIBERA_CONST(CollideRadius);
    LIBERA_LOOP for (uint shape = 0u; shape < LIBERA_CONST(ShapeCount); ++shape)
    {
        float4 contact = LiberaConstraintContact(shape, x);
        if (contact.w < radius) x += contact.xyz * (radius - contact.w);
    }
    return x;
}

// Takes the Friction share of the sliding part of the motion start -> x from a point that rests on a shape (within 0.1 mm of
// its surface; the last one it touches).
float3 LiberaConstraintRub(float3 start, float3 x)
{
    bool touching = false;
    float3 normal = float3(0.0, 1.0, 0.0);
    LIBERA_LOOP for (uint shape = 0u; shape < LIBERA_CONST(ShapeCount); ++shape)
    {
        float4 contact = LiberaConstraintContact(shape, x);
        if (contact.w < LIBERA_CONST(CollideRadius) + 1e-4)
        {
            touching = true;
            normal = contact.xyz;
        }
    }
    if (!touching) return x;
    float3 moved = x - start;
    return LiberaConstraintPushOut(x - (moved - normal * dot(moved, normal)) * LIBERA_CONST(CollideFriction));
}

// Broken links as Event Points: the end with the lower spawn id (slot i) writes the link it just broke to slot j into its
// first free copy of this frame. The fields of the copy, as GpuPointSetParticles reads them: Position the link's middle,
// Velocity its direction to the other end, Age the stretch, Size.x the rest length, Lifetime and Rotation the two spawn
// numbers (from 1, as the CPU's particle ids).
void LiberaConstraintRecordBreak(uint i, uint j, uint idI, uint idJ, float3 xi, float3 d, float len, float rest)
{
    uint first = LIBERA_CONST(BreakEvents) + i * 8u;
    uint target = 8u;
    LIBERA_LOOP for (uint copy = 0u; copy < 8u; ++copy)
        if (target == 8u && !LiberaParticleGetAlive(LIBERA_LOAD(Events, first + copy))) target = copy;
    if (target == 8u) return;
    LiberaParticle a = LIBERA_LOAD(Particles, i);
    LiberaParticle b = LIBERA_LOAD(Particles, j);
    LiberaParticle p = LiberaParticleEmpty();
    LiberaParticleSetPosition(p, xi - d * 0.5);
    LiberaParticleSetVelocity(p, d * (-1.0 / len));
    LiberaParticleSetColor(p, (LiberaParticleGetColor(a) + LiberaParticleGetColor(b)) * 0.5);
    LiberaParticleSetSize(p, float2(rest, 0.0));
    LiberaParticleSetAge(p, rest > 0.0 ? len / rest - 1.0 : 0.0);
    LiberaParticleSetLifetime(p, float(idI));
    LiberaParticleSetRotation(p, float(idJ));
    LiberaParticleSetSeed(p, LiberaParticleGetSeed(a) * 1664525u + LiberaParticleGetSeed(b));
    LiberaParticleSetAlive(p, true);
    LIBERA_STORE(Events, first + target, p);
}

LIBERA_KERNELS

// Before Update: a live particle not bound yet (named attributes zeroed by Spawn) takes the spawn id of its
// slot's latest spawn (the newest id <= SpawnTotal - 1 that is congruent to the slot; its link words are 0, no links);
// every live bound particle stores its step-start position.
void BeginMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint i = id.x;
    if (i >= capacity) return;
    LiberaParticle p = LIBERA_LOAD(Particles, i);
    if (!LiberaParticleGetAlive(p)) return;
    if (LiberaConstraintWord(i, LIBERA_CONST(IdOffset)) == 0u)
    {
        uint total = LIBERA_CONST(SpawnTotal);
        if (total == 0u || i > total - 1u) return;
        uint k = total - 1u - ((total - 1u - i) % capacity);
        LiberaConstraintStoreWord(i, LIBERA_CONST(IdOffset), k + 1u);
    }
    LiberaConstraintStoreWord(i, LIBERA_CONST(PrevOffset), asuint(LiberaParticleGetPosition(p).x));
    LiberaConstraintStoreWord(i, LIBERA_CONST(PrevOffset) + 1u, asuint(LiberaParticleGetPosition(p).y));
    LiberaConstraintStoreWord(i, LIBERA_CONST(PrevOffset) + 2u, asuint(LiberaParticleGetPosition(p).z));
}

// One Jacobi iteration of XPBD: every live link (i, j) with rest r (the captured rest x the mean RestScale of both
// ends), d = x_i - x_j, C = |d| - r and alpha~ = compliance / h^2 updates its multiplier and moves i:
//   dlambda = omega * (-C - alpha~ * lambda) / (w_i + w_j + alpha~),  lambda += dlambda,  dx_i = w_i * dlambda * d / |d|.
// Both ends see the same positions, weights and lambda, so each keeps its own copy of the link's lambda.
// omega = Relaxation / (the most live links a particle of the system has) keeps the Jacobi sum from overshooting; it
// changes only how fast an iteration converges, not the solution (C + alpha~ * lambda = 0). Multipliers restart at
// each substep. Positions update only in the other half (order-independent).
// Link slots, as on CPU (LbCpuParticleConstraints.cpp): a slot whose partner no longer holds its slot is skipped (Link
// drops it in the next step); a link of two older particles captures its rest length here, where this Constraint starts from
// (after Update, or where the Constraint above left them; both ends capture the same value), one of a new particle in Link. A link breaks for good when stretched past
// rest * BreakStretch (both ends see the same positions, so both break it in the same pass). The Constraint Shapes hold
// every linked particle that can move inside the same pass, after the links; Collide friction acts once a substep, after
// its last iteration. Pass 0 records in row 4's w whether the particle has a
// live link this step; Finish solves only those particles. Without a step time above 0 the links only capture.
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
    if (!LiberaConstraintAlive(i) || boundId == 0u)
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
    float3 updated = LiberaParticleGetPosition(LIBERA_LOAD(Particles, i));
    float wi = LiberaConstraintInvMass(i);
    float scaleI = LiberaConstraintRestScale(i);
    float h = LIBERA_CONST(SubstepTime);
    float inverseH2 = h > 0.0 ? 1.0 / (h * h) : 0.0;
    float omega = LIBERA_CONST(Relaxation) / LiberaConstraintMaxDegree();
    float3 sum = float3(0.0, 0.0, 0.0);
    bool linked = false;
    LIBERA_LOOP for (uint link = 0u; link < 8u; ++link)
    {
        uint word = LiberaConstraintWord(i, LIBERA_CONST(LinkOffset) + link);
        if (word == 0u) continue;
        float rest = asfloat(LiberaConstraintWord(i, LIBERA_CONST(RestOffset) + link));
        if (rest < -1.5) continue;
        uint partner = (word & 2147483647u) - 1u;
        uint j = partner % capacity;
        // The partner died in Update: Link drops the slot in the next step.
        if (!LiberaConstraintHolds(j, partner + 1u)) continue;
        if (rest < -0.5)
        {
            float captured = length(updated - LiberaParticleGetPosition(LIBERA_LOAD(Particles, j)));
            if (!isfinite(captured)) continue;
            rest = captured;
            LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + link, asuint(rest));
        }
        linked = true;
        if (!solving) continue;
        float3 d = xi - LiberaConstraintSource(j);
        float len = length(d);
        float scaled = rest * 0.5 * (scaleI + LiberaConstraintRestScale(j));
        if (LIBERA_CONST(BreakStretch) > 0.0 && len > scaled * LIBERA_CONST(BreakStretch))
        {
            LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + link, asuint(-2.0));
            if (LIBERA_CONST(BreakEvents) != 0u && boundId < partner + 1u)
                LiberaConstraintRecordBreak(i, j, boundId, partner + 1u, xi, d, len, scaled);
            continue;
        }
        if (!(len > 0.0)) continue;
        float alpha = ((word >> 31) != 0u ? LIBERA_CONST(BendCompliance) : LIBERA_CONST(Compliance)) * inverseH2;
        float denominator = wi + LiberaConstraintInvMass(j) + alpha;
        if (!(denominator > 0.0)) continue;
        float lambda = multipliers[link];
        float dlambda = omega * (-(len - scaled) - alpha * lambda) / denominator;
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
    else if (solving && linked && wi > 0.0)
    {
        // The shapes hold the particle inside the pass (pins never move).
        if (LIBERA_CONST(ShapeCount) != 0u)
        {
            result = LiberaConstraintPushOut(result);
            if (lastIteration && LIBERA_CONST(CollideFriction) > 0.0) result = LiberaConstraintRub(startRow.xyz, result);
            if (!LiberaConstraintFinite(result)) result = xi;
        }
    }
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
// velocity, like particles of a system without constraints. Tension (when the program has it, in a step that solves):
// the largest |length / rest - 1| over the particle's live links after the solve, 0 without one; the largest of all Constraints
// (Further: a Constraint above has written it in this step).
void FinishMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint i = id.x;
    uint passIndex = LIBERA_CONST(Pass);
    if (i >= capacity) return;
    LiberaParticle p = LIBERA_LOAD(Particles, i);
    if (!LiberaParticleGetAlive(p) || LiberaConstraintWord(i, LIBERA_CONST(IdOffset)) == 0u) return;
    if (passIndex == 0u || !LiberaConstraintSolving()) return;
    bool tension = LIBERA_CONST(TensionOffset) != 0xffffffffu;
    if (tension && LIBERA_CONST(Further) == 0u) LiberaConstraintStoreWord(i, LIBERA_CONST(TensionOffset), asuint(0.0));
    float4 startRow = LIBERA_LOAD(Positions, LiberaConstraintRow(4u, i));
    if (!(startRow.w > 0.5)) return;
    uint last = (passIndex - 1u) & 1u;
    float3 x = LIBERA_LOAD(Positions, LiberaConstraintRow(last, i)).xyz;
    float3 start = startRow.xyz;
    float time = LIBERA_CONST(SubstepTime);
    bool solved = LiberaConstraintFinite(x);
    if (!solved)
    {
        x = LiberaParticleGetPosition(p);
        start = LiberaConstraintStepStart(i);
        time = LIBERA_CONST(DeltaTime);
    }
    if (time > 0.0 && LiberaConstraintFinite(start))
    {
        float3 velocity = (x - start) * ((1.0 - saturate(LIBERA_CONST(Damping))) / time);
        if (LiberaConstraintFinite(velocity)) LiberaParticleSetVelocity(p, velocity);
    }
    LiberaParticleSetPosition(p, x);
    LIBERA_STORE(Particles, i, p);
    if (!tension) return;
    float most = asfloat(LiberaConstraintWord(i, LIBERA_CONST(TensionOffset)));
    float scaleI = LiberaConstraintRestScale(i);
    LIBERA_LOOP for (uint link = 0u; link < 8u; ++link)
    {
        uint word = LiberaConstraintWord(i, LIBERA_CONST(LinkOffset) + link);
        float rest = asfloat(LiberaConstraintWord(i, LIBERA_CONST(RestOffset) + link));
        if (word == 0u || !(rest > 0.0)) continue;
        uint partner = (word & 2147483647u) - 1u;
        uint j = partner % capacity;
        if (!LiberaConstraintHolds(j, partner + 1u)) continue;
        float3 other = LIBERA_LOAD(Positions, LiberaConstraintRow(last, j)).xyz;
        float stretch = abs(length(x - other) / (rest * 0.5 * (scaleI + LiberaConstraintRestScale(j))) - 1.0);
        if (isfinite(stretch)) most = max(most, stretch);
    }
    LiberaConstraintStoreWord(i, LIBERA_CONST(TensionOffset), asuint(most));
}

// After the topologies of a Constraint are built, before Gather: empties every slot's gathered row and the degree bits.
void ResetMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    if (i == 0u) LIBERA_STORE(Links, 0u, 0u);
    LIBERA_STORE(Links, LiberaConstraintLinkRow(i), 0u);
}

// One thread per segment of one link topology draw (built with the identify bit, so lane y of a point's third vector
// is its source slot): both ends gather the other's slot with the draw's class.
void GatherMain(uint3 id)
{
    uint s = id.x;
    uint segments = min(LIBERA_LOAD(TopologyCounters, 1u), LIBERA_CONST(SegmentCapacity));
    if (s >= segments) return;
    uint first = LIBERA_LOAD(TopologySegments, s);
    if (first == 0xffffffffu) return;
    first = first & 2147483647u;
    if (first + 1u >= LIBERA_CONST(PointCapacity)) return;
    float sa = LIBERA_LOAD(TopologyPoints, first * 3u + 2u).y;
    float sb = LIBERA_LOAD(TopologyPoints, (first + 1u) * 3u + 2u).y;
    if (!(sa >= 0.0) || !(sb >= 0.0)) return;
    uint a = uint(sa);
    uint b = uint(sb);
    uint capacity = LIBERA_CONST(Capacity);
    if (a == b || a >= capacity || b >= capacity) return;
    uint bend = LIBERA_CONST(LinkClass) != 0u ? 2147483648u : 0u;
    LiberaConstraintAppend(a, b | bend);
    LiberaConstraintAppend(b, a | bend);
}

// After Gather: each live bound particle merges the links gathered this step with its link slots, as the CPU link
// table does: a link the topology gives keeps its rest length and broken state (or waits to capture a rest); a link
// it no longer gives is forgotten unless broken; a broken link stays while both ends live; a link whose partner is
// gone is dropped. A pair given as Stretch and Bend is Stretch. At most 8 links, the lowest partner spawn ids first,
// stored in partner order. A link of a particle born in this step (from id + 1 = FirstNew on) rests at the distance of the birth
// places, before the particle moves. Sets bit (live links) of Links[0] for the relaxation.
void LinkMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint i = id.x;
    if (i >= capacity || !LiberaConstraintAlive(i)) return;
    uint boundId = LiberaConstraintWord(i, LIBERA_CONST(IdOffset));
    if (boundId == 0u) return;
    uint row = LiberaConstraintLinkRow(i);
    uint gathered = min(LIBERA_LOAD(Links, row), 8u);
    uint fresh[8];
    uint freshBend[8];
    uint freshCount = 0u;
    LIBERA_LOOP for (uint e = 0u; e < 8u; ++e)
    {
        fresh[e] = 0u;
        freshBend[e] = 1u;
        if (e >= gathered) continue;
        uint entry = LIBERA_LOAD(Links, row + 1u + e);
        uint slot = entry & 2147483647u;
        if (slot >= capacity || slot == i || !LiberaConstraintAlive(slot)) continue;
        uint partner = LiberaConstraintWord(slot, LIBERA_CONST(IdOffset));
        if (partner == 0u) continue;
        fresh[freshCount] = partner;
        freshBend[freshCount] = entry >> 31;
        freshCount += 1u;
    }
    uint oldWord[8];
    float oldRest[8];
    LIBERA_LOOP for (uint k = 0u; k < 8u; ++k)
    {
        oldWord[k] = LiberaConstraintWord(i, LIBERA_CONST(LinkOffset) + k);
        oldRest[k] = asfloat(LiberaConstraintWord(i, LIBERA_CONST(RestOffset) + k));
        // A broken link is kept only while its partner lives.
        uint partner = oldWord[k] & 2147483647u;
        if (oldWord[k] != 0u && oldRest[k] < -1.5 && !LiberaConstraintHolds((partner - 1u) % capacity, partner)) oldWord[k] = 0u;
    }
    uint previous = 0u;
    uint degree = 0u;
    LIBERA_LOOP for (uint pick = 0u; pick < 8u; ++pick)
    {
        uint best = 0xffffffffu;
        LIBERA_LOOP for (uint a = 0u; a < 8u; ++a)
            if (a < freshCount && fresh[a] > previous && fresh[a] < best) best = fresh[a];
        LIBERA_LOOP for (uint b = 0u; b < 8u; ++b)
        {
            uint kept = oldWord[b] & 2147483647u;
            if (oldWord[b] != 0u && oldRest[b] < -1.5 && kept > previous && kept < best) best = kept;
        }
        uint word = 0u;
        float rest = -1.0;
        if (best != 0xffffffffu)
        {
            bool given = false;
            uint bend = 1u;
            LIBERA_LOOP for (uint c = 0u; c < 8u; ++c)
                if (c < freshCount && fresh[c] == best)
                {
                    given = true;
                    bend = min(bend, freshBend[c]);
                }
            LIBERA_LOOP for (uint m = 0u; m < 8u; ++m)
                if (oldWord[m] != 0u && (oldWord[m] & 2147483647u) == best)
                {
                    rest = oldRest[m];
                    if (!given) bend = oldWord[m] >> 31;
                }
            word = best | (bend << 31);
            if (rest < -0.5 && rest > -1.5 && max(best, boundId) >= LIBERA_CONST(FirstNew))
            {
                float born = length(LiberaConstraintStepStart(i) - LiberaConstraintStepStart((best - 1u) % capacity));
                if (isfinite(born)) rest = born;
            }
            if (rest > -1.5) degree += 1u;
            previous = best;
        }
        LiberaConstraintStoreWord(i, LIBERA_CONST(LinkOffset) + pick, word);
        LiberaConstraintStoreWord(i, LIBERA_CONST(RestOffset) + pick, asuint(rest));
    }
    if (degree > 0u) LIBERA_ATOMIC_OR(Links, 0u, 1u << degree);
}
