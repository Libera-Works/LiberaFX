// Render Graph evaluation. Shared operations come from GpuInterpreterCore.lsl; this kernel adds
// the render globals (time, view and draw rows, size scale, quality tier, view projection), custom particle
// attributes (#127: slots 12 and up read CustomData, Instructions[3].y words per particle, as in GpuParticle.lsl)
// and op 18, which writes an output.
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

uint4 LiberaGpuRenderAttribute(LiberaParticle p, uint slot, uint particle, uint type)
{
    if (slot < 12u) return LiberaGpuParticleAttribute(p, slot);
    uint4 result = uint4(0u, 0u, 0u, 0u);
    uint stride = LIBERA_LOAD(Instructions, 3u).y;
    uint base = particle * stride + slot - 12u;
    uint width = type >= 4u ? type - 2u : 1u;
    result.x = LIBERA_LOAD(CustomData, base);
    if (width > 1u) result.y = LIBERA_LOAD(CustomData, base + 1u);
    if (width > 2u) result.z = LIBERA_LOAD(CustomData, base + 2u);
    if (width > 3u) result.w = LIBERA_LOAD(CustomData, base + 3u);
    return result;
}

LIBERA_KERNELS

void RenderMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    LiberaParticle p = LIBERA_LOAD(Particles, i);
    if (p.seedAlive.y == 0u)
    {
        // #175: a dead slot's row is zero, so a reader of the whole Outputs buffer (the GPU Decal Renderer's readback)
        // sees size 0 there and places nothing. Live rows are unchanged.
        uint deadBase = i * LIBERA_CONST(OutputStride);
        LIBERA_LOOP for (uint k = 0u; k < LIBERA_CONST(OutputStride); ++k) LIBERA_STORE(Outputs, deadBase + k, 0.0);
        return;
    }
    LIBERA_LOOP for (uint n = 0u; n < LiberaGpuInstructionCount(); ++n)
    {
        uint4 first = LIBERA_LOAD(Instructions, 4u + n * 2u);
        uint4 second = LIBERA_LOAD(Instructions, 5u + n * 2u);
        uint op = first.x & 0xffffu;
        uint type = (first.x >> 16u) & 0xffu;
        uint aux = second.z;
        uint4 a = LiberaGpuLoadOperand(first.z, LIBERA_CONST(Capacity), i);
        uint4 b = LiberaGpuLoadOperand(first.w, LIBERA_CONST(Capacity), i);
        uint4 c = LiberaGpuLoadOperand(second.x, LIBERA_CONST(Capacity), i);
        uint4 d = LiberaGpuLoadOperand(second.y, LIBERA_CONST(Capacity), i);
        uint4 result = uint4(0u, 0u, 0u, 0u);
        if (LiberaGpuPureOperation(op, type, first, second, a, b, c, d, result)) { }
        else if (op == 1u) result = LiberaGpuRenderAttribute(p, aux, i, type);
        else if (op == 2u)
        {
            if (aux == 1u) result = asuint(float4(LIBERA_CONST(Time), 0.0, 0.0, 0.0));
            else if (aux >= 13u && aux <= 20u) result = asuint(LIBERA_CONST(Rows)[aux - 13u]);
            else if (aux == 21u) result = asuint(float4(LIBERA_CONST(SizeScale), 0.0, 0.0, 0.0));
            // #109: QualityTier is tier + 1; 0 (not provided) reads as High, as in GpuParticle.lsl.
            else if (aux == 22u) result = asuint(float4(LIBERA_CONST(QualityTier) == 0u ? 2.0 : float(min(LIBERA_CONST(QualityTier) - 1u, 4u)), 0.0, 0.0, 0.0));
            // #124: the view's projection (mode, vertical FOV or orthographic height, aspect, near).
            else if (aux == 23u) result = asuint(LIBERA_CONST(ViewProjection));
            // #249: LOD Fade (fade, progress, direction, 0), stored as 1 - fade and 1 - progress.
            else if (aux == 25u) result = asuint(float4(1.0 - LIBERA_CONST(LodFade).x, 1.0 - LIBERA_CONST(LodFade).y, LIBERA_CONST(LodFade).z, 0.0));
        }
        else if (op == 18u)
        {
            float4 v = asfloat(a);
            uint width = type >= 4u ? type - 2u : 1u;
            uint base = i * LIBERA_CONST(OutputStride) + aux;
            LIBERA_STORE(Outputs, base, v.x);
            if (width > 1u) LIBERA_STORE(Outputs, base + 1u, v.y);
            if (width > 2u) LIBERA_STORE(Outputs, base + 2u, v.z);
            if (width > 3u) LIBERA_STORE(Outputs, base + 3u, v.w);
        }
        if (op != 18u) LiberaGpuStoreResult(first.y, type, LIBERA_CONST(Capacity), i, result);
    }
}
