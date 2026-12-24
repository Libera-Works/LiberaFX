// Fluid 2D (docs/design/fluid-2d.md): smoke, side-view water, shallow water and combustion
// on a W x H grid of four-component cells (index x + W * y). The engine runs the passes of
// Fluid2DCompiler (liberafx::gpu::makeFluid2DPlan); each pass reads Read0/Read1 and writes
// distinct Write0/Write1 buffers or the Output texture.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

float2 LiberaFluidCellSize()
{
    return LIBERA_CONST(Domain).xy / LIBERA_CONST(Grid).xy;
}
uint LiberaFluidIndex(int2 cell)
{
    int2 p = clamp(cell, int2(0, 0), int2(LIBERA_CONST(Grid).xy) - int2(1, 1));
    return uint(p.y) * uint(LIBERA_CONST(Grid).x) + uint(p.x);
}
float4 LiberaFluidLoad0(int2 cell)
{
    return LIBERA_LOAD(Read0, LiberaFluidIndex(cell));
}
float4 LiberaFluidLoad1(int2 cell)
{
    return LIBERA_LOAD(Read1, LiberaFluidIndex(cell));
}
float4 LiberaFluidSample0(float2 position)
{
    float2 p = clamp(position, float2(0, 0), LIBERA_CONST(Grid).xy - float2(1, 1));
    int2 lower = int2(floor(p));
    float2 fraction = p - float2(lower);
    return lerp(lerp(LiberaFluidLoad0(lower), LiberaFluidLoad0(lower + int2(1, 0)), fraction.x),
        lerp(LiberaFluidLoad0(lower + int2(0, 1)), LiberaFluidLoad0(lower + int2(1, 1)), fraction.x), fraction.y);
}
float2 LiberaFluidVelocity0(int2 cell)
{
    float2 velocity = LiberaFluidLoad0(cell).xy;
    if (cell.x < 0 || cell.x >= int(LIBERA_CONST(Grid).x))
    {
        velocity.x = -velocity.x;
    }
    if (cell.y < 0 || cell.y >= int(LIBERA_CONST(Grid).y))
    {
        velocity.y = -velocity.y;
    }
    return velocity;
}
float2 LiberaFluidBoundary(float2 velocity, int2 cell)
{
    if (int(LIBERA_CONST(Model).x + 0.5) == 1)
    {
        if (cell.x == int(LIBERA_CONST(Grid).x) - 1) velocity.x = 0.0;
        if (cell.y == int(LIBERA_CONST(Grid).y) - 1) velocity.y = 0.0;
        return velocity;
    }
    if (cell.x == 0 || cell.x == int(LIBERA_CONST(Grid).x) - 1)
    {
        velocity.x = 0;
    }
    if (cell.y == 0 || cell.y == int(LIBERA_CONST(Grid).y) - 1)
    {
        velocity.y = 0;
    }
    return velocity;
}
float LiberaFluidCurl0(int2 cell)
{
    float2 inverseCell = float2(1, 1) / LiberaFluidCellSize();
    return 0.5 * ((LiberaFluidVelocity0(cell + int2(1, 0)).y -
        LiberaFluidVelocity0(cell - int2(1, 0)).y) * inverseCell.x -
        (LiberaFluidVelocity0(cell + int2(0, 1)).x -
        LiberaFluidVelocity0(cell - int2(0, 1)).x) * inverseCell.y);
}
float2 LiberaFluidConfinement0(int2 cell)
{
    if (LIBERA_CONST(Grid).w <= 0.0) return float2(0, 0);
    float2 cellSize = LiberaFluidCellSize();
    float2 gradient = 0.5 * float2(
        abs(LiberaFluidCurl0(cell + int2(1, 0))) - abs(LiberaFluidCurl0(cell - int2(1, 0))),
        abs(LiberaFluidCurl0(cell + int2(0, 1))) - abs(LiberaFluidCurl0(cell - int2(0, 1)))) / cellSize;
    float magnitude = length(gradient);
    float2 direction = gradient / max(magnitude, 0.000001);
    // N cross (0,0,curl). Cell-size scaling keeps the user coefficient independent of grid resolution.
    return LIBERA_CONST(Grid).w * min(cellSize.x, cellSize.y) *
        LiberaFluidCurl0(cell) * float2(direction.y, -direction.x);
}
float LiberaFluidSourceWeight(int2 cell)
{
    float2 uv = (float2(cell) + float2(0.5, 0.5)) / LIBERA_CONST(Grid).xy;
    float distanceFromSource = length((uv - LIBERA_CONST(Source).xy) * LIBERA_CONST(Domain).xy);
    float weight = clamp(1.0 - distanceFromSource / LIBERA_CONST(Source).z, 0.0, 1.0);
    return weight * weight * LIBERA_CONST(Force).w;
}

