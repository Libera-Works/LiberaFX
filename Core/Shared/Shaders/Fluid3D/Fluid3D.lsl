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

// Smooth falloff of the source sphere at a cell (1 at the centre, 0 at the radius).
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
    if (model == 2u) return state.w;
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

// World Field forces, sampled at the cell centre in effect space, returned in domain axes.
float3 LiberaFluid3DWorldForce(int3 cell)
{
    int count = int(LIBERA_CONST(Time).z);
    if (count <= 0 || LIBERA_CONST(WorldFieldWordCount) == 0u) return float3(0.0, 0.0, 0.0);
    float3 effectPosition = LIBERA_TRANSFORM(DomainToEffect, float4(LiberaFluid3DCentre(cell), 1.0)).xyz;
    float3 total = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int index = 0; index < 4; ++index)
    {
        if (index >= count) break;
        float4 force = LIBERA_LOAD(Nodes, 32u + uint(index));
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
    float3 domainForce = LIBERA_TRANSFORM(EffectToDomain, float4(total, 0.0)).xyz;
    return LiberaFluid3DFinite3(domainForce) ? domainForce : float3(0.0, 0.0, 0.0);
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
    float fraction = saturate(level - float(cell.y));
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
        // Water falls; air cells keep their velocity for the projection to correct.
        if (state.w > 0.01) acceleration.y -= LIBERA_CONST(Model).y;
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
    acceleration += LiberaFluid3DWorldForce(cell);
    v += dt * acceleration;
    float weight = LiberaFluid3DSourceWeight(cell);
    if (model == 2u) weight = LiberaFluid3DPourWeight(weight);
    if (weight > 0.0) v = lerp(v, LIBERA_CONST(SourceVelocity).xyz, weight);
    if (model == 2u)
    {
        float speed = length(v);
        float limit = LIBERA_CONST(Time).w;
        if (speed > limit) v *= limit / speed;
    }
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(LiberaFluid3DFinite3(v) ? v : float3(0.0, 0.0, 0.0), 0.0));
}

// Read0 velocity, Read1 state. Writes x divergence, y 1 where pressure is solved (water: liquid cells).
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
    if (LiberaFluid3DModelKind() == 2u) solved = LiberaFluid3DLoad1(cell).w >= 0.5 ? 1.0 : 0.0;
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), float4(isfinite(divergence) ? divergence : 0.0, solved, 0.0, 0.0));
}

// Read0 pressure, Read1 divergence. Walls are Neumann (the outside copies this cell).
void JacobiMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    float4 d = LiberaFluid3DLoad1(cell);
    if (d.y < 0.5)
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
    float next = ((xp + xn) * w.x + (yp + yn) * w.y + (zp + zn) * w.z - d.x) / (2.0 * (w.x + w.y + w.z));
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
    else if (model == 2u)
    {
        float fraction = saturate(state.w);
        // Sharpen the interface a little each step so the surface does not smear out.
        fraction = saturate(fraction + dt * 4.0 * fraction * (1.0 - fraction) * (fraction - 0.5));
        // The surface closes over air that is thinner than the grid can hold, such as beside a jet where it goes into a pool: fast in a cell between
        // two full ones, faster than the water may move, and slowly in a cell that is mostly enclosed. A level surface and gentle waves keep their place.
        float3 h = LiberaFluid3DCellSize();
        float3 lower = float3(LiberaFluid3DLoad0(cell - int3(1, 0, 0)).w, LiberaFluid3DLoad0(cell - int3(0, 1, 0)).w, LiberaFluid3DLoad0(cell - int3(0, 0, 1)).w);
        float3 upper = float3(LiberaFluid3DLoad0(cell + int3(1, 0, 0)).w, LiberaFluid3DLoad0(cell + int3(0, 1, 0)).w, LiberaFluid3DLoad0(cell + int3(0, 0, 1)).w);
        float3 between = min(lower, upper);
        float gap = max(max(max(between.x, between.y), between.z) - fraction - 0.1, 0.0) * 16.0;
        // At a level surface the six neighbours hold 4 x fraction + 1: only what they have more than that counts.
        float around = dot(lower + upper, float3(1.0, 1.0, 1.0));
        float hollow = min(max(around - 4.0 * fraction - 1.0, 0.0), max(around - 3.0, 0.0)) / 12.0;
        fraction += (1.0 - fraction) * saturate(dt * LIBERA_CONST(Time).w / min(min(h.x, h.y), h.z) * (gap + hollow));
        fraction = max(fraction, saturate(amount) * LiberaFluid3DPourWeight(weight));
        state = float4(0.0, 0.0, 0.0, fraction);
    }
    else
    {
        state = float4(max(state.x, 0.0) * keep + amount * dt * weight, 0.0, 0.0, 0.0);
    }
    bool finite = isfinite(state.x) && isfinite(state.y) && isfinite(state.z) && isfinite(state.w);
    LIBERA_STORE(Write0, LiberaFluid3DIndex(cell), finite ? state : float4(0.0, 0.0, 0.0, 0.0));
}

void PublishMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LiberaFluid3DInside(cell)) return;
    uint index = LiberaFluid3DIndex(cell);
    LIBERA_STORE(Write0, index, LIBERA_LOAD(Read0, index));
    LIBERA_STORE(Write1, index, LIBERA_LOAD(Read1, index));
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
        model == 2u ? state.w : 0.0, 0.0));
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
