// #295 the live instances of a GPU Sprite / Model renderer, first in the draw order and counted on the GPU
// (docs/design/gpu-children.md §9). Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaLiveParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

uint LiberaGpuLiveBits(uint word)
{
    uint pairs = word - ((word >> 1u) & 0x55555555u);
    uint nibbles = (pairs & 0x33333333u) + ((pairs >> 2u) & 0x33333333u);
    return (((nibbles + (nibbles >> 4u)) & 0x0f0f0f0fu) * 0x01010101u) >> 24u;
}

uint LiberaGpuLiveWords()
{
    return (LIBERA_CONST(Capacity) + 31u) / 32u;
}

// Live slots in words first .. end - 1.
uint LiberaGpuLiveSum(uint first, uint end)
{
    uint sum = 0u;
    LIBERA_LOOP for (uint word = first; word < end; ++word) sum += LiberaGpuLiveBits(LIBERA_LOAD(Live, word));
    return sum;
}

LIBERA_KERNELS

// One thread per word of 32 slots.
void MarkMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint first = id.x * 32u;
    if (first >= capacity) return;
    uint bits = 0u;
    LIBERA_LOOP for (uint bit = 0u; bit < 32u; ++bit)
    {
        if (first + bit >= capacity) break;
        if (LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + first + bit).seedAlive.y != 0u) bits |= 1u << bit;
    }
    LIBERA_STORE(Live, id.x, bits);
}

// One thread per block of 128 words; not run for a single block.
void BlocksMain(uint3 id)
{
    uint words = LiberaGpuLiveWords();
    uint first = id.x * 128u;
    if (first >= words) return;
    LIBERA_STORE(Live, words + id.x, LiberaGpuLiveSum(first, min(first + 128u, words)));
}

// The counts. The instance kernels cover the rows of the last build too, so rows past the live ones are always zero.
void FinishMain(uint3 id)
{
    if (id.x != 0u) return;
    uint words = LiberaGpuLiveWords();
    uint blocks = (words + 127u) / 128u;
    uint live = 0u;
    if (blocks <= 1u) live = LiberaGpuLiveSum(0u, words);
    else
    {
        LIBERA_LOOP for (uint block = 0u; block < blocks; ++block) live += LIBERA_LOAD(Live, words + block);
    }
    uint parts = LIBERA_CONST(Parts);
    uint rows = max(live, LIBERA_LOAD(Counts, 6u)) * parts;
    LIBERA_STORE(Counts, 0u, (rows + 63u) / 64u);
    LIBERA_STORE(Counts, 1u, 1u);
    LIBERA_STORE(Counts, 2u, 1u);
    LIBERA_STORE(Counts, 3u, (rows + 15u) / 16u);
    LIBERA_STORE(Counts, 4u, 1u);
    LIBERA_STORE(Counts, 5u, 1u);
    LIBERA_STORE(Counts, 6u, live);
    LIBERA_STORE(Counts, 7u, live * parts);
}

// One thread per word: its live slots go after the live slots before it, its dead slots from the table's end.
void CompactMain(uint3 id)
{
    uint capacity = LIBERA_CONST(Capacity);
    uint first = id.x * 32u;
    if (first >= capacity) return;
    uint words = LiberaGpuLiveWords();
    uint block = id.x / 128u;
    uint live = LiberaGpuLiveSum(block * 128u, id.x);
    LIBERA_LOOP for (uint before = 0u; before < block; ++before) live += LIBERA_LOAD(Live, words + before);
    uint dead = first - live;
    uint bits = LIBERA_LOAD(Live, id.x);
    LIBERA_LOOP for (uint bit = 0u; bit < 32u; ++bit)
    {
        uint slot = first + bit;
        if (slot >= capacity) break;
        if ((bits & (1u << bit)) != 0u)
        {
            LIBERA_STORE(Order, live, uint2(0u, slot));
            ++live;
        }
        else
        {
            LIBERA_STORE(Order, capacity - 1u - dead, uint2(0u, slot));
            ++dead;
        }
    }
}
