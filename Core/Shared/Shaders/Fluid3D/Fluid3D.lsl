// Fluid 3D (docs/design/fluid-3d.md): the 3D twin of Fluid 2D's smoke, combustion and
// side-view water. Collocated cell-centred velocity on a W x H x D grid of four-component cells,
// semi-Lagrangian advection, Jacobi pressure projection and closed walls on all six sides.
// Water keeps its fraction in State.w and pins the pressure of air cells to zero.
// Portable Libera shader source: see docs/design/shader-sdk.md.
//
// State layout: smoke x density; combustion x fuel, y temperature, z smoke, w reaction rate;
// water w fraction. Published (two vectors per cell): at the cell index xyz velocity (m/s, effect
// axes) and w density; at cells + index x temperature, y smoke, z water fraction.
LIBERA_DECLARATIONS

int3 LiberaFluid3DSize()
{
    return int3(LIBERA_CONST(Grid).xyz);
}

bool LiberaFluid3DInside(int3 cell)
{
    int3 n = LiberaFluid3DSize();
    return cell.x >= 0 && cell.y >= 0 && cell.z >= 0 && cell.x < n.x && cell.y < n.y && cell.z < n.z;
}

uint LiberaFluid3DIndex(int3 cell)
{
    int3 n = LiberaFluid3DSize();
    int3 c = clamp(cell, int3(0, 0, 0), n - int3(1, 1, 1));
    return uint(c.x) + uint(n.x) * (uint(c.y) + uint(n.y) * uint(c.z));
}

float3 LiberaFluid3DCellSize()
{
    return LIBERA_CONST(Domain).xyz / LIBERA_CONST(Grid).xyz;
}

// Cell centre in domain metres.
float3 LiberaFluid3DCentre(int3 cell)
{
    return (float3(cell) + float3(0.5, 0.5, 0.5)) * LiberaFluid3DCellSize();
}

float4 LiberaFluid3DLoad0(int3 cell)
{
    return LIBERA_LOAD(Read0, LiberaFluid3DIndex(cell));
}

float4 LiberaFluid3DLoad1(int3 cell)
{
    return LIBERA_LOAD(Read1, LiberaFluid3DIndex(cell));
}

// Velocity with the normal component reflected outside the walls (no flow through them).
float3 LiberaFluid3DWallVelocity0(int3 cell)
{
    float3 v = LiberaFluid3DLoad0(cell).xyz;
    int3 n = LiberaFluid3DSize();
    if (cell.x < 0 || cell.x >= n.x) v.x = -v.x;
    if (cell.y < 0 || cell.y >= n.y) v.y = -v.y;
    if (cell.z < 0 || cell.z >= n.z) v.z = -v.z;
    return v;
}

// Trilinear samples at a position in cell units (cell centres at integer + 0.5).
float4 LiberaFluid3DSample0(float3 position)
{
    float3 p = clamp(position - float3(0.5, 0.5, 0.5), float3(0.0, 0.0, 0.0), LIBERA_CONST(Grid).xyz - float3(1.0, 1.0, 1.0));
    int3 lower = int3(floor(p));
    float3 f = p - float3(lower);
    float4 c000 = LiberaFluid3DLoad0(lower);
    float4 c100 = LiberaFluid3DLoad0(lower + int3(1, 0, 0));
    float4 c010 = LiberaFluid3DLoad0(lower + int3(0, 1, 0));
    float4 c110 = LiberaFluid3DLoad0(lower + int3(1, 1, 0));
    float4 c001 = LiberaFluid3DLoad0(lower + int3(0, 0, 1));
    float4 c101 = LiberaFluid3DLoad0(lower + int3(1, 0, 1));
    float4 c011 = LiberaFluid3DLoad0(lower + int3(0, 1, 1));
    float4 c111 = LiberaFluid3DLoad0(lower + int3(1, 1, 1));
    float4 a = lerp(lerp(c000, c100, f.x), lerp(c010, c110, f.x), f.y);
    float4 b = lerp(lerp(c001, c101, f.x), lerp(c011, c111, f.x), f.y);
    return lerp(a, b, f.z);
}

float4 LiberaFluid3DSample1(float3 position)
{
    float3 p = clamp(position - float3(0.5, 0.5, 0.5), float3(0.0, 0.0, 0.0), LIBERA_CONST(Grid).xyz - float3(1.0, 1.0, 1.0));
    int3 lower = int3(floor(p));
    float3 f = p - float3(lower);
    float4 c000 = LiberaFluid3DLoad1(lower);
    float4 c100 = LiberaFluid3DLoad1(lower + int3(1, 0, 0));
    float4 c010 = LiberaFluid3DLoad1(lower + int3(0, 1, 0));
    float4 c110 = LiberaFluid3DLoad1(lower + int3(1, 1, 0));
    float4 c001 = LiberaFluid3DLoad1(lower + int3(0, 0, 1));
    float4 c101 = LiberaFluid3DLoad1(lower + int3(1, 0, 1));
    float4 c011 = LiberaFluid3DLoad1(lower + int3(0, 1, 1));
    float4 c111 = LiberaFluid3DLoad1(lower + int3(1, 1, 1));
    float4 a = lerp(lerp(c000, c100, f.x), lerp(c010, c110, f.x), f.y);
    float4 b = lerp(lerp(c001, c101, f.x), lerp(c011, c111, f.x), f.y);
    return lerp(a, b, f.z);
}

// Smooth falloff of the source sphere at a cell (1 at the centre, 0 at the radius). Motion.w: 0 no source, 1 what is inside it has its speed,
// 2 it only pours (docs/design/fluid-sources.md).
float LiberaFluid3DSourceWeight(int3 cell)
{
    if (LIBERA_CONST(Motion).w < 0.5) return 0.0;
    float3 centre = LIBERA_CONST(Source).xyz * LIBERA_CONST(Domain).xyz;
    float radius = max(LIBERA_CONST(Source).w, 0.000001);
    float d = length(LiberaFluid3DCentre(cell) - centre) / radius;
    float t = saturate(1.0 - d);
    return t * t * (3.0 - 2.0 * t);
}

