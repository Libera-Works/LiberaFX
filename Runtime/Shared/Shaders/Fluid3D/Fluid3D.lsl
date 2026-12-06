// Fluid 3D (docs/design/fluid-3d.md): the 3D twin of Fluid 2D's smoke, combustion and
// side-view water. Collocated cell-centred velocity on a W x H x D grid of float4 cells,
// semi-Lagrangian advection, Jacobi pressure projection and closed walls on all six sides.
// Water keeps its fraction in State.w and pins the pressure of air cells to zero.
// Portable Libra shader source: see docs/design/shader-sdk.md.
//
// State layout: smoke x density; combustion x fuel, y temperature, z smoke, w reaction rate;
// water w fraction. Published (two float4 per cell): at the cell index xyz velocity (m/s, effect
// axes) and w density; at cells + index x temperature, y smoke, z water fraction.
LIBRA_DECLARATIONS
LIBRA_INSERT(worldField)

int3 LibraFluid3DSize()
{
    return int3(LIBRA_CONST(Grid).xyz);
}

bool LibraFluid3DInside(int3 cell)
{
    int3 n = LibraFluid3DSize();
    return cell.x >= 0 && cell.y >= 0 && cell.z >= 0 && cell.x < n.x && cell.y < n.y && cell.z < n.z;
}

uint LibraFluid3DIndex(int3 cell)
{
    int3 n = LibraFluid3DSize();
    int3 c = clamp(cell, int3(0, 0, 0), n - int3(1, 1, 1));
    return uint(c.x) + uint(n.x) * (uint(c.y) + uint(n.y) * uint(c.z));
}

float3 LibraFluid3DCellSize()
{
    return LIBRA_CONST(Domain).xyz / LIBRA_CONST(Grid).xyz;
}

// Cell centre in domain metres.
float3 LibraFluid3DCentre(int3 cell)
{
    return (float3(cell) + float3(0.5, 0.5, 0.5)) * LibraFluid3DCellSize();
}

float4 LibraFluid3DLoad0(int3 cell)
{
    return LIBRA_LOAD(Read0, LibraFluid3DIndex(cell));
}

float4 LibraFluid3DLoad1(int3 cell)
{
    return LIBRA_LOAD(Read1, LibraFluid3DIndex(cell));
}

// Velocity with the normal component reflected outside the walls (no flow through them).
float3 LibraFluid3DWallVelocity0(int3 cell)
{
    float3 v = LibraFluid3DLoad0(cell).xyz;
    int3 n = LibraFluid3DSize();
    if (cell.x < 0 || cell.x >= n.x) v.x = -v.x;
    if (cell.y < 0 || cell.y >= n.y) v.y = -v.y;
    if (cell.z < 0 || cell.z >= n.z) v.z = -v.z;
    return v;
}

// Trilinear samples at a position in cell units (cell centres at integer + 0.5).
float4 LibraFluid3DSample0(float3 position)
{
    float3 p = clamp(position - float3(0.5, 0.5, 0.5), float3(0.0, 0.0, 0.0), LIBRA_CONST(Grid).xyz - float3(1.0, 1.0, 1.0));
    int3 lower = int3(floor(p));
    float3 f = p - float3(lower);
    float4 c000 = LibraFluid3DLoad0(lower);
    float4 c100 = LibraFluid3DLoad0(lower + int3(1, 0, 0));
    float4 c010 = LibraFluid3DLoad0(lower + int3(0, 1, 0));
    float4 c110 = LibraFluid3DLoad0(lower + int3(1, 1, 0));
    float4 c001 = LibraFluid3DLoad0(lower + int3(0, 0, 1));
    float4 c101 = LibraFluid3DLoad0(lower + int3(1, 0, 1));
    float4 c011 = LibraFluid3DLoad0(lower + int3(0, 1, 1));
    float4 c111 = LibraFluid3DLoad0(lower + int3(1, 1, 1));
    float4 a = lerp(lerp(c000, c100, f.x), lerp(c010, c110, f.x), f.y);
    float4 b = lerp(lerp(c001, c101, f.x), lerp(c011, c111, f.x), f.y);
    return lerp(a, b, f.z);
}

