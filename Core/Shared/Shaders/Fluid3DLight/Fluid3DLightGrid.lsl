// The light grid of a Fluid 3D volume (docs/design/fluid-3d-light.md, #349): a coarse grid over the domain box that says,
// for each of its cells, how much smoke lies between the cell and the scene's light and how much light of the fire
// arrives there. The volume draw reads it once per step (Fluid3DLighting.lsl). It does not depend on the camera.
// Core's liberafx_fluid3d_light_tests runs it as C++.
//
// Fields, Heat: the volume textures of the draw (fluid-3d.md, 5.1). EmbersOut (read as Embers) and LightGrid: LightCells texels, rgba16f.
// Constants: Grid xyz fine cells; Domain xyz metres, w absorption per metre and density; LightCells xyz coarse cells,
// w largest number of shadow steps; LightDirection xyz towards the light in domain axes, w 1 = there is a light;
// Look the draw's (x model, y temperature of full emission, z emission); FireColor rgb; Glow x reach in metres,
// y strength (1 = the light that the fire shows), z steps in each direction (0 = no fire light), w reserved.
// The kernels are in Fluid3DLight.lsl and, with the lights of Light Renderers, in Fluid3DLightPoints.lsl.

// Smoke of a fine position, in absorption per metre.
float LiberaFluid3DLightSigma(float3 position)
{
    float3 grid = max(LIBERA_CONST(Grid).xyz, float3(1.0, 1.0, 1.0));
    float3 p = clamp(position / LIBERA_CONST(Domain).xyz * grid, float3(0.5, 0.5, 0.5), grid - float3(0.5, 0.5, 0.5));
    float density = LIBERA_CONST(Look).x > 0.5 ? LIBERA_SAMPLE_LEVEL(Heat, p / grid, 0.0).y : LIBERA_SAMPLE_LEVEL(Fields, p / grid, 0.0).w;
    return max(density, 0.0) * LIBERA_CONST(Domain).w;
}

// Distance from a position inside the box to its wall.
float LiberaFluid3DLightExit(float3 position, float3 direction)
{
    float3 size = LIBERA_CONST(Domain).xyz;
    float x = abs(direction.x) > 0.000001 ? ((direction.x > 0.0 ? size.x : 0.0) - position.x) / direction.x : 1000000.0;
    float y = abs(direction.y) > 0.000001 ? ((direction.y > 0.0 ? size.y : 0.0) - position.y) / direction.y : 1000000.0;
    float z = abs(direction.z) > 0.000001 ? ((direction.z > 0.0 ? size.z : 0.0) - position.z) / direction.z : 1000000.0;
    return max(min(min(x, y), z), 0.0);
}

// The optical depth from a position to the wall towards the light: the light that is left there is exp(-depth).
// The step is one coarse cell, longer only when the way would take more than the largest number of steps.
float LiberaFluid3DLightDepth(float3 position, float3 direction)
{
    float3 cell = LIBERA_CONST(Domain).xyz / LIBERA_CONST(LightCells).xyz;
    float way = LiberaFluid3DLightExit(position, direction);
    float count = clamp(ceil(way / min(min(cell.x, cell.y), cell.z)), 1.0, max(LIBERA_CONST(LightCells).w, 1.0));
    float stride = way / count;
    float total = 0.0;
    LIBERA_LOOP for (int index = 0; index < 64; ++index)
    {
        if (float(index) >= count) break;
        total += LiberaFluid3DLightSigma(position + direction * ((float(index) + 0.5) * stride));
    }
    return total * stride;
}

// One of 14 directions, evenly spread: the 6 axes and the 8 corners of a cube.
float3 LiberaFluid3DLightWay(int index)
{
    if (index < 6)
    {
        float side = (index % 2) == 0 ? 1.0 : -1.0;
        int axis = index / 2;
        return float3(axis == 0 ? side : 0.0, axis == 1 ? side : 0.0, axis == 2 ? side : 0.0);
    }
    int corner = index - 6;
    float third = 0.57735027;
    return float3((corner % 2) == 0 ? third : -third, ((corner / 2) % 2) == 0 ? third : -third, (corner / 4) == 0 ? third : -third);
}