// The same source for water, which it pours with an edge of little more than one cell. A wider edge would be spray, and air that falls with it, and both
// would carry air into a pool below.
float LiberaFluid3DPourWeight(float weight)
{
    float3 h = LiberaFluid3DCellSize();
    float edge = max(LIBERA_CONST(Source).w / (2.0 * min(min(h.x, h.y), h.z)), 1.0);
    return weight > 0.0 ? saturate(0.5 + (weight - 0.5) * edge) : 0.0;
}

uint LiberaFluid3DModelKind()
{
    return uint(LIBERA_CONST(Model).x + 0.5);
}

// The value the fluid carries as density: smoke, combustion smoke or water fraction.
float LiberaFluid3DDensity(float4 state)
{
    uint model = LiberaFluid3DModelKind();
    if (model == 1u) return state.z;
    if (model == 2u) return min(state.w, 1.0);
    return state.x;
}

bool LiberaFluid3DFinite3(float3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

// ---- Cell-force nodes: value noise with analytic derivatives (x value, yzw gradient).
float LiberaFluid3DCorner(int3 cell, uint seed)
{
    uint value = LiberaGpuHash(uint(cell.x) ^ LiberaGpuHash(uint(cell.y) ^ LiberaGpuHash(uint(cell.z) ^ LiberaGpuHash(seed))));
    return float(value & 0x00ffffffu) / 8388607.5 - 1.0;
}

float4 LiberaFluid3DNoise(float3 position, uint seed)
{
    if (max(max(abs(position.x), abs(position.y)), abs(position.z)) > 1048576.0) return float4(0.0, 0.0, 0.0, 0.0);
    float3 lower = floor(position);
    float3 f = position - lower;
    int3 c = int3(lower);
    float3 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float3 dt = 30.0 * f * f * (f - 1.0) * (f - 1.0);
    float a = LiberaFluid3DCorner(c, seed);
    float b = LiberaFluid3DCorner(c + int3(1, 0, 0), seed);
    float cc = LiberaFluid3DCorner(c + int3(0, 1, 0), seed);
    float d = LiberaFluid3DCorner(c + int3(1, 1, 0), seed);
    float e = LiberaFluid3DCorner(c + int3(0, 0, 1), seed);
    float g = LiberaFluid3DCorner(c + int3(1, 0, 1), seed);
    float h = LiberaFluid3DCorner(c + int3(0, 1, 1), seed);
    float k = LiberaFluid3DCorner(c + int3(1, 1, 1), seed);
    float k1 = b - a, k2 = cc - a, k3 = e - a, k4 = a - b - cc + d;
    float k5 = a - cc - e + h, k6 = a - b - e + g, k7 = -a + b + cc - d + e - g - h + k;
    float value = a + k1 * t.x + k2 * t.y + k3 * t.z + k4 * t.x * t.y + k5 * t.y * t.z + k6 * t.z * t.x + k7 * t.x * t.y * t.z;
    float3 gradient = dt * float3(
        k1 + k4 * t.y + k6 * t.z + k7 * t.y * t.z,
        k2 + k5 * t.z + k4 * t.x + k7 * t.z * t.x,
        k3 + k6 * t.x + k5 * t.y + k7 * t.x * t.y);
    return float4(value, gradient);
}

float3 LiberaFluid3DAuthoredForce(int3 cell, float density, float temperature)
{
    float3 position = LiberaFluid3DCentre(cell) - 0.5 * LIBERA_CONST(Domain).xyz;
    float simulationTime = LIBERA_CONST(Time).x;
    int count = int(LIBERA_CONST(Time).y);
    float3 total = float3(0.0, 0.0, 0.0);
    float3 values[8];
    LIBERA_UNROLL for (int reset = 0; reset < 8; ++reset) values[reset] = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int node = 0; node < 8; ++node)
    {
        if (node >= count) break;
        float4 info = LIBERA_LOAD(Nodes, uint(node) * 4u);
        float4 noise = LIBERA_LOAD(Nodes, uint(node) * 4u + 1u);
        float4 animation = LIBERA_LOAD(Nodes, uint(node) * 4u + 2u);
        float strength = LIBERA_LOAD(Nodes, uint(node) * 4u + 3u).x;
        int kind = int(info.x + 0.5);
        int inputA = int(animation.y + 0.5) - 1;
        int inputB = int(animation.z + 0.5) - 1;
        float3 a = float3(0.0, 0.0, 0.0);
        float3 b = float3(0.0, 0.0, 0.0);
        LIBERA_UNROLL for (int pick = 0; pick < 8; ++pick)
        {
            if (pick == inputA && pick < node) a = values[pick];
            if (pick == inputB && pick < node) b = values[pick];
        }
        float3 result = float3(0.0, 0.0, 0.0);
        if (kind == 0) result = info.yzw * strength;
        else if (kind == 11) result = info.yzw * (strength * LiberaFluid3DSourceWeight(cell));
        else if (kind == 3) result = position;
        else if (kind == 4) result = float3(simulationTime, simulationTime, simulationTime);
        else if (kind == 5) result = float3(density, density, density);
        else if (kind == 6) result = float3(temperature, temperature, temperature);
        else if (kind == 7) result = (a + b) * strength;
        else if (kind == 8) result = (a * b) * strength;
        else if (kind == 9) result = LiberaMathSin3(a) * strength;
        else if (kind == 10)
        {
            float3 t = saturate((a - info.y) / max(info.z - info.y, 0.000001));
            result = t * t * (3.0 - 2.0 * t) * strength;
        }
        else if (kind == 1 || kind == 2)
        {
            float3 noisePosition = inputA >= 0 ? a : position;
            float noiseTime = inputB >= 0 ? b.x : simulationTime;
            float3 animated = noisePosition + noiseTime * animation.x * float3(1.0, 0.61803399, 0.38196601);
            float3 force = float3(0.0, 0.0, 0.0);
            float weight = 0.0;
            float amplitude = 1.0;
            float frequency = noise.x;
            LIBERA_LOOP for (int octave = 0; octave < 8; ++octave)
            {
                if (octave >= int(noise.z + 0.5)) break;
                uint seed = LiberaGpuHash(uint(noise.y) ^ uint(octave));
                float3 q = animated * frequency;
                float4 nx = LiberaFluid3DNoise(q, seed);
                float4 ny = LiberaFluid3DNoise(q, seed ^ 0x9e3779b9u);
                float4 nz = LiberaFluid3DNoise(q, seed ^ 0x7f4a7c15u);
                // Curl of the potential (nx, ny, nz), or the three noise values themselves.
                if (kind == 2) force += amplitude * frequency * float3(nz.z - ny.w, nx.w - nz.y, ny.y - nx.z);
                else force += amplitude * float3(nx.x, ny.x, nz.x);
                weight += amplitude;
                amplitude *= noise.w;
                frequency *= 2.0;
            }
            result = strength * force / max(weight, 0.000001);
        }
        values[node] = result;
        if (animation.w > 0.5) total += result;
    }
    return total;
}