float4 LibraFluid3DSample1(float3 position)
{
    float3 p = clamp(position - float3(0.5, 0.5, 0.5), float3(0.0, 0.0, 0.0), LIBRA_CONST(Grid).xyz - float3(1.0, 1.0, 1.0));
    int3 lower = int3(floor(p));
    float3 f = p - float3(lower);
    float4 c000 = LibraFluid3DLoad1(lower);
    float4 c100 = LibraFluid3DLoad1(lower + int3(1, 0, 0));
    float4 c010 = LibraFluid3DLoad1(lower + int3(0, 1, 0));
    float4 c110 = LibraFluid3DLoad1(lower + int3(1, 1, 0));
    float4 c001 = LibraFluid3DLoad1(lower + int3(0, 0, 1));
    float4 c101 = LibraFluid3DLoad1(lower + int3(1, 0, 1));
    float4 c011 = LibraFluid3DLoad1(lower + int3(0, 1, 1));
    float4 c111 = LibraFluid3DLoad1(lower + int3(1, 1, 1));
    float4 a = lerp(lerp(c000, c100, f.x), lerp(c010, c110, f.x), f.y);
    float4 b = lerp(lerp(c001, c101, f.x), lerp(c011, c111, f.x), f.y);
    return lerp(a, b, f.z);
}

// Smooth falloff of the source sphere at a cell (1 at the centre, 0 at the radius).
float LibraFluid3DSourceWeight(int3 cell)
{
    if (LIBRA_CONST(Motion).w < 0.5) return 0.0;
    float3 centre = LIBRA_CONST(Source).xyz * LIBRA_CONST(Domain).xyz;
    float radius = max(LIBRA_CONST(Source).w, 0.000001);
    float d = length(LibraFluid3DCentre(cell) - centre) / radius;
    float t = saturate(1.0 - d);
    return t * t * (3.0 - 2.0 * t);
}

uint LibraFluid3DModelKind()
{
    return uint(LIBRA_CONST(Model).x + 0.5);
}

// The value the fluid carries as density: smoke, combustion smoke or water fraction.
float LibraFluid3DDensity(float4 state)
{
    uint model = LibraFluid3DModelKind();
    if (model == 1u) return state.z;
    if (model == 2u) return state.w;
    return state.x;
}

