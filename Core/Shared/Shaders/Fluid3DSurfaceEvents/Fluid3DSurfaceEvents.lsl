// Spray and foam from the water of a Fluid 3D (#399, docs/design/fluid-spray.md, section 4). One thread looks at a block of 4 x 4 x 4
// cells and writes at most one point, so the points spread over the surface and their order never depends on the threads.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

int3 LiberaFluid3DSurfaceEventsSize()
{
    uint4 n = LIBERA_CONST(Cells);
    return int3(int(n.x), int(n.y), int(n.z));
}

// xyz velocity, w water fraction. Outside the box the cell at the wall counts, so water at a wall has no surface there.
float4 LiberaFluid3DSurfaceEventsLoad(int3 cell)
{
    int3 n = LiberaFluid3DSurfaceEventsSize();
    int3 c = clamp(cell, int3(0, 0, 0), n - int3(1, 1, 1));
    return LIBERA_LOAD(Published, uint(c.x) + uint(n.x) * (uint(c.y) + uint(n.y) * uint(c.z)));
}

float3 LiberaFluid3DSurfaceEventsAxis(float3 axis)
{
    return LIBERA_TRANSFORM(DomainToEffect, float4(axis, 0.0)).xyz;
}

float3 LiberaFluid3DSurfaceEventsUnit(float3 v)
{
    float size = sqrt(dot(v, v));
    return size > 0.0 ? v / size : float3(0.0, 0.0, 0.0);
}

// A direction across a surface (domain axes) in effect axes, also when the matrix scales the axes differently.
float3 LiberaFluid3DSurfaceEventsNormal(float3 n)
{
    float3 x = LiberaFluid3DSurfaceEventsAxis(float3(1.0, 0.0, 0.0));
    float3 y = LiberaFluid3DSurfaceEventsAxis(float3(0.0, 1.0, 0.0));
    float3 z = LiberaFluid3DSurfaceEventsAxis(float3(0.0, 0.0, 1.0));
    float3 across = cross(y, z);
    float turned = dot(x, across) < 0.0 ? -1.0 : 1.0;
    return LiberaFluid3DSurfaceEventsUnit((across * n.x + cross(z, x) * n.y + cross(x, y) * n.z) * turned);
}

// How much faster or slower (m/s) the water of a cell is than the water beside it, within `reach` cells along one axis of the
// grid. Water that falls or flows as one gives almost nothing, at any speed.
float LiberaFluid3DSurfaceEventsApart(int3 cell, float3 velocity, int3 along, int reach)
{
    float most = 0.0;
    LIBERA_LOOP for (int distance = 1; distance <= 8; ++distance)
    {
        if (distance > reach) break;
        float4 there = LiberaFluid3DSurfaceEventsLoad(cell + along * distance);
        if (!(there.w >= 0.5)) break;
        float3 apart = velocity - there.xyz;
        float square = dot(apart, apart);
        if (square > most) most = square;
    }
    return sqrt(most);
}

LIBERA_KERNELS

