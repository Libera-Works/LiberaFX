// #631 the models that mirror their mesh. Portable Libera shader source: see
// docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

bool LiberaGpuMirrors(uint at)
{
    float3 x = LIBERA_LOAD(Instances, at + LiberaInstance_Transform0).xyz;
    float3 y = LIBERA_LOAD(Instances, at + LiberaInstance_Transform1).xyz;
    float3 z = LIBERA_LOAD(Instances, at + LiberaInstance_Transform2).xyz;
    return dot(cross(x, y), z) < 0.0;
}

LIBERA_KERNELS

// Changes no instance: says whether one of them mirrors its mesh.
void LookMain(uint3 id)
{
    if (id.x < LIBERA_CONST(InstanceCount) && LiberaGpuMirrors(id.x * LiberaInstance_ROWS)) LIBERA_STORE(Seen, 0u, 1u);
}

// Moves those that do into the other buffer, each to its own place. Nothing is drawn where the other buffer has the model.
void SplitMain(uint3 id)
{
    if (id.x >= LIBERA_CONST(InstanceCount)) return;
    uint at = id.x * LiberaInstance_ROWS;
    bool mirrors = LiberaGpuMirrors(at);
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    LIBERA_UNROLL for (uint row = 0u; row < 3u; ++row)
    {
        float4 value = LIBERA_LOAD(Instances, at + LiberaInstance_Transform0 + row);
        if (row == 0u) value *= LIBERA_CONST(FirstRow);
        LIBERA_STORE(Mirrored, at + LiberaInstance_Transform0 + row, mirrors ? value : zero);
        if (mirrors) LIBERA_STORE(Instances, at + LiberaInstance_Transform0 + row, zero);
    }
    LIBERA_STORE(Mirrored, at + LiberaInstance_Color, LIBERA_LOAD(Instances, at + LiberaInstance_Color));
    if (mirrors) LIBERA_STORE(Seen, 0u, 1u);
}