// Pushed by (docs/design/fluid-fields.md section 6): the Force of a Field at the cell centre, returned in domain axes.
float3 LiberaFluid3DPush(int3 cell)
{
    int field = int(LIBERA_CONST(Time).z + 0.5); // its index plus 1, 0 for none
    if (field <= 0 || LIBERA_CONST(WorldFieldWordCount) == 0u) return float3(0.0, 0.0, 0.0);
    float3 effectPosition = LIBERA_TRANSFORM(DomainToEffect, float4(LiberaFluid3DCentre(cell), 1.0)).xyz;
    // One call site for the World Field read (#195): each inlined copy costs minutes of shader compile.
    float3 push = LiberaWorldFieldRead(uint(field - 1), 10u, effectPosition).xyz;
    float3 domainForce = LIBERA_TRANSFORM(EffectToDomain, float4(push, 0.0)).xyz;
    return LiberaFluid3DFinite3(domainForce) ? domainForce : float3(0.0, 0.0, 0.0);
}

// Filled by (docs/design/fluid-fill.md): noise takes from the edge of a shape only. Where the Field is 1 nothing is missing, where it is 0 nothing comes.
float LiberaFluid3DEaten(float amount, float3 position)
{
    float4 fill = LIBERA_CONST(Fill);
    if (!isfinite(amount) || amount <= 0.0) return 0.0;
    if (amount >= 1.0 || fill.z <= 0.0) return amount;
    float sum = 0.0;
    float weight = 1.0;
    float3 q = position / fill.w;
    LIBERA_LOOP for (int octave = 0; octave < 3; ++octave)
    {
        sum += weight * LiberaFluid3DNoise(q, LiberaGpuHash(uint(octave) + 1u)).x;
        weight *= 0.5;
        q = q * 2.0;
    }
    float eaten = fill.z * saturate(0.5 + 0.5 * sum / 1.75);
    return saturate((amount - eaten) / max(1.0 - eaten, 0.0001));
}

float3 LiberaFluid3DCurl0(int3 cell)
{
    float3 h = LiberaFluid3DCellSize();
    float3 xp = LiberaFluid3DWallVelocity0(cell + int3(1, 0, 0));
    float3 xn = LiberaFluid3DWallVelocity0(cell - int3(1, 0, 0));
    float3 yp = LiberaFluid3DWallVelocity0(cell + int3(0, 1, 0));
    float3 yn = LiberaFluid3DWallVelocity0(cell - int3(0, 1, 0));
    float3 zp = LiberaFluid3DWallVelocity0(cell + int3(0, 0, 1));
    float3 zn = LiberaFluid3DWallVelocity0(cell - int3(0, 0, 1));
    return float3(
        (yp.z - yn.z) / (2.0 * h.y) - (zp.y - zn.y) / (2.0 * h.z),
        (zp.x - zn.x) / (2.0 * h.z) - (xp.z - xn.z) / (2.0 * h.x),
        (xp.y - xn.y) / (2.0 * h.x) - (yp.x - yn.x) / (2.0 * h.y));
}

// ---- Water (docs/design/fluid-water.md). It changes its cell only as an amount through a side, in whole parts of 2^-23, the step of a float between
// 1 and 2: what one cell gives is what the other one gets, to the last bit. A cell can hold a little more than 1 for a short time.
float LiberaFluid3DWaterWhole(float amount)
{
    return floor(amount * 8388608.0) / 8388608.0;
}

// 1 over the way from the centre of a water cell to the surface, in cells, where its neighbour is air; 1 between two water cells.
float LiberaFluid3DWaterNear(float a, float b)
{
    float most = max(a, b), least = min(a, b);
    if (most < 0.5 || least >= 0.5) return 1.0;
    return (most - least) / max(most - 0.5, 0.1 * (most - least));
}

// Read0 velocity with the fraction, Read1 pressure: the rise of the pressure across the sides after (offset 1) or before (-1) a cell, per metre.
float3 LiberaFluid3DWaterSlope(int3 cell, int offset)
{
    float f = LiberaFluid3DLoad0(cell).w, p = LiberaFluid3DLoad1(cell).x;
    int3 x = cell + int3(offset, 0, 0), y = cell + int3(0, offset, 0), z = cell + int3(0, 0, offset);
    return float3((LiberaFluid3DLoad1(x).x - p) * LiberaFluid3DWaterNear(f, LiberaFluid3DLoad0(x).w),
        (LiberaFluid3DLoad1(y).x - p) * LiberaFluid3DWaterNear(f, LiberaFluid3DLoad0(y).w),
        (LiberaFluid3DLoad1(z).x - p) * LiberaFluid3DWaterNear(f, LiberaFluid3DLoad0(z).w)) * float(offset) / LiberaFluid3DCellSize();
}