void SprayMain(uint3 id)
{
    int3 n = LiberaFluid3DSurfaceEventsSize();
    int3 blocks = (n + int3(3, 3, 3)) / 4;
    if (int(id.x) >= blocks.x || int(id.y) >= blocks.y || int(id.z) >= blocks.z) return;
    uint block = id.x + uint(blocks.x) * (id.y + uint(blocks.y) * id.z);
    uint seed = LIBERA_CONST(Cells).w;
    float amount = LIBERA_CONST(Rule).x;
    float from = LIBERA_CONST(Domain).w;
    float3 size = LIBERA_CONST(Domain).xyz;
    bool foam = LIBERA_CONST(Rule).z > 0.5;
    float3 cellSize = size / float3(float(n.x), float(n.y), float(n.z));
    // The surface that one cell holds: the mean of its faces.
    float area = (cellSize.x * cellSize.y + cellSize.y * cellSize.z + cellSize.z * cellSize.x) / 3.0;

    // How far a cell looks for the water that it meets: a length, so that a finer grid finds the same.
    float3 far = float3(LIBERA_CONST(Rule).y, LIBERA_CONST(Rule).y, LIBERA_CONST(Rule).y) / cellSize + float3(0.5, 0.5, 0.5);
    int3 reach = int3(clamp(int(far.x), 1, 8), clamp(int(far.y), 1, 8), clamp(int(far.z), 1, 8));

    // One of the block's surface cells, each with a chance by its strength.
    float total = 0.0;
    float over = 0.0;
    float speed = 0.0;
    float depth = 0.0;
    float3 velocity = float3(0.0, 0.0, 0.0);
    float3 normal = float3(0.0, 0.0, 0.0);
    float3 centre = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (uint item = 0u; item < 64u; ++item)
    {
        if (amount <= 0.0) break;
        int3 cell = int3(int(id.x * 4u + item % 4u), int(id.y * 4u + (item / 4u) % 4u), int(id.z * 4u + item / 16u));
        if (cell.x >= n.x || cell.y >= n.y || cell.z >= n.z) continue;
        float4 here = LiberaFluid3DSurfaceEventsLoad(cell);
        float moving = sqrt(dot(here.xyz, here.xyz));
        // A cell that is not a number fails both tests.
        if (!(here.w >= 0.5) || !(moving >= 0.0)) continue;
        float right = LiberaFluid3DSurfaceEventsLoad(cell + int3(1, 0, 0)).w;
        float left = LiberaFluid3DSurfaceEventsLoad(cell + int3(-1, 0, 0)).w;
        float up = LiberaFluid3DSurfaceEventsLoad(cell + int3(0, 1, 0)).w;
        float down = LiberaFluid3DSurfaceEventsLoad(cell + int3(0, -1, 0)).w;
        float front = LiberaFluid3DSurfaceEventsLoad(cell + int3(0, 0, 1)).w;
        float back = LiberaFluid3DSurfaceEventsLoad(cell + int3(0, 0, -1)).w;
        float air = (right < 0.5 ? 1.0 : 0.0) + (left < 0.5 ? 1.0 : 0.0) + (up < 0.5 ? 1.0 : 0.0) +
            (down < 0.5 ? 1.0 : 0.0) + (front < 0.5 ? 1.0 : 0.0) + (back < 0.5 ? 1.0 : 0.0);
        if (air < 0.5) continue;
        // Foam lies on the water: not at the side of a jet, and not under a sheet.
        if (foam && up >= 0.5) continue;
        // Out of the water: where the fraction falls, a metre.
        float3 falling = float3(left - right, down - up, back - front) / (cellSize * 2.0);
        float3 outward = LiberaFluid3DSurfaceEventsUnit(falling);
        // Water breaks up where it meets other water: a jet that hits a pool, and the ring where it goes on through the surface. The
        // free tip of a jet and its source move fast too, but as one.
        float2 x = float2(LiberaFluid3DSurfaceEventsApart(cell, here.xyz, int3(1, 0, 0), reach.x), LiberaFluid3DSurfaceEventsApart(cell, here.xyz, int3(-1, 0, 0), reach.x));
        float2 y = float2(LiberaFluid3DSurfaceEventsApart(cell, here.xyz, int3(0, 1, 0), reach.y), LiberaFluid3DSurfaceEventsApart(cell, here.xyz, int3(0, -1, 0), reach.y));
        float2 z = float2(LiberaFluid3DSurfaceEventsApart(cell, here.xyz, int3(0, 0, 1), reach.z), LiberaFluid3DSurfaceEventsApart(cell, here.xyz, int3(0, 0, -1), reach.z));
        // A drop needs one hard blow. Foam needs water that is churned: another speed on many sides, so the mean of the six counts.
        float hit = foam ? sqrt((dot(x, x) + dot(y, y) + dot(z, z)) / 6.0) : max(max(x.x, x.y), max(max(y.x, y.y), max(z.x, z.y)));
        if (!(hit > from)) continue;
        float above = clamp((hit - from) / from, 0.0, 1.0);
        // Squared, so that small differences fade out. A level surface has air on one side; a crest and a thin sheet on more: up to
        // twice as many points.
        float strength = above * above * (foam ? 1.0 : 1.0 + clamp((air - 1.0) / 4.0, 0.0, 1.0));
        total += strength;
        if (LiberaRandomUnit(seed, block, 16u + item) * total >= strength) continue;
        over = above;
        speed = foam ? moving : hit;
        // Foam goes with the water. A drop goes up, against the box's gravity, and a little away from the water: a crown stands steep.
        if (foam) velocity = here.xyz;
        else velocity = LiberaFluid3DSurfaceEventsUnit(LiberaFluid3DSurfaceEventsUnit(LiberaFluid3DSurfaceEventsAxis(float3(0.0, 1.0, 0.0))) +
            LiberaFluid3DSurfaceEventsNormal(outward) * 0.25) * hit;
        normal = outward;
        // How fast the fraction falls towards the air: a sharp surface lies half a cell away, a soft one where it reaches 0.5.
        float3 fall = float3(here.w - (falling.x > 0.0 ? right : left), here.w - (falling.y > 0.0 ? up : down),
            here.w - (falling.z > 0.0 ? front : back)) / cellSize;
        depth = (here.w - 0.5) / max(dot(abs(outward), fall), 1e-6);
        centre = (float3(float(cell.x), float(cell.y), float(cell.z)) + float3(0.5, 0.5, 0.5)) * cellSize;
    }

    LiberaParticle p = LiberaParticleEmpty();
    if (total > 0.0 && LiberaRandomUnit(seed, block, 0u) < amount * area * total)
    {
        // A random place of the cell, moved onto the surface.
        float3 place = (float3(LiberaRandomUnit(seed, block, 1u), LiberaRandomUnit(seed, block, 2u), LiberaRandomUnit(seed, block, 3u)) -
            float3(0.5, 0.5, 0.5)) * cellSize;
        float most = max(cellSize.x, max(cellSize.y, cellSize.z));
        place = centre + place - normal * dot(place, normal) + normal * clamp(depth, 0.0, most);
        place = float3(clamp(place.x, 0.0, size.x), clamp(place.y, 0.0, size.y), clamp(place.z, 0.0, size.z));
        LiberaParticleSetPosition(p, LIBERA_TRANSFORM(DomainToEffect, float4(place, 1.0)).xyz);
        LiberaParticleSetVelocity(p, velocity);
        LiberaParticleSetColor(p, LIBERA_CONST(Color));
        LiberaParticleSetSize(p, float2(speed, over));
        LiberaParticleSetSeed(p, LiberaRandomWord(seed, block, 4u) >> 8u);
        p = LiberaEventCopy(p, 1u);
    }
    LIBERA_STORE(Records, block, p);
}