// Light of the fire that arrives at a position: along 14 ways, what the embers send, weakened by the smoke between.
float3 LiberaFluid3DLightFromFire(float3 position)
{
    float steps = min(LIBERA_CONST(Glow).z, 16.0);
    if (steps < 0.5) return float3(0.0, 0.0, 0.0);
    float stride = LIBERA_CONST(Glow).x / steps;
    float3 total = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int way = 0; way < 14; ++way)
    {
        float3 direction = LiberaFluid3DLightWay(way);
        float depth = 0.0;
        LIBERA_LOOP for (int index = 0; index < 16; ++index)
        {
            if (float(index) >= steps) break;
            float along = (float(index) + 0.5) * stride;
            float3 uvw = (position + direction * along) / LIBERA_CONST(Domain).xyz;
            if (min(min(uvw.x, uvw.y), uvw.z) < 0.0 || max(max(uvw.x, uvw.y), uvw.z) > 1.0) break;
            float4 ember = LIBERA_SAMPLE_LEVEL(Embers, uvw, 0.0);
            // Half of this step's smoke lies in front of it. Light in smoke goes around corners, so it weakens only by a quarter.
            depth += 0.125 * ember.w * stride;
            float fade = 1.0 - along / LIBERA_CONST(Glow).x;
            total += ember.xyz * (LiberaMathExp(-depth) * fade * fade * stride);
            depth += 0.125 * ember.w * stride;
        }
    }
    return total * (LIBERA_CONST(Glow).y / 14.0);
}


// Embers: the mean over a coarse cell of the light the fire gives off per metre (rgb) and of the absorption (w).
// Only for combustion with fire light. Reads one fine cell at a time, so no thin flame is missed.
float4 LiberaFluid3DLightEmbersAt(int3 c)
{
    float3 grid = LIBERA_CONST(Grid).xyz;
    float3 ratio = grid / LIBERA_CONST(LightCells).xyz;
    float3 fine = LIBERA_CONST(Domain).xyz / grid;
    // What the draw adds per metre of fire (Fluid3DVolume.lsl: 0.2 for each fine cell), so strength 1 is the light one sees.
    float each = LIBERA_CONST(Look).z * 0.2 / max(min(min(fine.x, fine.y), fine.z), 0.000001);
    int3 taps = int3(clamp(ceil(ratio), float3(1.0, 1.0, 1.0), float3(8.0, 8.0, 8.0)));
    float4 total = float4(0.0, 0.0, 0.0, 0.0);
    LIBERA_LOOP for (int z = 0; z < taps.z; ++z)
        LIBERA_LOOP for (int y = 0; y < taps.y; ++y)
            LIBERA_LOOP for (int x = 0; x < taps.x; ++x)
            {
                float3 inside = (float3(float(x), float(y), float(z)) + float3(0.5, 0.5, 0.5)) / float3(float(taps.x), float(taps.y), float(taps.z));
                float4 heat = LIBERA_SAMPLE_LEVEL(Heat, (float3(float(c.x), float(c.y), float(c.z)) + inside) / LIBERA_CONST(LightCells).xyz, 0.0);
                float glow = saturate(heat.x / max(LIBERA_CONST(Look).y, 0.0001));
                total += float4(LiberaFluid3DVolumeFire(glow) * LIBERA_CONST(FireColor).xyz * (each * glow),
                    max(heat.y, 0.0) * LIBERA_CONST(Domain).w);
            }
    return total / float(taps.x * taps.y * taps.z);
}

// The middle of a cell, in metres along the axes of the box.
float3 LiberaFluid3DLightMiddle(int3 c)
{
    return (float3(float(c.x), float(c.y), float(c.z)) + float3(0.5, 0.5, 0.5)) / LIBERA_CONST(LightCells).xyz * LIBERA_CONST(Domain).xyz;
}

// The light grid at a position: rgb light of the fire, w optical depth towards the light.
float4 LiberaFluid3DLightCell(float3 position)
{
    float depth = LIBERA_CONST(LightDirection).w > 0.5 ? LiberaFluid3DLightDepth(position, LIBERA_CONST(LightDirection).xyz) : 0.0;
    return float4(LiberaFluid3DLightFromFire(position), min(depth, 1000.0));
}

bool LiberaFluid3DLightInside(int3 c)
{
    int3 count = int3(LIBERA_CONST(LightCells).xyz);
    return c.x < count.x && c.y < count.y && c.z < count.z;
}