bool LibraFluid3DFinite3(float3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

// ---- Cell-force nodes: value noise with analytic derivatives (x value, yzw gradient).
uint LibraFluid3DHash(uint value)
{
    value ^= value >> 16u; value *= 0x7feb352du;
    value ^= value >> 15u; value *= 0x846ca68bu;
    return value ^ (value >> 16u);
}

float LibraFluid3DCorner(int3 cell, uint seed)
{
    uint value = LibraFluid3DHash(uint(cell.x) ^ LibraFluid3DHash(uint(cell.y) ^ LibraFluid3DHash(uint(cell.z) ^ LibraFluid3DHash(seed))));
    return float(value & 0x00ffffffu) / 8388607.5 - 1.0;
}

float4 LibraFluid3DNoise(float3 position, uint seed)
{
    if (max(max(abs(position.x), abs(position.y)), abs(position.z)) > 1048576.0) return float4(0.0, 0.0, 0.0, 0.0);
    float3 lower = floor(position);
    float3 f = position - lower;
    int3 c = int3(lower);
    float3 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float3 dt = 30.0 * f * f * (f - 1.0) * (f - 1.0);
    float a = LibraFluid3DCorner(c, seed);
    float b = LibraFluid3DCorner(c + int3(1, 0, 0), seed);
    float cc = LibraFluid3DCorner(c + int3(0, 1, 0), seed);
    float d = LibraFluid3DCorner(c + int3(1, 1, 0), seed);
    float e = LibraFluid3DCorner(c + int3(0, 0, 1), seed);
    float g = LibraFluid3DCorner(c + int3(1, 0, 1), seed);
    float h = LibraFluid3DCorner(c + int3(0, 1, 1), seed);
    float k = LibraFluid3DCorner(c + int3(1, 1, 1), seed);
    float k1 = b - a, k2 = cc - a, k3 = e - a, k4 = a - b - cc + d;
    float k5 = a - cc - e + h, k6 = a - b - e + g, k7 = -a + b + cc - d + e - g - h + k;
    float value = a + k1 * t.x + k2 * t.y + k3 * t.z + k4 * t.x * t.y + k5 * t.y * t.z + k6 * t.z * t.x + k7 * t.x * t.y * t.z;
    float3 gradient = dt * float3(
        k1 + k4 * t.y + k6 * t.z + k7 * t.y * t.z,
        k2 + k5 * t.z + k4 * t.x + k7 * t.z * t.x,
        k3 + k6 * t.x + k5 * t.y + k7 * t.x * t.y);
    return float4(value, gradient);
}

float3 LibraFluid3DAuthoredForce(int3 cell, float density, float temperature)
{
    float3 position = LibraFluid3DCentre(cell) - 0.5 * LIBRA_CONST(Domain).xyz;
    float simulationTime = LIBRA_CONST(Time).x;
    int count = int(LIBRA_CONST(Time).y);
    float3 total = float3(0.0, 0.0, 0.0);
    float3 values[8];
    LIBRA_UNROLL for (int reset = 0; reset < 8; ++reset) values[reset] = float3(0.0, 0.0, 0.0);
    LIBRA_LOOP for (int node = 0; node < 8; ++node)
    {
        if (node >= count) break;
        float4 info = LIBRA_LOAD(Nodes, uint(node) * 4u);
        float4 noise = LIBRA_LOAD(Nodes, uint(node) * 4u + 1u);
        float4 animation = LIBRA_LOAD(Nodes, uint(node) * 4u + 2u);
        float strength = LIBRA_LOAD(Nodes, uint(node) * 4u + 3u).x;
        int kind = int(info.x + 0.5);
        int inputA = int(animation.y + 0.5) - 1;
        int inputB = int(animation.z + 0.5) - 1;
        float3 a = float3(0.0, 0.0, 0.0);
        float3 b = float3(0.0, 0.0, 0.0);
        LIBRA_UNROLL for (int pick = 0; pick < 8; ++pick)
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
        else if (kind == 9) result = sin(a) * strength;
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
            LIBRA_LOOP for (int octave = 0; octave < 8; ++octave)
            {
                if (octave >= int(noise.z + 0.5)) break;
                uint seed = LibraFluid3DHash(uint(noise.y) ^ uint(octave));
                float3 q = animated * frequency;
                float4 nx = LibraFluid3DNoise(q, seed);
                float4 ny = LibraFluid3DNoise(q, seed ^ 0x9e3779b9u);
                float4 nz = LibraFluid3DNoise(q, seed ^ 0x7f4a7c15u);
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
float3 LibraFluid3DWorldForce(int3 cell)
{
    int count = int(LIBRA_CONST(Time).z);
    if (count <= 0) return float3(0.0, 0.0, 0.0);
    float3 effectPosition = LIBRA_TRANSFORM(DomainToEffect, float4(LibraFluid3DCentre(cell), 1.0)).xyz;
    float3 total = float3(0.0, 0.0, 0.0);
    LIBRA_LOOP for (int index = 0; index < 4; ++index)
    {
        if (index >= count) break;
        float4 force = LIBRA_LOAD(Nodes, 32u + uint(index));
        uint field = uint(force.x + 0.5);
        float3 value = float3(0.0, 0.0, 0.0);
        if (force.y < 0.5) value = LibraFluid3DWorldField(field, 10u, effectPosition).xyz;
        else value = LibraFluid3DWorldField(field, 4u, effectPosition).xyz * LibraFluid3DWorldField(field, 0u, effectPosition).x;
        total += value * force.z;
    }
    float3 domainForce = LIBRA_TRANSFORM(EffectToDomain, float4(total, 0.0)).xyz;
    return LibraFluid3DFinite3(domainForce) ? domainForce : float3(0.0, 0.0, 0.0);
}

float3 LibraFluid3DCurl0(int3 cell)
{
    float3 h = LibraFluid3DCellSize();
    float3 xp = LibraFluid3DWallVelocity0(cell + int3(1, 0, 0));
    float3 xn = LibraFluid3DWallVelocity0(cell - int3(1, 0, 0));
    float3 yp = LibraFluid3DWallVelocity0(cell + int3(0, 1, 0));
    float3 yn = LibraFluid3DWallVelocity0(cell - int3(0, 1, 0));
    float3 zp = LibraFluid3DWallVelocity0(cell + int3(0, 0, 1));
    float3 zn = LibraFluid3DWallVelocity0(cell - int3(0, 0, 1));
    return float3(
        (yp.z - yn.z) / (2.0 * h.y) - (zp.y - zn.y) / (2.0 * h.z),
        (zp.x - zn.x) / (2.0 * h.z) - (xp.z - xn.z) / (2.0 * h.x),
        (xp.y - xn.y) / (2.0 * h.x) - (yp.x - yn.x) / (2.0 * h.y));
}

LIBRA_KERNELS

void ClearMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    LIBRA_STORE(Write0, LibraFluid3DIndex(cell), float4(0.0, 0.0, 0.0, 0.0));
}

// Fills the cells below the initial level with water (State.w = 1).
void InitializeWaterMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    float level = LIBRA_CONST(Model).z * LIBRA_CONST(Grid).y;
    float fraction = saturate(level - float(cell.y));
    LIBRA_STORE(Write0, LibraFluid3DIndex(cell), float4(0.0, 0.0, 0.0, fraction));
}

void AdvectVelocityMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    float dt = LIBRA_CONST(Grid).w;
    float3 v = LibraFluid3DLoad0(cell).xyz;
    float3 back = float3(cell) + float3(0.5, 0.5, 0.5) - dt * v / LibraFluid3DCellSize();
    float3 advected = LibraFluid3DSample0(back).xyz / (1.0 + dt * LIBRA_CONST(Motion).x);
    LIBRA_STORE(Write0, LibraFluid3DIndex(cell), float4(LibraFluid3DFinite3(advected) ? advected : float3(0.0, 0.0, 0.0), 0.0));
}

// Read0 velocity, Read1 state.
void ApplyForcesMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    float dt = LIBRA_CONST(Grid).w;
    uint model = LibraFluid3DModelKind();
    float3 v = LibraFluid3DLoad0(cell).xyz;
    float4 state = LibraFluid3DLoad1(cell);
    float density = LibraFluid3DDensity(state);
    float temperature = model == 1u ? state.y : 0.0;
    float3 acceleration = float3(0.0, 0.0, 0.0);
    if (model == 2u)
    {
        // Water falls; air cells keep their velocity for the projection to correct.
        if (state.w > 0.01) acceleration.y -= LIBRA_CONST(Model).y;
    }
    else
    {
        float lift = model == 1u ? temperature : density;
        acceleration.y += LIBRA_CONST(Motion).z * lift;
    }
    // Vorticity confinement: push along N x curl, N towards stronger vorticity.
    float confinement = LIBRA_CONST(Domain).w;
    if (confinement > 0.0)
    {
        float3 h = LibraFluid3DCellSize();
        float3 omega = LibraFluid3DCurl0(cell);
        float3 gradient = float3(
            (length(LibraFluid3DCurl0(cell + int3(1, 0, 0))) - length(LibraFluid3DCurl0(cell - int3(1, 0, 0)))) / (2.0 * h.x),
            (length(LibraFluid3DCurl0(cell + int3(0, 1, 0))) - length(LibraFluid3DCurl0(cell - int3(0, 1, 0)))) / (2.0 * h.y),
            (length(LibraFluid3DCurl0(cell + int3(0, 0, 1))) - length(LibraFluid3DCurl0(cell - int3(0, 0, 1)))) / (2.0 * h.z));
        float magnitude = length(gradient);
        if (magnitude > 0.00001)
        {
            float3 n = gradient / magnitude;
            acceleration += confinement * min(min(h.x, h.y), h.z) * cross(n, omega);
        }
    }
    acceleration += LibraFluid3DAuthoredForce(cell, density, temperature);
    acceleration += LibraFluid3DWorldForce(cell);
    v += dt * acceleration;
    float weight = LibraFluid3DSourceWeight(cell);
    if (weight > 0.0) v = lerp(v, LIBRA_CONST(SourceVelocity).xyz, weight);
    if (model == 2u)
    {
        float speed = length(v);
        float limit = LIBRA_CONST(Time).w;
        if (speed > limit) v *= limit / speed;
    }
    LIBRA_STORE(Write0, LibraFluid3DIndex(cell), float4(LibraFluid3DFinite3(v) ? v : float3(0.0, 0.0, 0.0), 0.0));
}