// Read1 what WaterSides wrote: the speed through the far side of a cell along an axis. No water passes a wall.
float LiberaFluid3DWaterSide(int3 cell, int axis)
{
    if (cell.x < 0 || cell.y < 0 || cell.z < 0) return 0.0;
    float3 v = LiberaFluid3DLoad1(cell).xyz;
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

// The water of a cell, less where more than all of it would leave in one step.
float LiberaFluid3DWaterLeave(int3 cell)
{
    float3 r = LIBERA_CONST(Grid).w / LiberaFluid3DCellSize();
    float3 beyond = LiberaFluid3DLoad1(cell).xyz;
    float all = (max(beyond.x, 0.0) + max(-LiberaFluid3DWaterSide(cell - int3(1, 0, 0), 0), 0.0)) * r.x +
        (max(beyond.y, 0.0) + max(-LiberaFluid3DWaterSide(cell - int3(0, 1, 0), 1), 0.0)) * r.y +
        (max(beyond.z, 0.0) + max(-LiberaFluid3DWaterSide(cell - int3(0, 0, 1), 2), 0.0)) * r.z;
    return max(LiberaFluid3DLoad0(cell).w, 0.0) / max(all, 1.0);
}

// What passes from cell a to b, its neighbour, when this share of a cell goes through their side; a cell takes in only what fits under twice its volume.
float LiberaFluid3DWaterPass(int3 a, int3 b, float share)
{
    if (!LiberaFluid3DInside(a) || !LiberaFluid3DInside(b)) return 0.0;
    int3 from = share > 0.0 ? a : b;
    int3 to = share > 0.0 ? b : a;
    float amount = LiberaFluid3DWaterWhole(min(abs(share) * LiberaFluid3DWaterLeave(from), max(2.0 - LiberaFluid3DLoad0(to).w, 0.0) / 6.0));
    return share > 0.0 ? amount : -amount;
}

// What the sharpening moves from cell a to b, its neighbour along an axis (xyz the slope of the water, w its amount): towards more water, against a
// spread that keeps the surface about two cells thick. Water sinks through air below it (`sink`), so no bubble stays in a pool.
float LiberaFluid3DWaterGather(float4 a, float4 b, int axis, float reach, float strength, float speed, float sink)
{
    float3 slope = 0.5 * (a.xyz + b.xyz);
    float size = length(slope);
    float fa = saturate(a.w), fb = saturate(b.w);
    float moved = 0.0;
    if (size > 0.001)
    {
        float3 n = slope / size;
        float along = axis == 0 ? n.x : (axis == 1 ? n.y : n.z);
        float beside = size - along * (axis == 0 ? slope.x : (axis == 1 ? slope.y : slope.z));
        moved = min(0.3, strength * speed) * along *
            (0.5 * (fa * (1.0 - fa) + fb * (1.0 - fb)) - 0.3 * ((fb - fa) * reach * along + beside));
    }
    moved -= 0.25 * strength * LIBERA_CONST(Time).w * sink * min(fb, 1.0 - fa);
    if (moved > 0.0) moved = min(moved, min(fa, 1.0 - fb) / 6.0);
    else moved = -min(-moved, min(fb, 1.0 - fa) / 6.0);
    moved = moved * reach + (max(a.w - 1.0, 0.0) - max(b.w - 1.0, 0.0)) / 6.0;
    return moved > 0.0 ? LiberaFluid3DWaterWhole(moved) : -LiberaFluid3DWaterWhole(-moved);
}

// The velocity of a cell of water times its fraction, and the fraction; of air: nothing.
float4 LiberaFluid3DWaterCarried(int3 cell)
{
    float f = LiberaFluid3DLoad1(cell).w;
    return f < 0.5 ? float4(0.0, 0.0, 0.0, 0.0) : float4(LiberaFluid3DLoad0(cell).xyz * f, f);
}

LIBERA_KERNELS

void ClearMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(0.0, 0.0, 0.0, 0.0));
}

// Fills the cells below the initial level with water (State.w = 1).
void InitializeWaterMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float level = LIBERA_CONST(Model).z * LIBERA_CONST(Grid).y;
    float fraction = LiberaFluid3DWaterWhole(saturate(level - float(cell.y)));
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(0.0, 0.0, 0.0, fraction));
}

void AdvectVelocityMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float dt = LIBERA_CONST(Grid).w;
    float3 v = LiberaFluid3DLoad0(cell).xyz;
    float3 back = float3(cell) + float3(0.5, 0.5, 0.5) - dt * v / LiberaFluid3DCellSize();
    float3 advected = LiberaFluid3DSample0(back).xyz / (1.0 + dt * LIBERA_CONST(Motion).x);
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(LiberaFluid3DFinite3(advected) ? advected : float3(0.0, 0.0, 0.0), 0.0));
}

