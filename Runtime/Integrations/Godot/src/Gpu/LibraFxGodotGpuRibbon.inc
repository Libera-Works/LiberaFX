// Included inside Impl. No spatial/material fallback.
auto ensureRibbonGuard(String& error) -> Result
{
    if (ribbonGuardPipeline.is_valid())
    {
        return Result::Ok;
    }
    if (!ribbonGuardShader.is_valid())
    {
        auto text=Ref<RDShaderSource>{}; text.instantiate();
        text->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE,ribbonGuardSource);
        const auto spirv=device->shader_compile_spirv_from_source(text);
        if (spirv.is_null())
        {
            return fail(error,"Could not compile GPU presentation guard",Result::NotReady);
        }
        const auto message=spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
        if (!message.is_empty())
        {
            return fail(error,"GPU presentation guard: "+message,Result::NotReady);
        }
        ribbonGuardShader=device->shader_create_from_spirv(spirv,"LibraFX private GPU guard");
    }
    if (!ribbonGuardShader.is_valid())
    {
        return fail(error,"Could not create GPU guard shader",Result::NotReady);
    }
    ribbonGuardPipeline=device->compute_pipeline_create(ribbonGuardShader);
    return ribbonGuardPipeline.is_valid()?Result::Ok:
        fail(error,"Could not create GPU guard pipeline",Result::NotReady);
}
auto setupOrderedRibbon(const Emitter& source, Emitter& candidate, String& error) -> Result
{
    const auto defaults = RibbonOptions{};
    const auto& options = candidate.ribbonOptions ? *candidate.ribbonOptions : defaults;
    if (!options.valid(candidate.capacity))
    {
        return fail(error,"Invalid bounded GPU Ribbon options",Result::InvalidArgument);
    }
    const auto trail = options.trailPoints != 0;
    if (device->limit_get(RenderingDevice::LIMIT_MAX_STORAGE_BUFFERS_PER_SHADER_STAGE) < (trail ? 16u : 15u))
    {
        return fail(error,"GPU Ribbon storage binding limit is unsupported",Result::NotReady);
    }
    auto& geometryPipeline = trail ? trailRibbonPipeline : ribbonPipeline;
    auto& geometryShader = trail ? trailRibbonShader : ribbonShader;
    if (!geometryPipeline.is_valid())
    {
        if (!geometryShader.is_valid())
        {
            auto text = Ref<RDShaderSource>{};
            text.instantiate();
            text->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE,
                String(trail ? trailRibbonSource : orderedRibbonSource).replace(
                    "// LIBRA_WIDTH_EVALUATION",ribbonWidthSource));
            const auto spirv = device->shader_compile_spirv_from_source(text);
            if (spirv.is_null())
            {
                return fail(error, "Could not compile private GPU Ribbon", Result::NotReady);
            }
            const auto message = spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
            if (!message.is_empty())
            {
                return fail(error, "Private GPU Ribbon: " + message, Result::NotReady);
            }
            geometryShader = device->shader_create_from_spirv(spirv, "LibraFX private GPU Ribbon");
        }
        if (!geometryShader.is_valid())
        {
            return fail(error, "Could not create private Ribbon shader", Result::NotReady);
        }
        geometryPipeline = device->compute_pipeline_create(geometryShader);
        if (!geometryPipeline.is_valid())
        {
            return fail(error, "Could not create private Ribbon pipeline", Result::NotReady);
        }
    }
    auto zero = PackedByteArray{}, zeroLink = PackedByteArray{};
    if (zero.resize(80) != OK || zeroLink.resize(16) != OK)
    {
        return fail(error, "Could not stage private Ribbon state", Result::InsufficientWork);
    }
    zero.fill(0); zeroLink.fill(0);
    if (!trail)
    {
        candidate.ribbonLinks = device->storage_buffer_create(candidate.capacity * 16u);
        candidate.ribbonMetrics = device->storage_buffer_create(candidate.capacity * (options.planes+options.profile()) * 16u);
    }
    else
    {
        candidate.ribbonTrailMeta = device->storage_buffer_create((candidate.capacity+1u)*16u);
        candidate.ribbonTrailSamples = device->storage_buffer_create(candidate.capacity*options.trailPoints*32u);
    }
    candidate.ribbonVertices = device->storage_buffer_create(options.vertexCount(candidate.capacity)*48u);
    candidate.ribbonState = device->storage_buffer_create(80, zero);
    auto previousLinks = trail ? source.ribbonTrailMeta : source.ribbonLinks, previousState = source.ribbonState;
    auto previousSamples = source.ribbonTrailSamples;
    if (!source.particleReceipt.is_valid())
    {
        if (trail)
        {
            if (zeroLink.resize((candidate.capacity+1u)*16u)!=OK)
            {
                return Result::InsufficientWork;
            }
            zeroLink.fill(0);
            auto emptySamples = PackedByteArray{};
            if (emptySamples.resize(candidate.capacity*options.trailPoints*32u)!=OK)
            {
                return Result::InsufficientWork;
            }
            emptySamples.fill(0);
            candidate.ribbonEmptyTrailSamples = device->storage_buffer_create(emptySamples.size(),emptySamples);
            previousSamples = candidate.ribbonEmptyTrailSamples;
        }
        candidate.ribbonEmptyLinks = device->storage_buffer_create(zeroLink.size(), zeroLink);
        candidate.ribbonEmptyState = device->storage_buffer_create(80, zero);
        previousLinks = candidate.ribbonEmptyLinks;
        previousState = candidate.ribbonEmptyState;
    }
    const auto resources = std::array<RID,14>{source.particles, candidate.particles,
        source.identityIds.is_valid() ? source.identityIds : candidate.emptyIdentity,
        candidate.identityIds, candidate.expectedBirths, candidate.particleReceipt, candidate.frameSelector,
        source.particleReceipt.is_valid() ? source.particleReceipt : candidate.emptyReceipt,
        previousLinks, previousState, trail ? candidate.ribbonTrailMeta : candidate.ribbonLinks,
        trail ? candidate.ribbonTrailSamples : candidate.ribbonMetrics,
        candidate.ribbonVertices, candidate.ribbonState};
    auto bindings = TypedArray<RDUniform>{};
    for (auto index = std::size_t{}; index < resources.size(); ++index)
    {
        if (!resources[index].is_valid())
        {
            return fail(error, "Private Ribbon resource allocation/lineage failed", Result::NotReady);
        }
        bindings.append(storageUniform(static_cast<std::int32_t>(index), resources[index]));
    }
    auto widthKeys = previousLinks; // Dimensions-only stride16 alias when profile is disabled.
    if (options.profile())
    {
        auto packedKeys = PackedByteArray{};
        if (packedKeys.resize(options.keys.size()*4)!=OK)
        {
            return Result::InsufficientWork;
        }
        std::memcpy(packedKeys.ptrw(),options.keys.data(),options.keys.size()*4);
        candidate.ribbonWidthKeys = device->storage_buffer_create(packedKeys.size(),packedKeys);
        widthKeys = candidate.ribbonWidthKeys;
    }
    if (!widthKeys.is_valid() || (trail && !previousSamples.is_valid()))
    {
        return fail(error,"GPU Ribbon history/keys are unavailable",Result::NotReady);
    }
    if (trail)
    {
        bindings.append(storageUniform(14,previousSamples));
    }
    bindings.append(storageUniform(trail ? 15 : 14,widthKeys));
    candidate.ribbonUniforms = device->uniform_set_create(bindings, geometryShader, 0);
    if (!candidate.ribbonUniforms.is_valid() || ensureRibbonGuard(error)!=Result::Ok)
    {
        return fail(error,"Could not bind private Ribbon/guard",Result::NotReady);
    }
    auto guardZero=PackedByteArray{};
    const auto guardBytes = options.indirect() ? 48u : 32u;
    if (guardZero.resize(guardBytes)!=OK)
    {
        return Result::InsufficientWork;
    }
    guardZero.fill(0);
    candidate.ribbonGuard=device->storage_buffer_create(guardBytes,guardZero,
        options.indirect() ? BitField<RenderingDevice::StorageBufferUsage>(RenderingDevice::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT) :
            BitField<RenderingDevice::StorageBufferUsage>{});
    auto previousGuard=source.ribbonGuard;
    if (!source.particleReceipt.is_valid())
    {
        candidate.ribbonEmptyGuard=device->storage_buffer_create(guardBytes,guardZero);
        previousGuard=candidate.ribbonEmptyGuard;
    }
    auto guardBindings=TypedArray<RDUniform>{};
    const auto guardResources=std::array<RID,7>{candidate.ribbonState,candidate.particleReceipt,
        candidate.frameSelector,previousGuard,
        source.particleReceipt.is_valid()?source.particleReceipt:candidate.emptyReceipt,candidate.ribbonGuard,previousState};
    for (auto index=std::size_t{};index<guardResources.size();++index)
    {
        if (!guardResources[index].is_valid())
        {
            return fail(error,"GPU guard resources/lineage unavailable",Result::NotReady);
        }
        guardBindings.append(storageUniform(static_cast<std::int32_t>(index),guardResources[index]));
    }
    candidate.ribbonGuardUniforms=device->uniform_set_create(guardBindings,ribbonGuardShader,0);
    return candidate.ribbonGuardUniforms.is_valid()?Result::Ok:
        fail(error,"Could not bind GPU guard",Result::NotReady);
}