// Read0 velocity, Read1 state. Writes x divergence, y 1 where pressure is solved (water: liquid cells).
void DivergenceMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    float3 h = LibraFluid3DCellSize();
    float divergence =
        (LibraFluid3DWallVelocity0(cell + int3(1, 0, 0)).x - LibraFluid3DWallVelocity0(cell - int3(1, 0, 0)).x) / (2.0 * h.x) +
        (LibraFluid3DWallVelocity0(cell + int3(0, 1, 0)).y - LibraFluid3DWallVelocity0(cell - int3(0, 1, 0)).y) / (2.0 * h.y) +
        (LibraFluid3DWallVelocity0(cell + int3(0, 0, 1)).z - LibraFluid3DWallVelocity0(cell - int3(0, 0, 1)).z) / (2.0 * h.z);
    float solved = 1.0;
    if (LibraFluid3DModelKind() == 2u) solved = LibraFluid3DLoad1(cell).w >= 0.5 ? 1.0 : 0.0;
    LIBRA_STORE(Write0, LibraFluid3DIndex(cell), float4(isfinite(divergence) ? divergence : 0.0, solved, 0.0, 0.0));
}

// Read0 pressure, Read1 divergence. Walls are Neumann (the outside copies this cell).
void JacobiMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    float4 d = LibraFluid3DLoad1(cell);
    if (d.y < 0.5)
    {
        LIBRA_STORE(Write0, LibraFluid3DIndex(cell), float4(0.0, 0.0, 0.0, 0.0));
        return;
    }
    float3 h = LibraFluid3DCellSize();
    float3 w = float3(1.0, 1.0, 1.0) / (h * h);
    float p = LibraFluid3DLoad0(cell).x;
    float xp = LibraFluid3DInside(cell + int3(1, 0, 0)) ? LibraFluid3DLoad0(cell + int3(1, 0, 0)).x : p;
    float xn = LibraFluid3DInside(cell - int3(1, 0, 0)) ? LibraFluid3DLoad0(cell - int3(1, 0, 0)).x : p;
    float yp = LibraFluid3DInside(cell + int3(0, 1, 0)) ? LibraFluid3DLoad0(cell + int3(0, 1, 0)).x : p;
    float yn = LibraFluid3DInside(cell - int3(0, 1, 0)) ? LibraFluid3DLoad0(cell - int3(0, 1, 0)).x : p;
    float zp = LibraFluid3DInside(cell + int3(0, 0, 1)) ? LibraFluid3DLoad0(cell + int3(0, 0, 1)).x : p;
    float zn = LibraFluid3DInside(cell - int3(0, 0, 1)) ? LibraFluid3DLoad0(cell - int3(0, 0, 1)).x : p;
    float next = ((xp + xn) * w.x + (yp + yn) * w.y + (zp + zn) * w.z - d.x) / (2.0 * (w.x + w.y + w.z));
    LIBRA_STORE(Write0, LibraFluid3DIndex(cell), float4(isfinite(next) ? next : 0.0, 0.0, 0.0, 0.0));
}