// Read0 velocity, Read1 state.
void ApplyForcesMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float dt = LIBERA_CONST(Grid).w;
    uint model = LiberaFluid3DModelKind();
    float3 v = LiberaFluid3DLoad0(cell).xyz;
    float4 state = LiberaFluid3DLoad1(cell);
    float density = LiberaFluid3DDensity(state);
    float temperature = model == 1u ? state.y : 0.0;
    float3 acceleration = float3(0.0, 0.0, 0.0);
    if (model == 2u)
    {
        // Water falls. The air beside its surface goes with it, at its speed: air that rests would brake the tip of a jet, and the tip
        // would open like a bell. Other air keeps its velocity for the projection to correct.
        bool falls = state.w > 0.01;
        if (state.w < 0.5)
        {
            int3 ex = int3(1, 0, 0), ey = int3(0, 1, 0), ez = int3(0, 0, 1);
            float4 water = (LiberaFluid3DWaterCarried(cell + ex) + LiberaFluid3DWaterCarried(cell - ex)) +
                (LiberaFluid3DWaterCarried(cell + ey) + LiberaFluid3DWaterCarried(cell - ey)) + (LiberaFluid3DWaterCarried(cell + ez) + LiberaFluid3DWaterCarried(cell - ez));
            if (water.w > 0.0)
            {
                falls = true;
                v = (v * state.w + water.xyz) / (state.w + water.w);
            }
        }
        if (falls) acceleration.y -= LIBERA_CONST(Model).y;
    }
    else
    {
        float lift = model == 1u ? temperature : density;
        acceleration.y += LIBERA_CONST(Motion).z * lift;
    }
    // Vorticity confinement: push along N x curl, N towards stronger vorticity.
    float confinement = LIBERA_CONST(Domain).w;
    if (confinement > 0.0)
    {
        float3 h = LiberaFluid3DCellSize();
        float3 omega = LiberaFluid3DCurl0(cell);
        float3 gradient = float3(
            (length(LiberaFluid3DCurl0(cell + int3(1, 0, 0))) - length(LiberaFluid3DCurl0(cell - int3(1, 0, 0)))) / (2.0 * h.x),
            (length(LiberaFluid3DCurl0(cell + int3(0, 1, 0))) - length(LiberaFluid3DCurl0(cell - int3(0, 1, 0)))) / (2.0 * h.y),
            (length(LiberaFluid3DCurl0(cell + int3(0, 0, 1))) - length(LiberaFluid3DCurl0(cell - int3(0, 0, 1)))) / (2.0 * h.z));
        float magnitude = length(gradient);
        if (magnitude > 0.00001)
        {
            float3 n = gradient / magnitude;
            acceleration += confinement * min(min(h.x, h.y), h.z) * cross(n, omega);
        }
    }
    acceleration += LiberaFluid3DAuthoredForce(cell, density, temperature);
    acceleration += LiberaFluid3DPush(cell);
    v += dt * acceleration;
    float weight = LiberaFluid3DSourceWeight(cell);
    if (model == 2u) weight = LiberaFluid3DPourWeight(weight);
    if (weight > 0.0 && LIBERA_CONST(Motion).w < 1.5) v = lerp(v, LIBERA_CONST(SourceVelocity).xyz, weight);
    if (model == 2u)
    {
        float speed = length(v);
        float limit = LIBERA_CONST(Time).w;
        if (speed > limit) v *= limit / speed;
    }
    // The projection of water needs its fraction beside the velocity.
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(LiberaFluid3DFinite3(v) ? v : float3(0.0, 0.0, 0.0), model == 2u ? state.w : 0.0));
}

// Read0 velocity, Read1 state. Writes x divergence, y where pressure is solved: 1, and for water what the pressure is divided by, with the surface where
// it stands inside the cells, or 0 for air. A water cell that is too full pushes.
void DivergenceMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float3 h = LiberaFluid3DCellSize();
    float divergence =
        (LiberaFluid3DWallVelocity0(cell + int3(1, 0, 0)).x - LiberaFluid3DWallVelocity0(cell - int3(1, 0, 0)).x) / (2.0 * h.x) +
        (LiberaFluid3DWallVelocity0(cell + int3(0, 1, 0)).y - LiberaFluid3DWallVelocity0(cell - int3(0, 1, 0)).y) / (2.0 * h.y) +
        (LiberaFluid3DWallVelocity0(cell + int3(0, 0, 1)).z - LiberaFluid3DWallVelocity0(cell - int3(0, 0, 1)).z) / (2.0 * h.z);
    float solved = 1.0;
    if (LiberaFluid3DModelKind() == 2u)
    {
        int3 ex = int3(1, 0, 0), ey = int3(0, 1, 0), ez = int3(0, 0, 1);
        float f = LiberaFluid3DLoad1(cell).w;
        divergence -= min(0.5 * max(f - 1.0, 0.0), 0.5) / LIBERA_CONST(Grid).w;
        solved = f < 0.5 ? 0.0 :
            (LiberaFluid3DWaterNear(f, LiberaFluid3DLoad1(cell + ex).w) + LiberaFluid3DWaterNear(f, LiberaFluid3DLoad1(cell - ex).w)) / (h.x * h.x) +
            (LiberaFluid3DWaterNear(f, LiberaFluid3DLoad1(cell + ey).w) + LiberaFluid3DWaterNear(f, LiberaFluid3DLoad1(cell - ey).w)) / (h.y * h.y) +
            (LiberaFluid3DWaterNear(f, LiberaFluid3DLoad1(cell + ez).w) + LiberaFluid3DWaterNear(f, LiberaFluid3DLoad1(cell - ez).w)) / (h.z * h.z);
    }
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(isfinite(divergence) ? divergence : 0.0, solved, 0.0, 0.0));
}

// Read0 pressure, Read1 divergence. Walls are Neumann (the outside copies this cell).
void JacobiMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float4 d = LiberaFluid3DLoad1(cell);
    if (d.y <= 0.0)
    {
        LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(0.0, 0.0, 0.0, 0.0));
        return;
    }
    float3 h = LiberaFluid3DCellSize();
    float3 w = float3(1.0, 1.0, 1.0) / (h * h);
    float p = LiberaFluid3DLoad0(cell).x;
    float xp = LiberaFluid3DInside(cell + int3(1, 0, 0)) ? LiberaFluid3DLoad0(cell + int3(1, 0, 0)).x : p;
    float xn = LiberaFluid3DInside(cell - int3(1, 0, 0)) ? LiberaFluid3DLoad0(cell - int3(1, 0, 0)).x : p;
    float yp = LiberaFluid3DInside(cell + int3(0, 1, 0)) ? LiberaFluid3DLoad0(cell + int3(0, 1, 0)).x : p;
    float yn = LiberaFluid3DInside(cell - int3(0, 1, 0)) ? LiberaFluid3DLoad0(cell - int3(0, 1, 0)).x : p;
    float zp = LiberaFluid3DInside(cell + int3(0, 0, 1)) ? LiberaFluid3DLoad0(cell + int3(0, 0, 1)).x : p;
    float zn = LiberaFluid3DInside(cell - int3(0, 0, 1)) ? LiberaFluid3DLoad0(cell - int3(0, 0, 1)).x : p;
    float next = ((xp + xn) * w.x + (yp + yn) * w.y + (zp + zn) * w.z - d.x) /
        (LiberaFluid3DModelKind() == 2u ? d.y : 2.0 * (w.x + w.y + w.z));
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(isfinite(next) ? next : 0.0, 0.0, 0.0, 0.0));
}

