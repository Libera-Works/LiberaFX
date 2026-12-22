// #300 the material parameters of every GPU sprite or model instance (docs/design/shared-materials.md): Blocks vectors per
// instance, each from the Render Graph's output row or a constant. Dispatched after the instances pass, and only for a draw
// that has parameters. The instance order is the instances pass's: instance i is part i - rank * Parts of the rank-th
// particle, or part-major for a CPU sprite. Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

// The read value, or the default when it is not finite (Core's MaterialParameters::write does the same).
float LiberaParameterLane(float read, float other)
{
    return (asuint(read) & 0x7f800000u) != 0x7f800000u ? read : other;
}

LIBERA_KERNELS

// world is a constant of each kernel: Write has nothing of the ports in it.
void LiberaWriteParameters(uint3 id, bool world)
{
    uint i = id.x;
    uint4 info = LIBERA_CONST(Info);
    uint parts = max(info.x, 1u);
    if (i >= LIBERA_CONST(Capacity) * parts) return;
    uint rank = info.y != 0u ? i % LIBERA_CONST(Capacity) : i / parts;
    uint slot = info.z != 0u ? LIBERA_LOAD(Order, rank).y : rank;
    uint row = slot * LIBERA_CONST(OutputStride);
    uint target = LIBERA_CONST(Base) + i * LIBERA_CONST(Blocks);
    for (uint b = 0u; b < LIBERA_CONST(Blocks); ++b)
    {
        float4 value = LIBERA_CONST(Values)[b];
        uint offset = LIBERA_CONST(Offsets)[b / 4u][b % 4u];
        if (world && (b == LIBERA_CONST(Ports).x || b == LIBERA_CONST(Ports).y))
        {
            // #375 as EffectToHost::turn: three numbers in the effect's axes and metres, in the host's for the material.
            float3 read = float3(LiberaParameterLane(LIBERA_LOAD(Outputs, row + offset), value.x),
                LiberaParameterLane(LIBERA_LOAD(Outputs, row + offset + 1u), value.y),
                LiberaParameterLane(LIBERA_LOAD(Outputs, row + offset + 2u), value.z));
            float units = b == LIBERA_CONST(Ports).x ? LIBERA_CONST(Axes)[0].w : 1.0;
            value = float4(dot(LIBERA_CONST(Axes)[0].xyz, read) * units, dot(LIBERA_CONST(Axes)[1].xyz, read) * units,
                dot(LIBERA_CONST(Axes)[2].xyz, read) * units, value.w);
        }
        else if (offset != 0xffffffffu)
        {
            value = float4(LiberaParameterLane(LIBERA_LOAD(Outputs, row + offset), value.x),
                LiberaParameterLane(LIBERA_LOAD(Outputs, row + offset + 1u), value.y),
                LiberaParameterLane(LIBERA_LOAD(Outputs, row + offset + 2u), value.z),
                LiberaParameterLane(LIBERA_LOAD(Outputs, row + offset + 3u), value.w));
        }
        LIBERA_STORE(Channels, target + b, value);
    }
}

void WriteMain(uint3 id)
{
    LiberaWriteParameters(id, false);
}

void WriteWorldMain(uint3 id)
{
    LiberaWriteParameters(id, true);
}