// Read0 velocity, Read1 pressure.
void ProjectVelocityMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    float3 h = LibraFluid3DCellSize();
    float p = LibraFluid3DLoad1(cell).x;
    float xp = LibraFluid3DInside(cell + int3(1, 0, 0)) ? LibraFluid3DLoad1(cell + int3(1, 0, 0)).x : p;
    float xn = LibraFluid3DInside(cell - int3(1, 0, 0)) ? LibraFluid3DLoad1(cell - int3(1, 0, 0)).x : p;
    float yp = LibraFluid3DInside(cell + int3(0, 1, 0)) ? LibraFluid3DLoad1(cell + int3(0, 1, 0)).x : p;
    float yn = LibraFluid3DInside(cell - int3(0, 1, 0)) ? LibraFluid3DLoad1(cell - int3(0, 1, 0)).x : p;
    float zp = LibraFluid3DInside(cell + int3(0, 0, 1)) ? LibraFluid3DLoad1(cell + int3(0, 0, 1)).x : p;
    float zn = LibraFluid3DInside(cell - int3(0, 0, 1)) ? LibraFluid3DLoad1(cell - int3(0, 0, 1)).x : p;
    float3 v = LibraFluid3DLoad0(cell).xyz - float3((xp - xn) / (2.0 * h.x), (yp - yn) / (2.0 * h.y), (zp - zn) / (2.0 * h.z));
    // Closed walls: no velocity into the wall at the boundary cells.
    int3 n = LibraFluid3DSize();
    if ((cell.x == 0 && v.x < 0.0) || (cell.x == n.x - 1 && v.x > 0.0)) v.x = 0.0;
    if ((cell.y == 0 && v.y < 0.0) || (cell.y == n.y - 1 && v.y > 0.0)) v.y = 0.0;
    if ((cell.z == 0 && v.z < 0.0) || (cell.z == n.z - 1 && v.z > 0.0)) v.z = 0.0;
    LIBRA_STORE(Write0, LibraFluid3DIndex(cell), float4(LibraFluid3DFinite3(v) ? v : float3(0.0, 0.0, 0.0), 0.0));
}

