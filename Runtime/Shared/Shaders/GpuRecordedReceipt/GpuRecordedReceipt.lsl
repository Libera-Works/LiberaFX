// Actual-adapter prepare -> real simulation -> seal -> candidate-local finalize.
// FrameSelector is not a global active selector and does not publish on the CPU.
// Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaReceiptParticle
{
    uint4 a;
    uint4 b;
    uint4 c;
    uint4 d;
    uint4 e;
};

LIBERA_DECLARATIONS

bool LiberaReceiptIdLe(uint2 a, uint2 b)
{
    return a.y < b.y || (a.y == b.y && a.x <= b.x);
}

bool LiberaReceiptIdEqual(uint2 a, uint2 b)
{
    return a.x == b.x && a.y == b.y;
}

void LiberaReceiptFail()
{
    LIBERA_ATOMIC_OR(Receipt, 0u, 2u);
}

// Element counts are lower bounds: Unreal's buffer pool may round a buffer up (64 KiB pages).
bool LiberaReceiptShapes()
{
    uint capacity = LIBERA_CONST(Capacity);
    return LIBERA_COUNT(SourceParticles) >= capacity && LIBERA_COUNT(CandidateParticles) >= capacity &&
        LIBERA_COUNT(CandidateIds) >= capacity && LIBERA_COUNT(ExpectedBirths) >= capacity &&
        LIBERA_COUNT(ExecutionTrace) >= (capacity + 1u) * 2u && LIBERA_COUNT(SourceReceipt) >= 9u &&
        LIBERA_COUNT(SourceIds) >= (LIBERA_CONST(Bootstrap) != 0u ? 1u : capacity);
}

uint LiberaReceiptNextSelector(uint selector)
{
    return (((selector >> 1u) + 1u) << 1u) | ((selector & 1u) ^ 1u);
}

// The next identity after last; false when the identity space is exhausted.
bool LiberaReceiptAdvance(inout uint2 last)
{
    if (last.x == 0xffffffffu && last.y == 0x7fffffffu) return false;
    last.x += 1u;
    if (last.x == 0u) last.y += 1u;
    return true;
}

LIBERA_KERNELS