// Read0 velocity, Read1 pressure.
void ProjectVelocityMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float3 h = LiberaFluid3DCellSize();
    float p = LiberaFluid3DLoad1(cell).x;
    float xp = LiberaFluid3DInside(cell + int3(1, 0, 0)) ? LiberaFluid3DLoad1(cell + int3(1, 0, 0)).x : p;
    float xn = LiberaFluid3DInside(cell - int3(1, 0, 0)) ? LiberaFluid3DLoad1(cell - int3(1, 0, 0)).x : p;
    float yp = LiberaFluid3DInside(cell + int3(0, 1, 0)) ? LiberaFluid3DLoad1(cell + int3(0, 1, 0)).x : p;
    float yn = LiberaFluid3DInside(cell - int3(0, 1, 0)) ? LiberaFluid3DLoad1(cell - int3(0, 1, 0)).x : p;
    float zp = LiberaFluid3DInside(cell + int3(0, 0, 1)) ? LiberaFluid3DLoad1(cell + int3(0, 0, 1)).x : p;
    float zn = LiberaFluid3DInside(cell - int3(0, 0, 1)) ? LiberaFluid3DLoad1(cell - int3(0, 0, 1)).x : p;
    float3 v = LiberaFluid3DLoad0(cell).xyz - float3((xp - xn) / (2.0 * h.x), (yp - yn) / (2.0 * h.y), (zp - zn) / (2.0 * h.z));
    if (LiberaFluid3DModelKind() == 2u)
    {
        float3 share = float3(0.5, 0.5, 0.5);
        if (LiberaFluid3DLoad0(cell).w < 0.5)
        {
            // Air beside the surface moves with the water: it takes all of the pressure of its one wet side, not half.
            int3 ex = int3(1, 0, 0), ey = int3(0, 1, 0), ez = int3(0, 0, 1);
            share = float3(min(LiberaFluid3DLoad0(cell + ex).w, LiberaFluid3DLoad0(cell - ex).w) < 0.5 ? 1.0 : 0.5,
                min(LiberaFluid3DLoad0(cell + ey).w, LiberaFluid3DLoad0(cell - ey).w) < 0.5 ? 1.0 : 0.5,
                min(LiberaFluid3DLoad0(cell + ez).w, LiberaFluid3DLoad0(cell - ez).w) < 0.5 ? 1.0 : 0.5);
        }
        v = LiberaFluid3DLoad0(cell).xyz - (LiberaFluid3DWaterSlope(cell, 1) + LiberaFluid3DWaterSlope(cell, -1)) * share;
    }
    // Closed walls: no velocity into the wall at the boundary cells.
    int3 n = LiberaFluid3DSize();
    if ((cell.x == 0 && v.x < 0.0) || (cell.x == n.x - 1 && v.x > 0.0)) v.x = 0.0;
    if ((cell.y == 0 && v.y < 0.0) || (cell.y == n.y - 1 && v.y > 0.0)) v.y = 0.0;
    if ((cell.z == 0 && v.z < 0.0) || (cell.z == n.z - 1 && v.z > 0.0)) v.z = 0.0;
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(LiberaFluid3DFinite3(v) ? v : float3(0.0, 0.0, 0.0), 0.0));
}

// Read0 state, Read1 projected velocity. Transport, reaction and the source.
void AdvectStateMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float dt = LIBERA_CONST(Grid).w;
    uint model = LiberaFluid3DModelKind();
    float3 v = LiberaFluid3DLoad1(cell).xyz;
    float3 back = float3(cell) + float3(0.5, 0.5, 0.5) - dt * v / LiberaFluid3DCellSize();
    float4 state = LiberaFluid3DSample0(back);
    float weight = LiberaFluid3DSourceWeight(cell);
    float amount = LIBERA_CONST(SourceVelocity).w;
    float keep = 1.0 / (1.0 + dt * LIBERA_CONST(Motion).y);
    if (model == 1u)
    {
        float fuel = max(state.x, 0.0);
        float temperature = max(state.y, 0.0);
        float smoke = max(state.z, 0.0);
        float rate = temperature > LIBERA_CONST(Reaction).y ? LIBERA_CONST(Reaction).x : 0.0;
        float burned = min(fuel, rate * fuel * dt);
        fuel -= burned;
        temperature += LIBERA_CONST(Reaction).z * burned;
        smoke += burned;
        temperature /= 1.0 + dt * LIBERA_CONST(Reaction).w;
        smoke *= keep;
        fuel += amount * dt * weight;
        temperature = max(temperature, LIBERA_CONST(Model).w * weight);
        state = float4(fuel, temperature, smoke, dt > 0.0 ? burned / dt : 0.0);
    }
    else
    {
        state = float4(max(state.x, 0.0) * keep + amount * dt * weight, 0.0, 0.0, 0.0);
    }
    bool finite = isfinite(state.x) && isfinite(state.y) && isfinite(state.z) && isfinite(state.w);
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), finite ? state : float4(0.0, 0.0, 0.0, 0.0));
}