// Read0 state, Read1 projected velocity. Transport, reaction and the source.
void AdvectStateMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    float dt = LIBRA_CONST(Grid).w;
    uint model = LibraFluid3DModelKind();
    float3 v = LibraFluid3DLoad1(cell).xyz;
    float3 back = float3(cell) + float3(0.5, 0.5, 0.5) - dt * v / LibraFluid3DCellSize();
    float4 state = LibraFluid3DSample0(back);
    float weight = LibraFluid3DSourceWeight(cell);
    float amount = LIBRA_CONST(SourceVelocity).w;
    float keep = 1.0 / (1.0 + dt * LIBRA_CONST(Motion).y);
    if (model == 1u)
    {
        float fuel = max(state.x, 0.0);
        float temperature = max(state.y, 0.0);
        float smoke = max(state.z, 0.0);
        float rate = temperature > LIBRA_CONST(Reaction).y ? LIBRA_CONST(Reaction).x : 0.0;
        float burned = min(fuel, rate * fuel * dt);
        fuel -= burned;
        temperature += LIBRA_CONST(Reaction).z * burned;
        smoke += burned;
        temperature /= 1.0 + dt * LIBRA_CONST(Reaction).w;
        smoke *= keep;
        fuel += amount * dt * weight;
        temperature = max(temperature, LIBRA_CONST(Model).w * weight);
        state = float4(fuel, temperature, smoke, dt > 0.0 ? burned / dt : 0.0);
    }
    else if (model == 2u)
    {
        float fraction = saturate(state.w);
        // Sharpen the interface a little each step so the surface does not smear out.
        fraction = saturate(fraction + dt * 4.0 * fraction * (1.0 - fraction) * (fraction - 0.5));
        if (weight > 0.0) fraction = max(fraction, saturate(amount) * weight);
        state = float4(0.0, 0.0, 0.0, fraction);
    }
    else
    {
        state = float4(max(state.x, 0.0) * keep + amount * dt * weight, 0.0, 0.0, 0.0);
    }
    bool finite = isfinite(state.x) && isfinite(state.y) && isfinite(state.z) && isfinite(state.w);
    LIBRA_STORE(Write0, LibraFluid3DIndex(cell), finite ? state : float4(0.0, 0.0, 0.0, 0.0));
}

void PublishMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    uint index = LibraFluid3DIndex(cell);
    LIBRA_STORE(Write0, index, LIBRA_LOAD(Read0, index));
    LIBRA_STORE(Write1, index, LIBRA_LOAD(Read1, index));
}

uint LibraFluid3DCellCount()
{
    int3 n = LibraFluid3DSize();
    return uint(n.x) * uint(n.y) * uint(n.z);
}

// Read0 velocity, Read1 state; Write0 Published.
void OutputMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    uint index = LibraFluid3DIndex(cell);
    float4 state = LIBRA_LOAD(Read1, index);
    uint model = LibraFluid3DModelKind();
    // Published velocity is in effect axes: GPU particles read it without the domain matrix.
    float3 velocity = LIBRA_TRANSFORM(DomainToEffect, float4(LIBRA_LOAD(Read0, index).xyz, 0.0)).xyz;
    LIBRA_STORE(Write0, index, float4(LibraFluid3DFinite3(velocity) ? velocity : float3(0.0, 0.0, 0.0), LibraFluid3DDensity(state)));
    LIBRA_STORE(Write0, LibraFluid3DCellCount() + index, float4(model == 1u ? state.y : 0.0, model == 1u ? state.z : (model == 0u ? state.x : 0.0),
        model == 2u ? state.w : 0.0, 0.0));
}

// Read0 Published. Adds every cell denser than Threshold to the GpuFieldReduce table at its
// effect-space centre (Cell units, ±512 cells around the effect origin).
void CollectMain(uint3 id)
{
    int3 cell = int3(id);
    if (!LibraFluid3DInside(cell)) return;
    if (LIBRA_LOAD(Read0, LibraFluid3DIndex(cell)).w <= LIBRA_CONST(Threshold)) return;
    float3 position = LIBRA_TRANSFORM(DomainToEffect, float4(LibraFluid3DCentre(cell), 1.0)).xyz;
    if (!LibraFluid3DFinite3(position)) return;
    float3 scaled = position / LIBRA_CONST(Cell);
    float3 floored = floor(scaled);
    float3 grid = floored + 512.0;
    if (grid.x < 0.0 || grid.y < 0.0 || grid.z < 0.0 || grid.x >= 1024.0 || grid.y >= 1024.0 || grid.z >= 1024.0)
    {
        LIBRA_ATOMIC_ADD(Cells, 1u, 1u);
        return;
    }
    uint3 c = uint3(grid);
    uint key = c.x | (c.y << 10u) | (c.z << 20u);
    uint3 offset = min(uint3((scaled - floored) * 1024.0), uint3(1023u, 1023u, 1023u));
    uint slots = LIBRA_CONST(SlotCount);
    uint home = (key * 2654435761u) % slots;
    LIBRA_LOOP for (uint probe = 0u; probe < 16u; ++probe)
    {
        uint slot = (home + probe) % slots;
        uint base = 4u + slot * 5u;
        uint previous = LIBRA_ATOMIC_COMPARE_EXCHANGE(Cells, base, 0u, key + 1u);
        if (previous == 0u) LIBRA_ATOMIC_ADD(Cells, 0u, 1u);
        if (previous == 0u || previous == key + 1u)
        {
            LIBRA_ATOMIC_ADD(Cells, base + 1u, 1u);
            LIBRA_ATOMIC_ADD(Cells, base + 2u, offset.x);
            LIBRA_ATOMIC_ADD(Cells, base + 3u, offset.y);
            LIBRA_ATOMIC_ADD(Cells, base + 4u, offset.z);
            return;
        }
    }
    LIBRA_ATOMIC_ADD(Cells, 1u, 1u);
}
