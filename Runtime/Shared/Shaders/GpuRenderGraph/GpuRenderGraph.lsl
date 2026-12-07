// Render Graph evaluation. Shared operations come from GpuInterpreterCore.lsl; this kernel adds
// the render globals (time, view and draw rows, size scale) and op 18, which writes an output.
// Portable Libra shader source: see docs/design/shader-sdk.md.

LIBRA_DECLARATIONS

LIBRA_KERNELS

void RenderMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBRA_CONST(Capacity)) return;
    LibraParticle p = LIBRA_LOAD(Particles, i);
    if (p.seedAlive.y == 0u) return;
    uint registerBase = i * LIBRA_CONST(RegisterCount);
    LIBRA_LOOP for (uint n = 0u; n < LIBRA_CONST(InstructionCount); ++n)
    {
        uint4 first = LIBRA_LOAD(Instructions, 4u + n * 4u);
        uint4 second = LIBRA_LOAD(Instructions, 5u + n * 4u);
        uint4 immediate = LIBRA_LOAD(Instructions, 6u + n * 4u);
        uint4 integer = LIBRA_LOAD(Instructions, 7u + n * 4u);
        uint op = first.x;
        uint type = second.y;
        uint aux = second.z;
        uint4 a = LibraGpuLoadRegister(i, first.z);
        uint4 b = LibraGpuLoadRegister(i, first.w);
        uint4 c = LibraGpuLoadRegister(i, second.x);
        uint4 d = LibraGpuLoadRegister(i, second.w);
        uint4 result = uint4(0u, 0u, 0u, 0u);
        if (LibraGpuPureOperation(op, first, second, immediate, integer, a, b, c, d, result)) { }
        else if (op == 1u) result = LibraGpuParticleAttribute(p, aux);
        else if (op == 2u)
        {
            if (aux == 1u) result = asuint(float4(LIBRA_CONST(Time), 0.0, 0.0, 0.0));
            else if (aux >= 13u && aux <= 20u) result = asuint(LIBRA_CONST(Rows)[aux - 13u]);
            else if (aux == 21u) result = asuint(float4(LIBRA_CONST(SizeScale), 0.0, 0.0, 0.0));
        }
        else if (op == 18u)
        {
            float4 v = asfloat(a);
            uint width = type >= 4u ? type - 2u : 1u;
            uint base = i * LIBRA_CONST(OutputStride) + aux;
            LIBRA_STORE(Outputs, base, v.x);
            if (width > 1u) LIBRA_STORE(Outputs, base + 1u, v.y);
            if (width > 2u) LIBRA_STORE(Outputs, base + 2u, v.z);
            if (width > 3u) LIBRA_STORE(Outputs, base + 3u, v.w);
        }
        if (op != 18u) LIBRA_STORE(Registers, registerBase + first.y, result);
    }
}
