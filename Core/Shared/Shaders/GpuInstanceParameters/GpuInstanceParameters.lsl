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
        if (world && (offset & 0xc0000000u) == 0x40000000u)
        {
            // #375 as EffectToHost::turn: three numbers in the effect's axes and metres, in the host's for the material. Host axis i is
            // the effect's axis abs(value[i]) - 1 with the sign of value[i], times value.w.
            uint from = row + (offset & 0x3fffffffu);
            uint3 axis = uint3(abs(value.xyz)) - uint3(1u, 1u, 1u);
            value = float4(LiberaParameterLane(LIBERA_LOAD(Outputs, from + axis.x), 0.0) * sign(value.x),
                LiberaParameterLane(LIBERA_LOAD(Outputs, from + axis.y), 0.0) * sign(value.y),
                LiberaParameterLane(LIBERA_LOAD(Outputs, from + axis.z), 0.0) * sign(value.z), 0.0) * value.w;
        }
        else if ((offset & 0xc0000000u) == 0x80000000u)
        {
            // #351 the place in a Vertex Animation: one number, in the third lane.
            value = float4(0.0, 0.0, LiberaParameterLane(LIBERA_LOAD(Outputs, row + (offset & 0x3fffffffu)), 0.0), 0.0);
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
