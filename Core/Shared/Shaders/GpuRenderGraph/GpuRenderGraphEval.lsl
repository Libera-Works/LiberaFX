// The Render Graph interpreter body shared by GpuRenderGraph and GpuRenderGraphBatch (#265). The including module
// declares Particles, Instructions, Registers, Outputs and the constants Capacity, OutputStride, Time and
// ViewProjection. Portable Libera shader source: see docs/design/shader-sdk.md.

uint4 LiberaGpuRenderAttribute(LiberaParticle p, uint slot, uint particle, uint type)
{
    if (slot < LIBERA_PARTICLE_NAMED_SLOT) return LiberaParticleAttribute(p, slot);
    uint word = slot - LIBERA_PARTICLE_NAMED_SLOT;
    return LiberaParticleNamedGet(LIBERA_LOAD_ROW(Particles, particle, word / 4u), word % 4u, type);
}

// #265: one particle of the Render Graph with the draw's own globals: the draw rows (render uniforms 17-20), Draw
// scale, quality tier + 1, the #290 Finish State, the scope's time (#368) and its other clocks (#562). The projection is the
// dispatch's; the view rows (render uniforms 13-16) are passed too, as a batch member's view is in its own effect space.
// GpuRenderGraph passes its constants; GpuRenderGraphBatch passes each particle's
// segment (docs/design/draw-batching.md), so a draw evaluates the same either way.
// i: the particle's row in Outputs and its register words; at: the particle in Particles (#278: its
// pool slot's ParticleBase + i for GpuRenderGraph, i for the batch's gathered particles).
void LiberaGpuRenderEvaluate(uint i, uint at, float4 view0, float4 view1, float4 view2, float4 view3, float4 draw0, float4 draw1, float4 draw2, float4 draw3, float sizeScale, uint qualityTier, float2 finish, float time, float4 clock, float normalizedAge)
{
    LiberaParticle p = LIBERA_LOAD(Particles, at);
    if (!LiberaParticleGetAlive(p))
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
        else if (op == LIBERA_OP_READ_ATTRIBUTE) result = LiberaGpuRenderAttribute(p, aux, at, type);
        else if (op == LIBERA_OP_READ_UNIFORM)
        {
            if (aux == 1u) result = asuint(float4(time, 0.0, 0.0, 0.0));
            else if (aux == 13u) result = asuint(view0);
            else if (aux == 14u) result = asuint(view1);
            else if (aux == 15u) result = asuint(view2);
            else if (aux == 16u) result = asuint(view3);
            else if (aux == 17u) result = asuint(draw0);
            else if (aux == 18u) result = asuint(draw1);
            else if (aux == 19u) result = asuint(draw2);
            else if (aux == 20u) result = asuint(draw3);
            else if (aux == 21u) result = asuint(float4(sizeScale, 0.0, 0.0, 0.0));
            // #109: QualityTier is tier + 1; 0 (not provided) reads as High, as in GpuParticle.lsl.
            else if (aux == 22u) result = asuint(float4(qualityTier == 0u ? 2.0 : float(min(qualityTier - 1u, 4u)), 0.0, 0.0, 0.0));
            // #124: the view's projection (mode, vertical FOV or orthographic height, aspect, near).
            else if (aux == 23u) result = asuint(LIBERA_CONST(ViewProjection));
            // #562 Particle ID: the number that Spawn stored (second.w = its attribute slot), as in GpuParticle.lsl.
            else if (aux == 25u) result = asuint(float4(LiberaParticleIdValue(LiberaGpuRenderAttribute(p, second.w, at, 2u).x), 0.0, 0.0, 0.0));
            else if (aux >= 26u && aux <= 30u) result = LiberaGpuClockUniform(aux, clock, normalizedAge);
            else if (aux >= 64u) result = LiberaGpuFinishUniform(aux, finish.x, finish.y);
        }
        else if (op == LIBERA_OP_WRITE_ATTRIBUTE)
        {
            float4 v = asfloat(type == 0u || type >= 4u ? LiberaGpuLeaving(a) : a); // #581
            uint width = type >= 4u ? type - 2u : 1u;
            uint base = i * LIBERA_CONST(OutputStride) + aux;
            LIBERA_STORE(Outputs, base, v.x);
            if (width > 1u) LIBERA_STORE(Outputs, base + 1u, v.y);
            if (width > 2u) LIBERA_STORE(Outputs, base + 2u, v.z);
            if (width > 3u) LIBERA_STORE(Outputs, base + 3u, v.w);
        }
        if (op != LIBERA_OP_WRITE_ATTRIBUTE) LiberaGpuStoreResult(first.y, type, LIBERA_CONST(Capacity), i, result);
    }
}