void SealMain(uint3 id)
{
    if (LIBERA_COUNT(Receipt) < 9u || LIBERA_COUNT(FrameSelector) < 1u) return;
    // Frozen candidates are immutable. Replays must not damage their receipt.
    if (LIBERA_LOAD(FrameSelector, 0u) != 0u) return;
    uint capacity = LIBERA_CONST(Capacity);
    uint start = LIBERA_CONST(SpawnStart);
    uint count = LIBERA_CONST(SpawnCount);
    uint bootstrap = LIBERA_CONST(Bootstrap);
    uint selector = LIBERA_CONST(SourceSelector);
    uint phase = LIBERA_CONST(Phase);
    uint2 scope = LIBERA_CONST(Scope);
    uint2 nonce = LIBERA_CONST(Nonce);
    if (id.x != 0u || id.y != 0u || id.z != 0u) { if (phase != 2u) LiberaReceiptFail(); return; }
    if (capacity == 0u || capacity > 1000000u || start >= capacity || count > capacity ||
        LIBERA_CONST(ExpectedPasses) == 0u || (scope.x | scope.y) == 0u || (nonce.x | nonce.y) == 0u ||
        (selector >> 1u) == 0u || (selector >> 1u) == 0x7fffffffu ||
        (bootstrap != 0u && selector != 2u) || !LiberaReceiptShapes())
    {
        if (phase != 2u) LiberaReceiptFail();
        return;
    }
    bool sameFrame = LIBERA_LOAD(Receipt, 1u) == scope.x && LIBERA_LOAD(Receipt, 2u) == scope.y &&
        LIBERA_LOAD(Receipt, 6u) == selector && LIBERA_LOAD(Receipt, 7u) == nonce.x && LIBERA_LOAD(Receipt, 8u) == nonce.y;
    if (phase == 2u)
    {
        // Descriptor-local target only: never revoke the previously selected draw before the CPU
        // has acknowledged the whole frame. The receipt is not altered.
        if (LIBERA_LOAD(Receipt, 0u) != 1u || !sameFrame) return;
        DeviceMemoryBarrier();
        LIBERA_ATOMIC_COMPARE_EXCHANGE(FrameSelector, 0u, 0u, LiberaReceiptNextSelector(selector));
        return;
    }
    if (phase == 0u)
    {
        if (LIBERA_ATOMIC_COMPARE_EXCHANGE(Receipt, 0u, 0u, 4u) != 0u) { LiberaReceiptFail(); return; }
        uint2 last = uint2(0u, 0u);
        if (bootstrap == 0u)
        {
            uint parent = LIBERA_LOAD(SourceReceipt, 6u);
            uint2 parentNonce = uint2(LIBERA_LOAD(SourceReceipt, 7u), LIBERA_LOAD(SourceReceipt, 8u));
            if (LIBERA_LOAD(SourceReceipt, 0u) != 1u || LIBERA_LOAD(SourceReceipt, 1u) != scope.x || LIBERA_LOAD(SourceReceipt, 2u) != scope.y ||
                (parent >> 1u) == 0u || LiberaReceiptNextSelector(parent) != selector || (parentNonce.x | parentNonce.y) == 0u ||
                !LiberaReceiptIdEqual(parentNonce, LIBERA_CONST(SourceNonce)) || LiberaReceiptIdEqual(parentNonce, nonce))
            {
                LiberaReceiptFail(); return;
            }
            last = uint2(LIBERA_LOAD(SourceReceipt, 3u), LIBERA_LOAD(SourceReceipt, 4u));
        }
        if (last.y > 0x7fffffffu) { LiberaReceiptFail(); return; }
        for (uint i = 0u; i < capacity; ++i)
        {
            uint alive = LIBERA_LOAD(SourceParticles, i).e.y;
            uint2 identity = uint2(0u, 0u);
            if (bootstrap == 0u) identity = LIBERA_LOAD(SourceIds, i);
            // Legacy live particles have no stable identity: never invent one.
            if (alive > 1u || (bootstrap != 0u && alive != 0u) || !LiberaReceiptIdLe(identity, last) ||
                (alive != 0u && (identity.x | identity.y) == 0u))
            {
                LiberaReceiptFail(); return;
            }
            LIBERA_STORE(CandidateIds, i, identity);
            LIBERA_STORE(ExpectedBirths, i, 0u);
        }
        uint births = 0u;
        for (uint j = 0u; j < count; ++j)
        {
            uint i = (start + j) % capacity;
            if (LIBERA_LOAD(SourceParticles, i).e.y != 0u) continue;
            if (!LiberaReceiptAdvance(last)) { LiberaReceiptFail(); return; }
            LIBERA_STORE(CandidateIds, i, last);
            LIBERA_STORE(ExpectedBirths, i, 1u);
            births += 1u;
        }
        LIBERA_STORE(Receipt, 1u, scope.x);
        LIBERA_STORE(Receipt, 2u, scope.y);
        LIBERA_STORE(Receipt, 3u, last.x);
        LIBERA_STORE(Receipt, 4u, last.y);
        LIBERA_STORE(Receipt, 5u, births);
        LIBERA_STORE(Receipt, 6u, selector);
        LIBERA_STORE(Receipt, 7u, nonce.x);
        LIBERA_STORE(Receipt, 8u, nonce.y);
        DeviceMemoryBarrier();
        if (LIBERA_ATOMIC_COMPARE_EXCHANGE(Receipt, 0u, 4u, 8u) != 4u) LiberaReceiptFail();
        return;
    }
    uint2 traceEnd = uint2(LIBERA_LOAD(ExecutionTrace, capacity * 2u), LIBERA_LOAD(ExecutionTrace, capacity * 2u + 1u));
    if (phase != 1u || LIBERA_LOAD(Receipt, 0u) != 8u || !sameFrame || traceEnd.x != 0u || traceEnd.y != 0u)
    {
        LiberaReceiptFail(); return;
    }
    uint births = 0u;
    uint2 last = uint2(LIBERA_LOAD(Receipt, 3u), LIBERA_LOAD(Receipt, 4u));
    for (uint i = 0u; i < capacity; ++i)
    {
        uint2 trace = uint2(LIBERA_LOAD(ExecutionTrace, i * 2u), LIBERA_LOAD(ExecutionTrace, i * 2u + 1u));
        uint planned = LIBERA_LOAD(ExpectedBirths, i);
        uint2 identity = LIBERA_LOAD(CandidateIds, i);
        uint alive = LIBERA_LOAD(CandidateParticles, i).e.y;
        uint sourceAlive = LIBERA_LOAD(SourceParticles, i).e.y;
        uint expected = ((i + capacity - start) % capacity < count && sourceAlive == 0u) ? 1u : 0u;
        uint2 inherited = uint2(0u, 0u);
        if (bootstrap == 0u) inherited = LIBERA_LOAD(SourceIds, i);
        if (planned > 1u || trace.x != LIBERA_CONST(ExpectedPasses) || trace.y != planned ||
            sourceAlive > 1u || (bootstrap != 0u && sourceAlive != 0u) ||
            planned != expected || (planned == 0u && !LiberaReceiptIdEqual(identity, inherited)) ||
            alive > 1u || !LiberaReceiptIdLe(identity, last) || (alive != 0u && (identity.x | identity.y) == 0u))
        {
            LiberaReceiptFail(); return;
        }
        births += planned; // Includes births killed by the real Spawn/Update.
    }
    if (births != LIBERA_LOAD(Receipt, 5u)) { LiberaReceiptFail(); return; }
    uint2 next = uint2(0u, 0u);
    if (bootstrap == 0u)
    {
        if (LIBERA_LOAD(SourceReceipt, 0u) != 1u) { LiberaReceiptFail(); return; }
        next = uint2(LIBERA_LOAD(SourceReceipt, 3u), LIBERA_LOAD(SourceReceipt, 4u));
    }
    for (uint j = 0u; j < count; ++j)
    {
        uint i = (start + j) % capacity;
        if (LIBERA_LOAD(ExpectedBirths, i) == 0u) continue;
        if (!LiberaReceiptAdvance(next) || !LiberaReceiptIdEqual(LIBERA_LOAD(CandidateIds, i), next)) { LiberaReceiptFail(); return; }
    }
    if (!LiberaReceiptIdEqual(next, last)) { LiberaReceiptFail(); return; }
    DeviceMemoryBarrier();
    if (LIBERA_ATOMIC_COMPARE_EXCHANGE(Receipt, 0u, 8u, 1u) != 8u) LiberaReceiptFail();
}
