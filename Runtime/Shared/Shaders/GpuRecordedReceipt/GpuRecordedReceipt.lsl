// Actual-adapter prepare -> real simulation -> seal -> candidate-local finalize.
// FrameSelector is not a global active selector and does not publish on the CPU.
// Portable Libra shader source: see docs/design/shader-sdk.md.
struct LibraReceiptParticle
{
    uint4 a;
    uint4 b;
    uint4 c;
    uint4 d;
    uint4 e;
};

LIBRA_DECLARATIONS

bool LibraReceiptIdLe(uint2 a, uint2 b)
{
    return a.y < b.y || (a.y == b.y && a.x <= b.x);
}

bool LibraReceiptIdEqual(uint2 a, uint2 b)
{
    return a.x == b.x && a.y == b.y;
}

void LibraReceiptFail()
{
    LIBRA_ATOMIC_OR(Receipt, 0u, 2u);
}

// Element counts are lower bounds: Unreal's buffer pool may round a buffer up (64 KiB pages).
bool LibraReceiptShapes()
{
    uint capacity = LIBRA_CONST(Capacity);
    return LIBRA_COUNT(SourceParticles) >= capacity && LIBRA_COUNT(CandidateParticles) >= capacity &&
        LIBRA_COUNT(CandidateIds) >= capacity && LIBRA_COUNT(ExpectedBirths) >= capacity &&
        LIBRA_COUNT(ExecutionTrace) >= (capacity + 1u) * 2u && LIBRA_COUNT(SourceReceipt) >= 9u &&
        LIBRA_COUNT(SourceIds) >= (LIBRA_CONST(Bootstrap) != 0u ? 1u : capacity);
}

uint LibraReceiptNextSelector(uint selector)
{
    return (((selector >> 1u) + 1u) << 1u) | ((selector & 1u) ^ 1u);
}

// The next identity after last; false when the identity space is exhausted.
bool LibraReceiptAdvance(inout uint2 last)
{
    if (last.x == 0xffffffffu && last.y == 0x7fffffffu) return false;
    last.x += 1u;
    if (last.x == 0u) last.y += 1u;
    return true;
}

LIBRA_KERNELS