// Water in place of AdvectState, four passes. Read0 velocity with the forces and the fraction, Read1 pressure; Write0 (Divergence) the speed through
// the far side of the cell along x, y and z, and w the speed of its water.
void WaterSidesMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    int3 n = LiberaFluid3DSize();
    float3 v = LiberaFluid3DLoad0(cell).xyz;
    float3 after = LiberaFluid3DWaterSlope(cell, 1);
    float speed = length(v - 0.5 * (after + LiberaFluid3DWaterSlope(cell, -1)));
    float3 side = 0.5 * (v + float3(LiberaFluid3DLoad0(cell + int3(1, 0, 0)).x, LiberaFluid3DLoad0(cell + int3(0, 1, 0)).y,
        LiberaFluid3DLoad0(cell + int3(0, 0, 1)).z)) - after;
    if (cell.x == n.x - 1) side.x = 0.0;
    if (cell.y == n.y - 1) side.y = 0.0;
    if (cell.z == n.z - 1) side.z = 0.0;
    bool finite = LiberaFluid3DFinite3(side) && isfinite(speed);
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), finite ? float4(side, speed) : float4(0.0, 0.0, 0.0, 0.0));
}

// Read0 state, Read1 what WaterSides wrote; Write0 state scratch.
void MoveWaterMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float3 r = LIBERA_CONST(Grid).w / LiberaFluid3DCellSize();
    float volume = max(LiberaFluid3DLoad0(cell).w, 0.0);
    LIBERA_LOOP for (int side = 0; side < 6; ++side)
    {
        int axis = side / 2;
        int3 along = int3(axis == 0 ? 1 : 0, axis == 1 ? 1 : 0, axis == 2 ? 1 : 0);
        int3 a = side % 2 == 0 ? cell - along : cell;
        float passed = LiberaFluid3DWaterPass(a, a + along, LiberaFluid3DWaterSide(a, axis) * (axis == 0 ? r.x : (axis == 1 ? r.y : r.z)));
        volume += side % 2 == 0 ? passed : -passed;
    }
    volume = max(volume, LiberaFluid3DWaterWhole(saturate(LIBERA_CONST(SourceVelocity).w) * LiberaFluid3DPourWeight(LiberaFluid3DSourceWeight(cell))));
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(0.0, 0.0, 0.0, volume));
}

// Read0 the moved water; Write0 xyz the slope towards more water per cell, w the water.
void WaterNormalMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float3 slope = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int item = 0; item < 27; ++item)
    {
        int3 to = int3(item % 3 - 1, (item / 3) % 3 - 1, item / 9 - 1);
        float weight = (to.x == 0 ? 2.0 : 1.0) * (to.y == 0 ? 2.0 : 1.0) * (to.z == 0 ? 2.0 : 1.0);
        slope += float3(to) * (weight * saturate(LiberaFluid3DLoad0(cell + to).w));
    }
    float3 h = LiberaFluid3DCellSize();
    slope = slope * (1.0 / 64.0) * (float3(1.0, 1.0, 1.0) * min(min(h.x, h.y), h.z) / h);
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(slope, LiberaFluid3DLoad0(cell).w));
}

// Read0 what WaterNormal wrote, Read1 what WaterSides wrote; Write0 state scratch.
void SharpenWaterMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float3 h = LiberaFluid3DCellSize();
    float finest = min(min(h.x, h.y), h.z);
    float strength = 2.0 * LIBERA_CONST(Grid).w / finest;
    float4 here = LiberaFluid3DLoad0(cell);
    float fast = LiberaFluid3DLoad1(cell).w;
    float volume = here.w;
    LIBERA_LOOP for (int side = 0; side < 6; ++side)
    {
        int axis = side / 2;
        int step = side % 2 == 0 ? -1 : 1;
        int3 to = cell + int3(axis == 0 ? step : 0, axis == 1 ? step : 0, axis == 2 ? step : 0);
        if (!LiberaFluid3DInside(to)) continue;
        float reach = finest / (axis == 0 ? h.x : (axis == 1 ? h.y : h.z));
        float4 there = LiberaFluid3DLoad0(to);
        float speed = 0.5 * (fast + LiberaFluid3DLoad1(to).w);
        // The water under the lower one of the two cells; the floor counts as water.
        float sink = axis == 1 ? saturate(LiberaFluid3DLoad0(cell - int3(0, step < 0 ? 2 : 1, 0)).w) : 0.0;
        float sign = step < 0 ? 1.0 : -1.0;
        float4 lower = there, upper = here;
        if (step > 0) { lower = here; upper = there; }
        volume += sign * LiberaFluid3DWaterGather(lower, upper, axis, reach, strength, speed, sink);
    }
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(0.0, 0.0, 0.0, max(volume, 0.0)));
}

void PublishMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    uint index = LiberaFluid3DIndex(cell);
    LIBERA_STORE(Write0, index, LIBERA_LOAD(Read0, index));
    LIBERA_STORE(Write1, index, LIBERA_LOAD(Read1, index));
}

// Write0 the state of smoke: the density of the Field that fills it, which is its influence when it is no fluid.
void FillMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float3 centre = LiberaFluid3DCentre(cell);
    int field = int(LIBERA_CONST(Fill).x + 0.5); // its index plus 1, 0 for none
    float amount = 0.0;
    if (field > 0 && LIBERA_CONST(WorldFieldWordCount) != 0u)
    {
        float3 effectPosition = LIBERA_TRANSFORM(DomainToEffect, float4(centre, 1.0)).xyz;
        amount = LiberaWorldFieldRead(uint(field - 1), 31u, effectPosition).x;
    }
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(LIBERA_CONST(Fill).y * LiberaFluid3DEaten(amount, centre), 0.0, 0.0, 0.0));
}

uint LiberaFluid3DCellCount()
{
    int3 n = LiberaFluid3DSize();
    return uint(n.x) * uint(n.y) * uint(n.z);
}