int LiberaFluidModelId() { return int(LIBERA_CONST(Model).x + 0.5); }
float2 LiberaFluidBoundWaterSpeed(float2 velocity)
{
    int model = LiberaFluidModelId();
    if (model != 1 && model != 2) return velocity;
    return velocity * min(1.0, LIBERA_CONST(Model).w / max(length(velocity), 0.000001));
}
bool LiberaFluidInside(int2 cell)
{
    return cell.x >= 0 && cell.y >= 0 && cell.x < int(LIBERA_CONST(Grid).x) && cell.y < int(LIBERA_CONST(Grid).y);
}
float LiberaFluidMacRead0(int2 cell, int axis)
{
    if (axis == 0 && (cell.x < 0 || cell.x >= int(LIBERA_CONST(Grid).x) - 1)) return 0.0;
    if (axis == 1 && (cell.y < 0 || cell.y >= int(LIBERA_CONST(Grid).y) - 1)) return 0.0;
    return axis == 0 ? LiberaFluidLoad0(cell).x : LiberaFluidLoad0(cell).y;
}
float LiberaFluidMacSample0(float2 position, int axis)
{
    float2 bounded = clamp(position, float2(-1, -1), LIBERA_CONST(Grid).xy);
    int2 lower = int2(floor(bounded));
    float2 t = bounded - float2(lower);
    return lerp(lerp(LiberaFluidMacRead0(lower, axis), LiberaFluidMacRead0(lower + int2(1, 0), axis), t.x),
        lerp(LiberaFluidMacRead0(lower + int2(0, 1), axis), LiberaFluidMacRead0(lower + int2(1, 1), axis), t.x), t.y);
}
float2 LiberaFluidMacSampleVelocity0(float2 position)
{
    return float2(LiberaFluidMacSample0(position - float2(.5, 0), 0), LiberaFluidMacSample0(position - float2(0, .5), 1));
}
float4 LiberaFluidWaterOutflow(int2 cell)
{
    float2 center = LiberaFluidLoad1(cell).xy;
    float2 inverseCell = LIBERA_CONST(Grid).z / LiberaFluidCellSize();
    float4 rate = float4(
        max(-LiberaFluidLoad1(cell + int2(-1, 0)).x, 0.0) * inverseCell.x,
        max(center.x, 0.0) * inverseCell.x,
        max(-LiberaFluidLoad1(cell + int2(0, -1)).y, 0.0) * inverseCell.y,
        max(center.y, 0.0) * inverseCell.y);
    if (cell.x == 0) rate.x = 0.0;
    if (cell.x == int(LIBERA_CONST(Grid).x) - 1) rate.y = 0.0;
    if (cell.y == 0) rate.z = 0.0;
    if (cell.y == int(LIBERA_CONST(Grid).y) - 1) rate.w = 0.0;
    return rate / max(1.0, rate.x + rate.y + rate.z + rate.w);
}
float LiberaFluidWaterNetFlux(int2 cell)
{
    float4 outgoing = LiberaFluidWaterOutflow(cell);
    float volume = max(LiberaFluidLoad0(cell).w, 0.0);
    float net = -volume * (outgoing.x + outgoing.y + outgoing.z + outgoing.w);
    int2 left = cell + int2(-1, 0), right = cell + int2(1, 0);
    int2 down = cell + int2(0, -1), up = cell + int2(0, 1);
    if (LiberaFluidInside(left)) net += LiberaFluidWaterOutflow(left).y * max(LiberaFluidLoad0(left).w, 0.0);
    if (LiberaFluidInside(right)) net += LiberaFluidWaterOutflow(right).x * max(LiberaFluidLoad0(right).w, 0.0);
    if (LiberaFluidInside(down)) net += LiberaFluidWaterOutflow(down).w * max(LiberaFluidLoad0(down).w, 0.0);
    if (LiberaFluidInside(up)) net += LiberaFluidWaterOutflow(up).z * max(LiberaFluidLoad0(up).w, 0.0);
    return net;
}
float3 LiberaShallowLoad(int2 cell)
{
    float3 q = LiberaFluidLoad0(cell).xyz;
    q.x = max(q.x, 0.0);
    if (cell.x < 0 || cell.x >= int(LIBERA_CONST(Grid).x)) q.y = -q.y;
    if (cell.y < 0 || cell.y >= int(LIBERA_CONST(Grid).y)) q.z = -q.z;
    return q;
}
float3 LiberaShallowFlux(float3 q, int axis)
{
    float2 velocity = q.yz / max(q.x, 0.000001);
    float momentum = axis == 0 ? q.y : q.z;
    float3 flux = float3(momentum, momentum * velocity);
    float hydrostatic = 0.5 * LIBERA_CONST(Model).y * q.x * q.x;
    if (axis == 0) flux.y += hydrostatic;
    else flux.z += hydrostatic;
    return flux;
}
float3 LiberaShallowHll(float3 left, float3 right, int axis)
{
    float vl = (axis == 0 ? left.y : left.z) / max(left.x, 0.000001);
    float vr = (axis == 0 ? right.y : right.z) / max(right.x, 0.000001);
    float cl = sqrt(max(LIBERA_CONST(Model).y * left.x, 0.0));
    float cr = sqrt(max(LIBERA_CONST(Model).y * right.x, 0.0));
    float plus = max(0.0, max(vl + cl, vr + cr));
    float minus = min(0.0, min(vl - cl, vr - cr));
    return (plus * LiberaShallowFlux(left, axis) - minus * LiberaShallowFlux(right, axis) +
        plus * minus * (right - left)) / max(plus - minus, 0.000001);
}

