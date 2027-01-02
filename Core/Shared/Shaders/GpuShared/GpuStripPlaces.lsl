// #634: which points and segments the strips of a slot get. The Count kernel of a topology notes how much each slot builds, and
// Build takes the place behind all slots before its own, so the order never depends on which thread comes first.
// Places holds a word for each of Capacity slots (bits 0 to 29 its points; bit 30: they are strips of two points each, else one
// strip; bit 31 the builder's own), then a tree:
// every 16 entries of a level have one (points, strips) above them, until a level has 16 entries or fewer. It starts as zeros.
// gpu_work::stripPlaceWords (engine/Gpu/LbGpuWork.h) is its size.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// Count, at most once a slot, with points above 0. own: bit 31, which Build reads back. Returns the number of strips.
uint LiberaStripPlacesAdd(uint slot, uint points, bool pairs, bool own)
{
    uint strips = pairs ? points / 2u : 1u;
    LIBERA_STORE(Places, slot, points | (pairs ? 1073741824u : 0u) | (own ? 2147483648u : 0u));
    uint node = slot;
    uint entries = LIBERA_CONST(Capacity);
    uint level = entries;
    LIBERA_LOOP for (uint guard = 0u; guard < 8u && entries > 16u; ++guard)
    {
        node = node >> 4u;
        entries = (entries + 15u) >> 4u;
        LIBERA_ATOMIC_ADD(Places, level + node * 2u, points);
        LIBERA_ATOMIC_ADD(Places, level + node * 2u + 1u, strips);
        level += entries * 2u;
    }
    return strips;
}

// Build: the points (x) and strips (y) of all slots before this one.
uint2 LiberaStripPlacesBefore(uint slot)
{
    uint2 before = uint2(0u, 0u);
    LIBERA_LOOP for (uint other = slot & 4294967280u; other < slot; ++other)
    {
        uint word = LIBERA_LOAD(Places, other);
        uint points = word & 1073741823u;
        before.x += points;
        if ((word & 1073741824u) != 0u) before.y += points / 2u;
        else if (points > 0u) before.y += 1u;
    }
    uint node = slot >> 4u;
    uint entries = LIBERA_CONST(Capacity);
    uint level = entries;
    LIBERA_LOOP for (uint guard = 0u; guard < 8u && node > 0u; ++guard)
    {
        entries = (entries + 15u) >> 4u;
        LIBERA_LOOP for (uint sibling = node & 4294967280u; sibling < node; ++sibling)
        {
            before.x += LIBERA_LOAD(Places, level + sibling * 2u);
            before.y += LIBERA_LOAD(Places, level + sibling * 2u + 1u);
        }
        level += entries * 2u;
        node = node >> 4u;
    }
    return before;
}