void SealMain(uint3 id)
{
    if (LIBRA_COUNT(Receipt) < 9u || LIBRA_COUNT(FrameSelector) < 1u) return;
    // Frozen candidates are immutable. Replays must not damage their receipt.
    if (LIBRA_LOAD(FrameSelector, 0u) != 0u) return;
    uint capacity = LIBRA_CONST(Capacity);
    uint start = LIBRA_CONST(SpawnStart);
    uint count = LIBRA_CONST(SpawnCount);
    uint bootstrap = LIBRA_CONST(Bootstrap);
    uint selector = LIBRA_CONST(SourceSelector);
    uint phase = LIBRA_CONST(Phase);
    uint2 scope = LIBRA_CONST(Scope);
    uint2 nonce = LIBRA_CONST(Nonce);
    if (id.x != 0u || id.y != 0u || id.z != 0u) { if (phase != 2u) LibraReceiptFail(); return; }
    if (capacity == 0u || capacity > 1000000u || start >= capacity || count > capacity ||
        LIBRA_CONST(ExpectedPasses) == 0u || (scope.x | scope.y) == 0u || (nonce.x | nonce.y) == 0u ||
        (selector >> 1u) == 0u || (selector >> 1u) == 0x7fffffffu ||
        (bootstrap != 0u && selector != 2u) || !LibraReceiptShapes())
    {
        if (phase != 2u) LibraReceiptFail();
        return;
    }
    bool sameFrame = LIBRA_LOAD(Receipt, 1u) == scope.x && LIBRA_LOAD(Receipt, 2u) == scope.y &&
        LIBRA_LOAD(Receipt, 6u) == selector && LIBRA_LOAD(Receipt, 7u) == nonce.x && LIBRA_LOAD(Receipt, 8u) == nonce.y;
    if (phase == 2u)
    {
        // Descriptor-local target only: never revoke the previously selected draw before the CPU
        // has acknowledged the whole frame. The receipt is not altered.
        if (LIBRA_LOAD(Receipt, 0u) != 1u || !sameFrame) return;
        DeviceMemoryBarrier();
        LIBRA_ATOMIC_COMPARE_EXCHANGE(FrameSelector, 0u, 0u, LibraReceiptNextSelector(selector));
        return;
    }
    if (phase == 0u)
    {
        if (LIBRA_ATOMIC_COMPARE_EXCHANGE(Receipt, 0u, 0u, 4u) != 0u) { LibraReceiptFail(); return; }
        uint2 last = uint2(0u, 0u);
        if (bootstrap == 0u)
        {
            uint parent = LIBRA_LOAD(SourceReceipt, 6u);
            uint2 parentNonce = uint2(LIBRA_LOAD(SourceReceipt, 7u), LIBRA_LOAD(SourceReceipt, 8u));
            if (LIBRA_LOAD(SourceReceipt, 0u) != 1u || LIBRA_LOAD(SourceReceipt, 1u) != scope.x || LIBRA_LOAD(SourceReceipt, 2u) != scope.y ||
                (parent >> 1u) == 0u || LibraReceiptNextSelector(parent) != selector || (parentNonce.x | parentNonce.y) == 0u ||
                !LibraReceiptIdEqual(parentNonce, LIBRA_CONST(SourceNonce)) || LibraReceiptIdEqual(parentNonce, nonce))
            {
                LibraReceiptFail(); return;
            }
            last = uint2(LIBRA_LOAD(SourceReceipt, 3u), LIBRA_LOAD(SourceReceipt, 4u));
        }
        if (last.y > 0x7fffffffu) { LibraReceiptFail(); return; }
        for (uint i = 0u; i < capacity; ++i)
        {
            uint alive = LIBRA_LOAD(SourceParticles, i).e.y;
            uint2 identity = uint2(0u, 0u);
            if (bootstrap == 0u) identity = LIBRA_LOAD(SourceIds, i);
            // Legacy live particles have no stable identity: never invent one.
            if (alive > 1u || (bootstrap != 0u && alive != 0u) || !LibraReceiptIdLe(identity, last) ||
                (alive != 0u && (identity.x | identity.y) == 0u))
            {
                LibraReceiptFail(); return;
            }
            LIBRA_STORE(CandidateIds, i, identity);
            LIBRA_STORE(ExpectedBirths, i, 0u);
        }
        uint births = 0u;
        for (uint j = 0u; j < count; ++j)
        {
            uint i = (start + j) % capacity;
            if (LIBRA_LOAD(SourceParticles, i).e.y != 0u) continue;
            if (!LibraReceiptAdvance(last)) { LibraReceiptFail(); return; }
            LIBRA_STORE(CandidateIds, i, last);
            LIBRA_STORE(ExpectedBirths, i, 1u);
            births += 1u;
        }
        LIBRA_STORE(Receipt, 1u, scope.x);
        LIBRA_STORE(Receipt, 2u, scope.y);
        LIBRA_STORE(Receipt, 3u, last.x);
        LIBRA_STORE(Receipt, 4u, last.y);
        LIBRA_STORE(Receipt, 5u, births);
        LIBRA_STORE(Receipt, 6u, selector);
        LIBRA_STORE(Receipt, 7u, nonce.x);
        LIBRA_STORE(Receipt, 8u, nonce.y);
        DeviceMemoryBarrier();
        if (LIBRA_ATOMIC_COMPARE_EXCHANGE(Receipt, 0u, 4u, 8u) != 4u) LibraReceiptFail();
        return;
    }
    uint2 traceEnd = uint2(LIBRA_LOAD(ExecutionTrace, capacity * 2u), LIBRA_LOAD(ExecutionTrace, capacity * 2u + 1u));
    if (phase != 1u || LIBRA_LOAD(Receipt, 0u) != 8u || !sameFrame || traceEnd.x != 0u || traceEnd.y != 0u)
    {
        LibraReceiptFail(); return;
    }
    uint births = 0u;
    uint2 last = uint2(LIBRA_LOAD(Receipt, 3u), LIBRA_LOAD(Receipt, 4u));
    for (uint i = 0u; i < capacity; ++i)
    {
        uint2 trace = uint2(LIBRA_LOAD(ExecutionTrace, i * 2u), LIBRA_LOAD(ExecutionTrace, i * 2u + 1u));
        uint planned = LIBRA_LOAD(ExpectedBirths, i);
        uint2 identity = LIBRA_LOAD(CandidateIds, i);
        uint alive = LIBRA_LOAD(CandidateParticles, i).e.y;
        uint sourceAlive = LIBRA_LOAD(SourceParticles, i).e.y;
        uint expected = ((i + capacity - start) % capacity < count && sourceAlive == 0u) ? 1u : 0u;
        uint2 inherited = uint2(0u, 0u);
        if (bootstrap == 0u) inherited = LIBRA_LOAD(SourceIds, i);
        if (planned > 1u || trace.x != LIBRA_CONST(ExpectedPasses) || trace.y != planned ||
            sourceAlive > 1u || (bootstrap != 0u && sourceAlive != 0u) ||
            planned != expected || (planned == 0u && !LibraReceiptIdEqual(identity, inherited)) ||
            alive > 1u || !LibraReceiptIdLe(identity, last) || (alive != 0u && (identity.x | identity.y) == 0u))
        {
            LibraReceiptFail(); return;
        }
        births += planned; // Includes births killed by the real Spawn/Update.
    }
    if (births != LIBRA_LOAD(Receipt, 5u)) { LibraReceiptFail(); return; }
    uint2 next = uint2(0u, 0u);
    if (bootstrap == 0u)
    {
        if (LIBRA_LOAD(SourceReceipt, 0u) != 1u) { LibraReceiptFail(); return; }
        next = uint2(LIBRA_LOAD(SourceReceipt, 3u), LIBRA_LOAD(SourceReceipt, 4u));
    }
    for (uint j = 0u; j < count; ++j)
    {
        uint i = (start + j) % capacity;
        if (LIBRA_LOAD(ExpectedBirths, i) == 0u) continue;
        if (!LibraReceiptAdvance(next) || !LibraReceiptIdEqual(LIBRA_LOAD(CandidateIds, i), next)) { LibraReceiptFail(); return; }
    }
    if (!LibraReceiptIdEqual(next, last)) { LibraReceiptFail(); return; }
    DeviceMemoryBarrier();
    if (LIBRA_ATOMIC_COMPARE_EXCHANGE(Receipt, 0u, 8u, 1u) != 8u) LibraReceiptFail();
}
