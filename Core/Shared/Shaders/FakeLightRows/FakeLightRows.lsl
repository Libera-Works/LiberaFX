// The rows of a GPU Light Renderer as fake lights. See FakeLightRows.shader.json.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

LIBERA_KERNELS

// One thread per particle. What gives no light is left out, as in Core (LbLights.cpp), and what lies behind the camera.
void CollectMain(uint3 id)
{
    uint4 rows = LIBERA_CONST(Rows);
    if (id.x >= rows.x) return;
    uint4 slots = LIBERA_CONST(Slots);
    uint row = id.x * rows.y;
    float radius = LIBERA_LOAD(Outputs, row + slots.w) * LIBERA_CONST(Scale).x;
    float strength = LIBERA_LOAD(Outputs, row + slots.y + 3u) * LIBERA_LOAD(Outputs, row + slots.z);
    float3 color = float3(LIBERA_LOAD(Outputs, row + slots.y), LIBERA_LOAD(Outputs, row + slots.y + 1u), LIBERA_LOAD(Outputs, row + slots.y + 2u));
    color = max(color, float3(0.0, 0.0, 0.0)) * strength * LIBERA_CONST(Scale).y;
    // Written so that a value that is no number is no light.
    if (!(radius > 0.0) || !(strength > 0.0) || !(max(color.x, max(color.y, color.z)) > 0.0)) return;
    float4 local = float4(LIBERA_LOAD(Outputs, row + slots.x), LIBERA_LOAD(Outputs, row + slots.x + 1u), LIBERA_LOAD(Outputs, row + slots.x + 2u), 1.0);
    float3 place = float3(dot(LIBERA_CONST(ToCamera0), local), dot(LIBERA_CONST(ToCamera1), local), dot(LIBERA_CONST(ToCamera2), local));
    if (!(place.z > -radius)) return;
    uint index = rows.w + LIBERA_ATOMIC_ADD(Counts, 0u, 1u);
    if (index >= rows.z) return;
    LIBERA_STORE(Lights, index * 2u, float4(place, radius));
    LIBERA_STORE(Lights, index * 2u + 1u, float4(color, LIBERA_CONST(Scale).z));
}

void FinishMain(uint3 id)
{
    uint count = min(LIBERA_CONST(Rows).w + LIBERA_LOAD(Counts, 0u), LIBERA_CONST(Rows).z);
    LIBERA_STORE(Counts, 4u, count * 240u);
    LIBERA_STORE(Counts, 5u, 1u);
    LIBERA_STORE(Counts, 6u, 0u);
    LIBERA_STORE(Counts, 7u, 0u);
    LIBERA_STORE(Counts, 8u, count > 0u ? 3u : 0u);
    LIBERA_STORE(Counts, 9u, 1u);
    LIBERA_STORE(Counts, 10u, 0u);
    LIBERA_STORE(Counts, 11u, 0u);
}