uint LiberaFluidNoiseHash(uint value)
{
    value ^= value >> 16u; value *= 0x7feb352du;
    value ^= value >> 15u; value *= 0x846ca68bu;
    return value ^ (value >> 16u);
}
float LiberaFluidNoiseCorner(int2 cell, uint seed)
{
    uint value = LiberaFluidNoiseHash(uint(cell.x) ^ LiberaFluidNoiseHash(uint(cell.y)) ^ LiberaFluidNoiseHash(seed));
    return float(value & 0x00ffffffu) / 8388607.5 - 1.0;
}
float3 LiberaFluidNoiseDerivative(float2 position, uint seed)
{
    if (max(abs(position.x), abs(position.y)) > 1048576.0) return float3(0, 0, 0);
    float2 lower = floor(position), f = position - lower;
    int2 cell = int2(lower);
    float2 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float2 derivative = 30.0 * f * f * (f - 1.0) * (f - 1.0);
    float a = LiberaFluidNoiseCorner(cell, seed), b = LiberaFluidNoiseCorner(cell + int2(1, 0), seed);
    float c = LiberaFluidNoiseCorner(cell + int2(0, 1), seed), d = LiberaFluidNoiseCorner(cell + int2(1, 1), seed);
    float value = lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y);
    return float3(value, lerp(b - a, d - c, t.y) * derivative.x,
        lerp(c - a, d - b, t.x) * derivative.y);
}
float2 LiberaFluidAuthoredForce(int2 cell, float density, float temperature)
{
    float2 position = ((float2(cell) + float2(0.5, 0.5)) / LIBERA_CONST(Grid).xy - float2(0.5, 0.5)) * LIBERA_CONST(Domain).xy;
    float2 total = float2(0, 0);
    int count = int(LIBERA_CONST(ForceNodes)[0].x);
    float2 values[8];
    // The node rows are copied with constant indices (a dynamic index into a constant-buffer array reads garbage on
    // Unreal D3D12), so the node loop itself can stay a loop: unrolled, its noise made ApplyForces and ShallowWater
    // take about six minutes each to compile (#195).
    float4 rows[24];
    LIBERA_UNROLL for (int copy = 0; copy < 24; ++copy) rows[copy] = LIBERA_CONST(ForceNodes)[1 + copy];
    for (int reset = 0; reset < 8; ++reset) values[reset] = float2(0, 0);
    LIBERA_LOOP for (int node = 0; node < 8; ++node)
    {
        if (node >= count) break;
        float4 info = rows[node * 3];
        float4 noise = rows[1 + node * 3];
        float4 animation = rows[2 + node * 3];
        int kind = int(info.x);
        int inputA = int(animation.y) - 1, inputB = int(animation.z) - 1;
        float2 a = inputA >= 0 && inputA < node ? values[clamp(inputA, 0, 7)] : float2(0, 0);
        float2 b = inputB >= 0 && inputB < node ? values[clamp(inputB, 0, 7)] : float2(0, 0);
        float2 result = float2(0, 0);
        if (kind == 0) result = info.yz * info.w;
        else if (kind == 3) result = position;
        else if (kind == 4) result = float2(LIBERA_CONST(ForceNodes)[0].y, LIBERA_CONST(ForceNodes)[0].y);
        else if (kind == 5) result = float2(density, density);
        else if (kind == 6) result = float2(temperature, temperature);
        else if (kind == 7) result = (a + b) * info.w;
        else if (kind == 8) result = (a * b) * info.w;
        else if (kind == 9) result = LiberaMathSin2(a) * info.w;
        else if (kind == 10)
        {
            float2 t = clamp((a - info.y) / max(info.z - info.y, 0.000001), 0.0, 1.0);
            result = t * t * (3.0 - 2.0 * t) * info.w;
        }
        else if (kind == 1 || kind == 2)
        {
            float2 noisePosition = inputA >= 0 ? a : position;
            float time = inputB >= 0 ? b.x : LIBERA_CONST(ForceNodes)[0].y;
            float2 animated = noisePosition + time * animation.x * float2(1, 0.61803399);
            float2 force = float2(0, 0);
            float weight = 0.0, amplitude = 1.0, frequency = noise.x;
            LIBERA_LOOP for (int octave = 0; octave < 8; ++octave)
            {
                if (octave >= int(noise.z)) break;
                uint seed = LiberaFluidNoiseHash(uint(noise.y) ^ uint(octave));
                float3 n = LiberaFluidNoiseDerivative(animated * frequency, seed);
                if (kind == 2) force += amplitude * frequency * float2(n.z, -n.y);
                else force += amplitude * float2(n.x, LiberaFluidNoiseDerivative(animated * frequency, seed ^ 0x9e3779b9u).x);
                weight += amplitude; amplitude *= noise.w; frequency *= 2.0;
            }
            result = info.w * force / max(weight, 0.000001);
        }
        values[node] = result;
        if (animation.w > 0.5) total += result;
    }
    return total;
}