// Read0 velocity, Read1 state; Write0 Published.
void OutputMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    uint index = LiberaFluid3DIndex(cell);
    float4 state = LIBERA_LOAD(Read1, index);
    uint model = LiberaFluid3DModelKind();
    // Published velocity is in effect axes: GPU particles read it without the domain matrix.
    float3 velocity = LIBERA_TRANSFORM(DomainToEffect, float4(LIBERA_LOAD(Read0, index).xyz, 0.0)).xyz;
    LIBERA_STORE(Write0, index, float4(LiberaFluid3DFinite3(velocity) ? velocity : float3(0.0, 0.0, 0.0), LiberaFluid3DDensity(state)));
    LIBERA_STORE(Write0, LiberaFluid3DCellCount() + index, float4(model == 1u ? state.y : 0.0, model == 1u ? state.z : (model == 0u ? state.x : 0.0),
        model == 2u ? min(state.w, 1.0) : 0.0, 0.0));
}

// Fluid Field (field-kinds.md §7.1): the coarse factor f, the smallest that keeps every axis and the grid within
// their most cells (liberafx::gpu::fluidFieldFactor).
uint LiberaFluid3DFieldFactor(int axisCells, int cells)
{
    int3 n = LiberaFluid3DSize();
    LIBERA_LOOP for (int f = 1; f < 1024; ++f)
    {
        int3 c = (n + int3(f - 1, f - 1, f - 1)) / f;
        if (c.x <= axisCells && c.y <= axisCells && c.z <= axisCells && c.x * c.y * c.z <= cells) return uint(f);
    }
    return 1024u;
}

// Read0 velocity, Read1 state; Write0 the coarse grid: each coarse cell the mean of its f^3 fine
// cells (domain-axis velocity, density and temperature packed), at index x + cx * (y + cy * z).
void LiberaFluid3DReduce(uint3 id, int axisCells, int cells)
{
    int f = int(LiberaFluid3DFieldFactor(axisCells, cells));
    int3 n = LiberaFluid3DSize();
    int3 coarse = (n + int3(f - 1, f - 1, f - 1)) / f;
    int3 c = int3(id);
    if (c.x >= coarse.x || c.y >= coarse.y || c.z >= coarse.z) return;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float heat = 0.0;
    float count = 0.0;
    LIBERA_LOOP for (int z = 0; z < f; ++z)
        LIBERA_LOOP for (int y = 0; y < f; ++y)
            LIBERA_LOOP for (int x = 0; x < f; ++x)
            {
                int3 cell = c * f + int3(x, y, z);
                if (!LiberaFluid3DInside(cell)) continue;
                uint index = LiberaFluid3DIndex(cell);
                float4 state = LIBERA_LOAD(Read1, index);
                sum += float4(LIBERA_LOAD(Read0, index).xyz, LiberaFluid3DDensity(state));
                heat += LiberaFluid3DModelKind() == 1u ? state.y : 0.0; // as in Output
                count += 1.0;
            }
    float4 mean = sum / max(count, 1.0);
    bool finite = isfinite(mean.x) && isfinite(mean.y) && isfinite(mean.z) && isfinite(mean.w) && isfinite(heat);
    LIBERA_STORE(Write0, uint(c.x + coarse.x * (c.y + coarse.y * c.z)), finite
        ? float4(mean.xyz, LiberaWorldFieldPackDensity(mean.w, heat / max(count, 1.0))) : float4(0.0, 0.0, 0.0, 0.0));
}

// liberafx::gpu::kLbFluidFieldCpuLimit and kLbFluidFieldGpuLimit.
void FieldGridMain(uint3 id) { LiberaFluid3DReduce(id, 64, 32768); }
void FieldGridGpuMain(uint3 id) { LiberaFluid3DReduce(id, 256, 262144); }

// Read0 Published. Adds every cell denser than Threshold to the GpuFieldReduce table at its
// effect-space centre (Cell units, ±512 cells around the effect origin).
void CollectMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    if (LIBERA_LOAD(Read0, LiberaFluid3DIndex(cell)).w <= LIBERA_CONST(Threshold)) return;
    float3 position = LIBERA_TRANSFORM(DomainToEffect, float4(LiberaFluid3DCentre(cell), 1.0)).xyz;
    if (!LiberaFluid3DFinite3(position)) return;
    float3 scaled = position / LIBERA_CONST(Cell);
    float3 floored = floor(scaled);
    float3 grid = floored + 512.0;
    if (grid.x < 0.0 || grid.y < 0.0 || grid.z < 0.0 || grid.x >= 1024.0 || grid.y >= 1024.0 || grid.z >= 1024.0)
    {
        LIBERA_ATOMIC_ADD(Cells, 1u, 1u);
        return;
    }
    uint3 c = uint3(grid);
    uint key = c.x | (c.y << 10u) | (c.z << 20u);
    uint3 offset = min(uint3((scaled - floored) * 1024.0), uint3(1023u, 1023u, 1023u));
    uint slots = LIBERA_CONST(SlotCount);
    uint home = (key * 2654435761u) % slots;
    LIBERA_LOOP for (uint probe = 0u; probe < 16u; ++probe)
    {
        uint slot = (home + probe) % slots;
        uint base = 4u + slot * 5u;
        uint previous = LIBERA_ATOMIC_COMPARE_EXCHANGE(Cells, base, 0u, key + 1u);
        if (previous == 0u) LIBERA_ATOMIC_ADD(Cells, 0u, 1u);
        if (previous == 0u || previous == key + 1u)
        {
            LIBERA_ATOMIC_ADD(Cells, base + 1u, 1u);
            LIBERA_ATOMIC_ADD(Cells, base + 2u, offset.x);
            LIBERA_ATOMIC_ADD(Cells, base + 3u, offset.y);
            LIBERA_ATOMIC_ADD(Cells, base + 4u, offset.z);
            return;
        }
    }
    LIBERA_ATOMIC_ADD(Cells, 1u, 1u);
}