// World forces (world-layers.md §4.6): World Field pushes, read at the cell centre in effect space
// and returned in domain axes (m/s^2). Collect Libera Fields includes the lingering wind.
float2 LiberaFluidWorldForce(int2 cell)
{
    int count = int(LIBERA_CONST(ForceNodes)[0].z + 0.5);
    if (count <= 0 || LIBERA_CONST(WorldFieldWordCount) == 0u) return float2(0, 0);
    float4 local = float4(((float2(cell) + float2(0.5, 0.5)) / LIBERA_CONST(Grid).xy - float2(0.5, 0.5)) * LIBERA_CONST(Domain).xy, 0.0, 1.0);
    float3 effectPosition = float3(dot(LIBERA_CONST(WorldForces)[4], local), dot(LIBERA_CONST(WorldForces)[5], local),
        dot(LIBERA_CONST(WorldForces)[6], local));
    float3 total = float3(0, 0, 0);
    float4 forces[4];
    LIBERA_UNROLL for (int copy = 0; copy < 4; ++copy) forces[copy] = LIBERA_CONST(WorldForces)[copy];
    LIBERA_LOOP for (int index = 0; index < 4; ++index)
    {
        if (index >= count) break;
        float4 force = forces[index];
        uint field = uint(force.x + 0.5);
        // One call site for the World Field read (#195): each inlined copy of LiberaWorldFieldRead costs minutes of
        // shader compile. Part 0 reads the force (10) or the wind direction (4); part 1 the wind strength (0).
        float3 value = float3(0.0, 0.0, 0.0);
        float scale = 1.0;
        LIBERA_LOOP for (uint part = 0u; part < 2u; ++part)
        {
            if (part == 1u && force.y < 0.5) break;
            float4 read = LiberaWorldFieldRead(field, part == 1u ? 0u : (force.y < 0.5 ? 10u : 4u), effectPosition);
            if (part == 0u) value = read.xyz;
            else scale = read.x;
        }
        total += value * scale * force.z;
    }
    float2 domainForce = float2(dot(LIBERA_CONST(WorldForces)[7].xyz, total), dot(LIBERA_CONST(WorldForces)[8].xyz, total));
    return abs(domainForce.x) < 1e30 && abs(domainForce.y) < 1e30 ? domainForce : float2(0, 0);
}

LIBERA_KERNELS

void ClearMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    LIBERA_STORE(Write0, index, float4(0, 0, 0, 0));
}

void AdvectVelocityMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float2 velocity = LiberaFluidLoad0(cell).xy;
    float2 previous = float2(cell) - LIBERA_CONST(Grid).z * velocity / LiberaFluidCellSize();
    float2 advected;
    if (LiberaFluidModelId() == 1)
    {
        float2 uFace = float2(cell) + float2(0.5, 0);
        float2 vFace = float2(cell) + float2(0, 0.5);
        float2 previousU = uFace - LIBERA_CONST(Grid).z * LiberaFluidMacSampleVelocity0(uFace) / LiberaFluidCellSize();
        float2 previousV = vFace - LIBERA_CONST(Grid).z * LiberaFluidMacSampleVelocity0(vFace) / LiberaFluidCellSize();
        advected = float2(LiberaFluidMacSample0(previousU - float2(0.5, 0), 0), LiberaFluidMacSample0(previousV - float2(0, 0.5), 1));
    }
    else advected = LiberaFluidSample0(previous).xy;
    advected *= LiberaMathExp(-LIBERA_CONST(Domain).z * LIBERA_CONST(Grid).z);
    LIBERA_STORE(Write0, index, float4(LiberaFluidBoundary(advected, cell), 0, 0));
}

void ApplyForcesMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float2 velocity = LiberaFluidLoad0(cell).xy;
    float density = max(LiberaFluidLoad1(cell).w, 0.0);
    velocity += LIBERA_CONST(Grid).z * LIBERA_CONST(Force).xy * LiberaFluidSourceWeight(cell);
    if (LiberaFluidModelId() == 1)
        velocity.y -= LIBERA_CONST(Grid).z * LIBERA_CONST(Model).y * (max(density, LiberaFluidLoad1(cell + int2(0, 1)).w) > 0.01 ? 1.0 : 0.0);
    else if (LiberaFluidModelId() == 3)
        velocity.y += LIBERA_CONST(Grid).z * LIBERA_CONST(Force).z * max(LiberaFluidLoad1(cell).y - 0.1 * LiberaFluidLoad1(cell).z, 0.0);
    else
        velocity.y += LIBERA_CONST(Grid).z * LIBERA_CONST(Force).z * density;
    velocity += LIBERA_CONST(Grid).z * LiberaFluidConfinement0(cell);
    velocity += LIBERA_CONST(Grid).z * LiberaFluidAuthoredForce(cell, LiberaFluidModelId() == 3 ? LiberaFluidLoad1(cell).z : density,
        LiberaFluidModelId() == 3 ? LiberaFluidLoad1(cell).y : 0.0);
    velocity += LIBERA_CONST(Grid).z * LiberaFluidWorldForce(cell);
    LIBERA_STORE(Write0, index, float4(LiberaFluidBoundary(LiberaFluidBoundWaterSpeed(velocity), cell), 0, 0));
}

void DivergenceMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float2 inverseCell = float2(1, 1) / LiberaFluidCellSize();
    float divergence = 0.5 * ((LiberaFluidVelocity0(cell + int2(1, 0)).x -
        LiberaFluidVelocity0(cell - int2(1, 0)).x) * inverseCell.x +
        (LiberaFluidVelocity0(cell + int2(0, 1)).y -
        LiberaFluidVelocity0(cell - int2(0, 1)).y) * inverseCell.y);
    if (LiberaFluidModelId() == 1)
        divergence = (LiberaFluidMacRead0(cell, 0) - LiberaFluidMacRead0(cell + int2(-1, 0), 0)) * inverseCell.x +
            (LiberaFluidMacRead0(cell, 1) - LiberaFluidMacRead0(cell + int2(0, -1), 1)) * inverseCell.y;
    float wet = LiberaFluidModelId() == 1 ? max(LiberaFluidLoad1(cell).w, 0.0) : 1.0;
    LIBERA_STORE(Write0, index, float4(divergence, wet, 0, 0));
}

void JacobiMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float2 inverseCell = float2(1, 1) / LiberaFluidCellSize();
    float2 weight = inverseCell * inverseCell;
    float horizontal = LiberaFluidLoad0(cell + int2(1, 0)).x + LiberaFluidLoad0(cell - int2(1, 0)).x;
    float vertical = LiberaFluidLoad0(cell + int2(0, 1)).x + LiberaFluidLoad0(cell - int2(0, 1)).x;
    float pressure = (horizontal * weight.x + vertical * weight.y - LiberaFluidLoad1(cell).x) /
        (2.0 * (weight.x + weight.y));
    if (LiberaFluidModelId() == 1 && LiberaFluidLoad1(cell).y <= 0.01) pressure = 0.0;
    LIBERA_STORE(Write0, index, float4(pressure, 0, 0, 0));
}

void ProjectVelocityMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float2 inverseCell = float2(1, 1) / LiberaFluidCellSize();
    float2 gradient = 0.5 * float2(
        LiberaFluidLoad1(cell + int2(1, 0)).x - LiberaFluidLoad1(cell - int2(1, 0)).x,
        LiberaFluidLoad1(cell + int2(0, 1)).x - LiberaFluidLoad1(cell - int2(0, 1)).x) * inverseCell;
    float2 velocity = LiberaFluidLoad0(cell).xy - gradient;
    if (LiberaFluidModelId() == 1)
    {
        gradient = float2(LiberaFluidLoad1(cell + int2(1, 0)).x - LiberaFluidLoad1(cell).x,
            LiberaFluidLoad1(cell + int2(0, 1)).x - LiberaFluidLoad1(cell).x) * inverseCell;
        velocity = LiberaFluidLoad0(cell).xy - gradient;
    }
    LIBERA_STORE(Write0, index, float4(LiberaFluidBoundary(LiberaFluidBoundWaterSpeed(velocity), cell), 0, 0));
}

void AdvectDyeMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float2 velocity = LiberaFluidLoad1(cell).xy;
    float2 previous = float2(cell) - LIBERA_CONST(Grid).z * velocity / LiberaFluidCellSize();
    float4 nextDye;
    float injection = LIBERA_CONST(Source).w * LiberaFluidSourceWeight(cell) * LIBERA_CONST(Grid).z;
    float4 sampledDye = max(LiberaFluidSample0(previous), float4(0, 0, 0, 0));
    float densityDecay = LiberaMathExp(-LIBERA_CONST(Domain).w * LIBERA_CONST(Grid).z);
    if (LiberaFluidModelId() == 1)
    {
        float volume = max(LiberaFluidLoad0(cell).w, 0.0);
        volume += LiberaFluidWaterNetFlux(cell);
        volume += min(max(1.0 - volume, 0.0), injection);
        volume = max(volume, 0.0);
        nextDye = float4(LIBERA_CONST(Color).xyz * volume, volume);
    }
    else if (LiberaFluidModelId() == 3)
    {
        float4 chemistry = sampledDye;
        chemistry.y = lerp(chemistry.y, LIBERA_CONST(Model).w, clamp(injection, 0.0, 1.0));
        chemistry.x += injection;
        float ignition = clamp((chemistry.y - LIBERA_CONST(Reaction).y) / max(LIBERA_CONST(Reaction).y, 0.000001), 0.0, 1.0);
        float burnt = chemistry.x * (1.0 - LiberaMathExp(-LIBERA_CONST(Reaction).x * ignition * LIBERA_CONST(Grid).z));
        chemistry.x -= burnt;
        chemistry.y = (chemistry.y + burnt * LIBERA_CONST(Reaction).z) * LiberaMathExp(-LIBERA_CONST(Reaction).w * LIBERA_CONST(Grid).z);
        chemistry.z = (chemistry.z + burnt) * densityDecay;
        chemistry.w = burnt / max(LIBERA_CONST(Grid).z, 0.000001);
        nextDye = chemistry;
    }
    else
    {
        float4 dye = sampledDye * densityDecay;
        float smokeInjection = injection * LIBERA_CONST(Color).w;
        dye += float4(LIBERA_CONST(Color).xyz * smokeInjection, smokeInjection);
        nextDye = max(dye, float4(0, 0, 0, 0));
    }
    LIBERA_STORE(Write0, index, nextDye);
}

void PublishMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    if (LiberaFluidModelId() == 2)
    {
        float4 water = LiberaFluidLoad1(cell);
        LIBERA_STORE(Write0, index, float4(water.yz / max(water.x, 0.000001), 0, 0));
        LIBERA_STORE(Write1, index, water);
        return;
    }
    LIBERA_STORE(Write0, index, LiberaFluidLoad0(cell));
    LIBERA_STORE(Write1, index, LiberaFluidLoad1(cell));
}

void RenderDyeMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float4 dye = LiberaFluidLoad0(cell);
    float density = max(dye.w, 0.0);
    float alpha = 1.0 - LiberaMathExp(-density);
    float3 color = clamp(dye.xyz / max(density, 0.000001), float3(0, 0, 0), float3(1, 1, 1));
    float4 outputColor = float4(color * alpha, alpha);
    if (LiberaFluidModelId() == 1)
    {
        alpha = clamp(density, 0.0, 1.0) * LIBERA_CONST(Color).w;
        outputColor = float4(LIBERA_CONST(Color).xyz * alpha, alpha);
    }
    else if (LiberaFluidModelId() == 2)
    {
        float height = max(dye.x, 0.0);
        float shade = clamp(0.65 + (height - LIBERA_CONST(Model).z) / max(LIBERA_CONST(Model).z, 0.0001), 0.0, 1.0);
        alpha = (1.0 - LiberaMathExp(-height * 4.0)) * LIBERA_CONST(Color).w;
        outputColor = float4(LIBERA_CONST(Color).xyz * shade * alpha, alpha);
    }
    else if (LiberaFluidModelId() == 3)
    {
        float heat = max(dye.y - LIBERA_CONST(Reaction).y, 0.0);
        float emission = clamp(heat, 0.0, 4.0);
        color = clamp(float3(emission * 2.0, emission * 0.7, emission * 0.2), float3(0, 0, 0), float3(1, 1, 1));
        color = max(color, float3(0.12, 0.12, 0.12));
        alpha = 1.0 - LiberaMathExp(-(max(dye.z, 0.0) + heat * 0.25));
        outputColor = float4(color * alpha, alpha);
    }
    LIBERA_STORE(Output, cell, outputColor);
}

void InitializeWaterMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float depth = LIBERA_CONST(Model).z;
    if (LiberaFluidModelId() == 1)
    {
        float fraction = clamp((depth - float(cell.y) * LiberaFluidCellSize().y) / LiberaFluidCellSize().y, 0.0, 1.0);
        LIBERA_STORE(Write0, index, float4(LIBERA_CONST(Color).xyz * fraction, fraction));
    }
    else if (LiberaFluidModelId() == 2)
        LIBERA_STORE(Write0, index, float4(depth, 0, 0, 0));
    else
        LIBERA_STORE(Write0, index, float4(0, 0, 0, 0));
}

void ShallowWaterMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float3 center = LiberaShallowLoad(cell);
    float2 inverseCell = LIBERA_CONST(Grid).z / LiberaFluidCellSize();
    float3 q = center - inverseCell.x *
        (LiberaShallowHll(center, LiberaShallowLoad(cell + int2(1, 0)), 0) -
         LiberaShallowHll(LiberaShallowLoad(cell + int2(-1, 0)), center, 0)) - inverseCell.y *
        (LiberaShallowHll(center, LiberaShallowLoad(cell + int2(0, 1)), 1) -
         LiberaShallowHll(LiberaShallowLoad(cell + int2(0, -1)), center, 1));
    float maximumDepth = LIBERA_CONST(Model).z * 16.0;
    float guarded = LiberaFluidLoad0(cell).w;
    if (q.x < -0.000001 || q.x > maximumDepth) guarded = 1.0;
    q.x = clamp(q.x, 0.0, maximumDepth);
    float source = LiberaFluidSourceWeight(cell);
    q.x += min(maximumDepth - q.x, LIBERA_CONST(Grid).z * LIBERA_CONST(Source).w * source);
    q.yz += q.x * LIBERA_CONST(Grid).z * LIBERA_CONST(Force).xy * source;
    q.yz += q.x * LIBERA_CONST(Grid).z * LiberaFluidAuthoredForce(cell, center.x, 0.0);
    q.yz += q.x * LIBERA_CONST(Grid).z * LiberaFluidWorldForce(cell);
    q.yz *= LiberaMathExp(-LIBERA_CONST(Domain).z * LIBERA_CONST(Grid).z);
    if (q.x <= 0.000001) q.yz = float2(0, 0);
    else q.yz = q.x * LiberaFluidBoundWaterSpeed(q.yz / q.x);
    LIBERA_STORE(Write0, index, float4(q, guarded));
}

// Read0 velocity, Read1 dye: a cell's centred velocity, density and temperature.
float4 LiberaFluidFieldValue(int2 cell)
{
    float2 velocity = LiberaFluidLoad0(cell).xy;
    if (LiberaFluidModelId() == 1)
        velocity = 0.5 * float2(LiberaFluidMacRead0(cell, 0) + LiberaFluidMacRead0(cell + int2(-1, 0), 0),
            LiberaFluidMacRead0(cell, 1) + LiberaFluidMacRead0(cell + int2(0, -1), 1));
    float4 state = LiberaFluidLoad1(cell);
    float density = max(state.w, 0.0), temperature = 0.0;
    if (LiberaFluidModelId() == 2) density = max(state.x, 0.0);
    else if (LiberaFluidModelId() == 3) { density = max(state.z, 0.0); temperature = max(state.y, 0.0); }
    return float4(velocity, density, temperature);
}

void RenderFieldsMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    float4 outputColor = LiberaFluidFieldValue(cell);
    LIBERA_STORE(Output, cell, outputColor);
}

// Fluid Field (field-kinds.md §7.1): the coarse factor f, the smallest that keeps every axis and the grid within
// their most cells (liberafx::gpu::fluidFieldFactor).
int LiberaFluidFieldFactor(int axisCells, int cells)
{
    int2 n = int2(LIBERA_CONST(Grid).xy);
    LIBERA_LOOP for (int f = 1; f < 1024; ++f)
    {
        int2 c = (n + int2(f - 1, f - 1)) / f;
        if (c.x <= axisCells && c.y <= axisCells && c.x * c.y <= cells) return f;
    }
    return 1024;
}

// Read0 velocity, Read1 dye; Write0 the coarse grid: each coarse cell the mean of its f^2 fine
// cells (domain-axis velocity xy, 0, density and temperature packed), at index x + cx * y.
void LiberaFluidReduce(uint3 id, int axisCells, int cells)
{
    int f = LiberaFluidFieldFactor(axisCells, cells);
    int2 n = int2(LIBERA_CONST(Grid).xy);
    int2 coarse = (n + int2(f - 1, f - 1)) / f;
    int2 c = int2(id.xy);
    if (c.x >= coarse.x || c.y >= coarse.y) return;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float count = 0.0;
    LIBERA_LOOP for (int y = 0; y < f; ++y)
        LIBERA_LOOP for (int x = 0; x < f; ++x)
        {
            int2 cell = c * f + int2(x, y);
            if (cell.x >= n.x || cell.y >= n.y) continue;
            sum += LiberaFluidFieldValue(cell);
            count += 1.0;
        }
    float4 mean = sum / max(count, 1.0);
    bool finite = isfinite(mean.x) && isfinite(mean.y) && isfinite(mean.z) && isfinite(mean.w);
    LIBERA_STORE(Write0, uint(c.x + coarse.x * c.y), finite
        ? float4(mean.xy, 0.0, LiberaWorldFieldPackDensity(mean.z, mean.w)) : float4(0, 0, 0, 0));
}

// liberafx::gpu::kLbFluidFieldCpuLimit and kLbFluidFieldGpuLimit.
void FieldGridMain(uint3 id) { LiberaFluidReduce(id, 64, 32768); }
void FieldGridGpuMain(uint3 id) { LiberaFluidReduce(id, 256, 262144); }

void RenderColorMain(uint3 id)
{
    if (id.x >= uint(LIBERA_CONST(Grid).x) || id.y >= uint(LIBERA_CONST(Grid).y)) return;
    int2 cell = int2(id.xy);
    uint index = LiberaFluidIndex(cell);
    float4 dye = LiberaFluidLoad0(cell);
    float density = max(dye.w, 0.0);
    float alpha = 1.0 - LiberaMathExp(-density);
    float3 color = clamp(dye.xyz / max(density, 0.000001), float3(0, 0, 0), float3(1, 1, 1));
    float4 outputColor = float4(color * alpha, alpha);
    if (LiberaFluidModelId() == 1)
    {
        alpha = clamp(density, 0.0, 1.0) * LIBERA_CONST(Color).w;
        outputColor = float4(LIBERA_CONST(Color).xyz * alpha, alpha);
    }
    else if (LiberaFluidModelId() == 2)
    {
        float height = max(dye.x, 0.0);
        float shade = clamp(0.65 + (height - LIBERA_CONST(Model).z) / max(LIBERA_CONST(Model).z, 0.0001), 0.0, 1.0);
        alpha = (1.0 - LiberaMathExp(-height * 4.0)) * LIBERA_CONST(Color).w;
        outputColor = float4(LIBERA_CONST(Color).xyz * shade * alpha, alpha);
    }
    else if (LiberaFluidModelId() == 3)
    {
        float heat = max(dye.y - LIBERA_CONST(Reaction).y, 0.0);
        float emission = clamp(heat, 0.0, 4.0);
        color = clamp(float3(emission * 2.0, emission * 0.7, emission * 0.2), float3(0, 0, 0), float3(1, 1, 1));
        color = max(color, float3(0.12, 0.12, 0.12));
        alpha = 1.0 - LiberaMathExp(-(max(dye.z, 0.0) + heat * 0.25));
        outputColor = float4(color * alpha, alpha);
    }
    outputColor.rgb /= max(outputColor.a, 0.000001);
    LIBERA_INSERT(colorRow)
    LIBERA_STORE(Output, colorCell, outputColor);
}
