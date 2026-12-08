// Verification only (LIBERAFX_GODOT_TEST_HOOKS): execution trace, recorded receipts and inactive recording.
#include "LiberaFxGodotGpuImpl.h"

#ifdef LIBERAFX_GODOT_TEST_HOOKS
namespace liberafx::godot_adapter {

auto PackageGpuRenderer::Impl::ensureTracePipeline(String& error) -> Result
{
    if (tracePipeline.is_valid())
    {
        return Result::Ok;
    }
    if (!traceShader.is_valid())
    {
        auto source = Ref<RDShaderSource>{};
        source.instantiate();
        source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE,
            String(computeSource) /* the same interpreter: a nonzero TraceCount switches the trace on */);
        const auto spirv = device->shader_compile_spirv_from_source(source);
        if (spirv.is_null())
        {
            return fail(error, "Could not compile LGPK execution evidence", Result::NotReady);
        }
        const auto message = spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
        if (!message.is_empty())
        {
            return fail(error, "LGPK execution evidence: " + message, Result::NotReady);
        }
        traceShader = device->shader_create_from_spirv(spirv, "LiberaFX LGPK execution evidence");
        if (!traceShader.is_valid())
        {
            return fail(error, "Could not create LGPK execution-evidence shader", Result::NotReady);
        }
    }
    tracePipeline = device->compute_pipeline_create(traceShader);
    return tracePipeline.is_valid() ? Result::Ok :
        fail(error, "Could not create LGPK execution-evidence pipeline", Result::NotReady);
}

auto PackageGpuRenderer::Impl::bindSelectedPresentation(Emitter& candidate, String& error) -> Result
{
    if (!candidate.selectedPresentation)
    {
        return Result::Ok;
    }
    if (!selectedPublishPipeline.is_valid())
    {
        if (!selectedPublishShader.is_valid())
        {
            auto source = Ref<RDShaderSource>{};
            source.instantiate();
            source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE,
                String(publishSource).replace("#version 450", "#version 450\n#define LIBERA_GPU_SELECTED_IMAGE 1"));
            const auto spirv = device->shader_compile_spirv_from_source(source);
            if (spirv.is_null())
            {
                return fail(error, "Could not compile selected image publication", Result::NotReady);
            }
            const auto message = spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
            if (!message.is_empty())
            {
                return fail(error, "Selected image publication: " + message, Result::NotReady);
            }
            selectedPublishShader = device->shader_create_from_spirv(spirv, "LiberaFX selected image publication");
        }
        if (!selectedPublishShader.is_valid())
        {
            return fail(error, "Could not create selected image publication shader", Result::NotReady);
        }
        selectedPublishPipeline = device->compute_pipeline_create(selectedPublishShader);
        if (!selectedPublishPipeline.is_valid())
        {
            return fail(error, "Could not create selected image publication pipeline", Result::NotReady);
        }
    }
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(storageUniform(0, candidate.particles));
    auto image = Ref<RDUniform>{};
    image.instantiate();
    image->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
    image->set_binding(1);
    image->add_id(candidate.output);
    bindings.append(image);
    bindings.append(storageUniform(2, candidate.customStorage));
    bindings.append(storageUniform(3, candidate.particleReceipt));
    bindings.append(storageUniform(4, candidate.frameSelector));
    bindings.append(storageUniform(5, candidate.renderOutputs));
    bindings.append(imageUniform(6, candidate.renderOutput));
    const auto uniforms = device->uniform_set_create(bindings, selectedPublishShader, 0);
    if (!uniforms.is_valid())
    {
        return fail(error, "Could not bind selected receipt/image cohort", Result::NotReady);
    }
    device->free_rid(candidate.publishUniforms);
    candidate.publishUniforms = uniforms;
    return Result::Ok;
}

auto PackageGpuRenderer::Impl::setupRecordedReceipt(const Emitter& source, Emitter& candidate, String& error) -> Result
{
    if (!receiptPipeline.is_valid())
    {
        if (!receiptShader.is_valid())
        {
            auto text = Ref<RDShaderSource>{};
            text.instantiate();
            text->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, recordedReceiptSource);
            const auto spirv = device->shader_compile_spirv_from_source(text);
            if (spirv.is_null())
            {
                return fail(error, "Could not compile actual particle receipt", Result::NotReady);
            }
            const auto message = spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
            if (!message.is_empty())
            {
                return fail(error, "Actual particle receipt: " + message, Result::NotReady);
            }
            receiptShader = device->shader_create_from_spirv(spirv, "LiberaFX actual particle receipt");
        }
        if (!receiptShader.is_valid())
        {
            return fail(error, "Could not create actual receipt shader", Result::NotReady);
        }
        receiptPipeline = device->compute_pipeline_create(receiptShader);
        if (!receiptPipeline.is_valid())
        {
            return fail(error, "Could not create actual receipt pipeline", Result::NotReady);
        }
    }
    auto zero = PackedByteArray{};
    if (zero.resize(36) != OK)
    {
        return fail(error, "Could not stage particle receipt", Result::InsufficientWork);
    }
    zero.fill(0);
    candidate.identityIds = device->storage_buffer_create(candidate.capacity * 8u);
    candidate.expectedBirths = device->storage_buffer_create(candidate.capacity * 4u);
    candidate.particleReceipt = device->storage_buffer_create(36, zero);
    auto selectorZero = PackedByteArray{};
    if (selectorZero.resize(4) != OK)
    {
        return fail(error, "Could not stage frame selector", Result::InsufficientWork);
    }
    selectorZero.fill(0);
    candidate.frameSelector = device->storage_buffer_create(4, selectorZero);
    auto sourceIds = source.identityIds;
    auto sourceState = source.particleReceipt;
    if (!sourceState.is_valid())
    {
        candidate.emptyIdentity = device->storage_buffer_create(8);
        candidate.emptyReceipt = device->storage_buffer_create(36, zero);
        sourceIds = candidate.emptyIdentity;
        sourceState = candidate.emptyReceipt;
    }
    if (!candidate.identityIds.is_valid() || !candidate.expectedBirths.is_valid() ||
        !candidate.particleReceipt.is_valid() || !candidate.frameSelector.is_valid() ||
        !sourceIds.is_valid() || !sourceState.is_valid())
    {
        return fail(error, "Could not allocate identity-bound receipt", Result::NotReady);
    }
    auto bindings = TypedArray<RDUniform>{};
    const auto resources = std::array<RID, 9>{source.particles, candidate.particles,
        sourceIds, sourceState, candidate.executionTrace, candidate.identityIds,
        candidate.expectedBirths, candidate.particleReceipt, candidate.frameSelector};
    for (auto index = std::size_t{}; index < resources.size(); ++index)
    {
        bindings.append(storageUniform(static_cast<std::int32_t>(index), resources[index]));
    }
    candidate.receiptUniforms = device->uniform_set_create(bindings, receiptShader, 0);
    return candidate.receiptUniforms.is_valid() ? Result::Ok :
        fail(error, "Could not bind actual particle receipt", Result::NotReady);
}

void PackageGpuRenderer::Impl::recordReceipt(std::int64_t list, const Emitter& candidate, std::uint32_t start,
    std::uint32_t count, std::uint32_t phase)
{
    // Unique fixed-size storage was allocated before compute_list_begin.
    // Do not copy it here: ptrw() on a copy could allocate through COW.
    auto& values = receiptPush;
    auto* data = values.ptrw();
    // The generated push constants (std430): seven words, Scope at 32, Nonce, SourceNonce.
    const auto words = std::array<std::uint32_t, 14>{candidate.capacity, start, count,
        phase == 0 ? 1u : candidate.executionPasses,
        candidate.emptyReceipt.is_valid() ? 1u : 0u, candidate.recordedSourceSelector, phase, 0u,
        std::uint32_t(candidate.recordedScope), std::uint32_t(candidate.recordedScope >> 32),
        std::uint32_t(candidate.recordedNonce), std::uint32_t(candidate.recordedNonce >> 32),
        std::uint32_t(candidate.recordedParentNonce), std::uint32_t(candidate.recordedParentNonce >> 32)};
    for (auto index = std::size_t{}; index < words.size(); ++index)
    {
        putWord(data + index * 4, words[index]);
    }
    device->compute_list_bind_compute_pipeline(list, receiptPipeline);
    device->compute_list_bind_uniform_set(list, candidate.receiptUniforms, 0);
    device->compute_list_set_push_constant(list, values, 56);
    device->compute_list_dispatch(list, 1, 1, 1);
}

auto PackageGpuRenderer::Impl::verifyActualRecordedReceipts(const Emitter& original, bool& scopeContract, String& error) -> bool
{
    scopeContract = false;
    auto config = static_cast<const EmitterConfig&>(original);
    config.dynamicSpawnRate = false;
    config.spawnRate = 0;
    auto empty = makeEmitter(std::move(config));
    empty.privateValidation = true; // Fixture also records real GPU copies.
    empty.flowMaps = original.flowMaps;
    empty.volumeFields = original.volumeFields;
    const auto setup = runOnRenderThread([&]() -> Result
    {
        const auto result = setupEmitter(*device, shader, publishShader, publishPipeline,
            fieldSampler, emptyField, renderShader, standIns, empty, error, &original.particleResources());
        if (result != Result::Ok)
        {
            return result;
        }
        return device->buffer_clear(empty.particles, 0, empty.capacity * particleStride) == OK ?
            Result::Ok : Result::NotReady;
    }, error);
    if (setup != Result::Ok)
    {
        return false;
    }
    auto inputs = static_cast<const EmitterFrame&>(empty);
    inputs.pendingBurst = 1;
    auto first = std::shared_ptr<Emitter>{}, second = std::shared_ptr<Emitter>{};
    if (recordInactiveFrame(empty, inputs, first, 1.0, 1.0 / 128.0, 0, error) != Result::Ok ||
        recordInactiveFrame(*first, static_cast<const EmitterFrame&>(*first), second,
            1.125, 1.0 / 128.0, 0, error) != Result::Ok)
    {
        return false;
    }
    const auto receiptsValid = runOnRenderThread([&]() -> Result
    {
        const auto a = device->buffer_get_data(first->particleReceipt);
        const auto b = device->buffer_get_data(second->particleReceipt);
        const auto ids = device->buffer_get_data(first->identityIds);
        const auto nextIds = device->buffer_get_data(second->identityIds);
        if (a.size() != 36 || b.size() != 36 || ids.size() != empty.capacity * 8u || ids != nextIds)
        {
            return Result::NotReady;
        }
        const auto valid = word(a.ptr()) == 1 && word(b.ptr()) == 1 &&
            word(a.ptr() + 12) == 1 && word(a.ptr() + 16) == 0 && word(a.ptr() + 20) == 1 &&
            word(a.ptr() + 24) == 2 && word(b.ptr() + 24) == 5 && word(b.ptr() + 12) == 1 &&
            word(b.ptr() + 20) == 0 && word(ids.ptr()) == 1 && word(ids.ptr() + 4) == 0 &&
            word(a.ptr() + 4) == word(b.ptr() + 4) && word(a.ptr() + 8) == word(b.ptr() + 8) &&
            (word(a.ptr() + 28) != word(b.ptr() + 28) || word(a.ptr() + 32) != word(b.ptr() + 32));
        return valid ? Result::Ok : Result::NotReady;
    }, error) == Result::Ok;
    if (!receiptsValid)
    {
        return false;
    }
    const auto parentTicket = gpu::captureGeneration(first->epoch);
    const auto descendantTicket = second->sourceTicket;
    auto parentLease = acquireRecordedConsumer(first);
    const auto beforeRetirement = strictRetirementsCompleted;
    first->retirePhysical(); // Deny admission now, retain leased bytes.
    first.reset(); // The CPU lease still owns the allocation.
    auto lease = acquireRecordedConsumer(second);
    if (parentTicket.isCurrent() || parentLease.isCurrent() ||
        strictRetirementsCompleted != beforeRetirement || !descendantTicket.isCurrent() || !lease.isCurrent())
    {
        return false;
    }
    parentLease.owner.reset(); // Final CPU lease -> validation GPU wait -> free.
    if (strictRetirementsCompleted != beforeRetirement + 1)
    {
        return false;
    }
    const auto savedSource = second->sourceTicket;
    const auto foreignScope = std::make_shared<gpu::GenerationEpoch>();
    second->sourceTicket = gpu::captureGeneration(foreignScope);
    auto foreignCandidate = std::shared_ptr<Emitter>{};
    const auto foreignRejected = !acquireRecordedConsumer(second).isCurrent() &&
        recordInactiveFrame(*second, static_cast<const EmitterFrame&>(*second), foreignCandidate,
            1.25, 1.0 / 128.0, 0, error) == Result::InvalidArgument && !foreignCandidate;
    second->sourceTicket = savedSource;
    if (!foreignRejected || !lease.isCurrent())
    {
        return false;
    }
    auto third = std::shared_ptr<Emitter>{};
    if (recordInactiveFrame(*second, static_cast<const EmitterFrame&>(*second), third,
            1.25, 1.0 / 128.0, 0, error) != Result::Ok)
    {
        return false;
    }
    const auto thirdReady = runOnRenderThread([&]() -> Result
    {
        const auto receipt = device->buffer_get_data(third->particleReceipt);
        return receipt.size() == 36 && word(receipt.ptr()) == 1 ? Result::Ok : Result::NotReady;
    }, error) == Result::Ok;
    empty.scopeEpoch->invalidate(); // Same revocation as ordinary advance.
    if (!thirdReady || descendantTicket.isCurrent() || lease.isCurrent() ||
        acquireRecordedConsumer(third).isCurrent())
    {
        return false;
    }
    auto rejected = std::shared_ptr<Emitter>{};
    if (recordInactiveFrame(*third, static_cast<const EmitterFrame&>(*third), rejected,
            1.375, 1.0 / 128.0, 0, error) != Result::InvalidArgument || rejected)
    {
        return false;
    }
    error = String{};
    auto afterAdvance = std::shared_ptr<Emitter>{};
    if (recordInactiveFrame(empty, inputs, afterAdvance, 1.5, 1.0 / 128.0, 0, error) != Result::Ok)
    {
        return false;
    }
    const auto readyAfterAdvance = runOnRenderThread([&]() -> Result
    {
        const auto receipt = device->buffer_get_data(afterAdvance->particleReceipt);
        return receipt.size() == 36 && word(receipt.ptr()) == 1 ? Result::Ok : Result::NotReady;
    }, error) == Result::Ok;
    auto stopLease = acquireRecordedConsumer(afterAdvance);
    if (!readyAfterAdvance || !stopLease.isCurrent())
    {
        return false;
    }
    const auto stopTicket = gpu::captureGeneration(empty.scopeEpoch);
    const auto rootPhysical = gpu::captureGeneration(empty.epoch);
    empty.releaseOwned(); // Physical retirement, not logical Stop.
    if (rootPhysical.isCurrent() || !stopTicket.isCurrent() || !stopLease.isCurrent())
    {
        return false;
    }
    empty.scopeEpoch->close(); // Controller stop/removal cancels separately.
    scopeContract = !stopTicket.isCurrent() && !stopLease.isCurrent() && empty.scopeEpoch->value() == 0;
    return scopeContract;
}

auto PackageGpuRenderer::Impl::recordInactiveFrame(const Emitter& source, const EmitterFrame& frameInputs, std::shared_ptr<Emitter>& pending,
    double elapsed, double delta, double spawnPerSecond, String& error, bool rejectSealForVerification,
    std::shared_ptr<const void> preparedHost) -> Result
{
    error = String{};
    if (!Thread::is_main_thread() || stopping || pending || !device || !source.epoch || !source.scopeEpoch ||
        !gpu::captureGeneration(source.epoch).isCurrent() ||
        !gpu::captureGeneration(source.scopeEpoch).isCurrent() ||
        (source.sourceTicket.origin && source.sourceTicket.origin != source.scopeEpoch) ||
        (source.writeSealed && !source.particleReceipt.is_valid()) ||
        (source.sourceTicket.origin && !source.sourceTicket.isCurrent()) ||
        source.capacity == 0 || source.capacity > 4096 || source.presentationColumns == 0 ||
        frameInputs.cursor >= source.capacity || frameInputs.pendingBurst > source.capacity ||
        frameInputs.frame == std::numeric_limits<std::uint32_t>::max() ||
        (!frameInputs.emissionOpen && frameInputs.pendingBurst != 0) ||
        !std::isfinite(frameInputs.remainder) || frameInputs.remainder < 0 || frameInputs.remainder >= 1 ||
        !std::isfinite(frameInputs.lastBurstCounter) || !std::isfinite(frameInputs.sampledSpawnRate) ||
        frameInputs.sampledSpawnRate < 0 || !std::isfinite(frameInputs.emissionSeconds) || frameInputs.emissionSeconds < 0 ||
        !std::all_of(frameInputs.emitterTransform.begin(), frameInputs.emitterTransform.end(),
            [](auto value) { return std::isfinite(value); }) ||
        !source.particles.is_valid() || !source.output.is_valid() ||
        !source.customStorage.is_valid() || !source.fieldMappingStorage.is_valid() ||
        !std::isfinite(elapsed) || elapsed < 0 || elapsed > std::numeric_limits<float>::max() ||
        !std::isfinite(delta) || delta < 0 || delta > std::numeric_limits<float>::max() ||
        !std::isfinite(spawnPerSecond) || spawnPerSecond < 0)
    {
        return fail(error, "Inactive recording requires initialized storage and valid frame inputs", Result::InvalidArgument);
    }
    if (source.privateSelectionFixture && source.generatedTexture)
    {
        return fail(error, "Selected image staging cannot freeze borrowed generated-producer generations", Result::NotReady);
    }
    const auto sourcePhysical = gpu::captureGeneration(source.epoch);
    const auto presentationRows = (source.capacity + source.presentationColumns - 1u) / source.presentationColumns;
    const auto bytes = std::uint64_t{source.capacity} * particleStride +
        std::max(std::uint64_t{4}, std::uint64_t{source.capacity} * source.customFloatStride * 4) + 4096 +
        std::uint64_t{source.presentationColumns} * source.presentationStride * presentationRows * 16 +
        source.kernelResources[0].packetBytes + source.kernelResources[1].packetBytes +
        (std::uint64_t{source.capacity} + 1) * 8 + std::uint64_t{source.capacity} * 12 + 84 +
        std::uint64_t{source.capacity} * (source.registerCount * 16 + std::max(1u, source.renderStride) * 8) +
        (source.privateSelectionFixture ? std::uint64_t{source.presentationColumns} * source.presentationStride * 16 : 0);
    const auto pairBytes = 2*bytes;
    if (pairBytes > 128ull * 1024 * 1024)
    {
        return fail(error, "Active/inactive particle buffers and output exceed the per-pair budget", Result::InsufficientWork);
    }
    // A pending generation can outlive the controller and its vector. Its
    // final MAIN-THREAD lease deletes the emitter while Impl (the cleanup
    // callback target, shared FlowMaps and pipelines) is still alive.
    auto candidate = std::shared_ptr<Emitter>(
        new Emitter(makeEmitter(static_cast<const EmitterConfig&>(source))),
        [context = shared_from_this()](Emitter* emitter) mutable
        {
            delete emitter;
            // Weak diagnostic handles may retain the control block. They
            // must not retain the device context after its last CPU lease.
            context.reset();
        });
    candidate->scopeEpoch = source.scopeEpoch;
    candidate->privateValidation = true;
    candidate->privateSelectionFixture = source.privateSelectionFixture;
    candidate->verificationHost = std::move(preparedHost);
    candidate->sourceTicket = source.sourceTicket.origin ? source.sourceTicket : gpu::captureGeneration(source.scopeEpoch);
    candidate->recordedNonce = gpu::allocateRecordedNonce();
    candidate->recordedScope = source.particleReceipt.is_valid() ? source.recordedScope : candidate->recordedNonce;
    candidate->recordedParentNonce = source.recordedNonce;
    candidate->recordedSourceSelector = source.particleReceipt.is_valid() ?
        (((source.recordedSourceSelector >> 1u) + 1u) << 1u) | ((source.recordedSourceSelector & 1u) ^ 1u) : 2u;
    if (candidate->recordedNonce == 0 || (candidate->recordedSourceSelector >> 1u) == 0x7fffffffu)
    {
        return fail(error, "Private GPU receipt identity exhausted", Result::NotReady);
    }
    static_cast<EmitterFrame&>(*candidate) = frameInputs;
    const auto result = runOnRenderThread([&]() -> Result
    {
        // Freeze actual uploaded FlowMap texels, not a borrowed RID or an
        // asset reference which merely claims it has stayed unchanged.
        auto flowBytes = std::uint64_t{};
        for (const auto& texture : source.flowMaps)
        {
            if (!texture.is_valid()) continue;
            const auto format = device->texture_get_format(texture);
            flowBytes += format.is_valid() ? std::uint64_t{format->get_width()} * format->get_height() * 16 : 0;
        }
        if (flowBytes > maxFlowBytes || pairBytes + 2 * flowBytes > 128ull * 1024 * 1024)
        {
            return fail(error, "Frozen FlowMap input exceeds the candidate budget", Result::InsufficientWork);
        }
        const auto frozen = freezeFlowMaps(*device, source.flowMaps, candidate->frozenFlowMaps, error);
        if (frozen != Result::Ok)
        {
            return frozen;
        }
        candidate->flowMaps = candidate->frozenFlowMaps;
        const auto traced = ensureTracePipeline(error);
        if (traced != Result::Ok)
        {
            return traced;
        }
        const auto allocated = setupEmitter(*device, traceShader, publishShader, publishPipeline,
            fieldSampler, emptyField, renderShader, standIns, *candidate, error, &source.particleResources(), true);
        if (allocated != Result::Ok)
        {
            return allocated;
        }
        const auto receiptSetup = setupRecordedReceipt(source, *candidate, error);
        if (receiptSetup != Result::Ok)
        {
            return receiptSetup;
        }
        const auto imageSetup = bindSelectedPresentation(*candidate, error);
        if (imageSetup != Result::Ok)
        {
            return imageSetup;
        }
        if (receiptPush.resize(56) != OK)
        {
            return fail(error, "Could not allocate receipt push constants", Result::InsufficientWork);
        }
        if (device->buffer_update(candidate->fieldMappingStorage, 0, 4096, candidate->fieldMappingData) != OK)
        {
            return fail(error, "Could not upload inactive field mappings", Result::NotReady);
        }
        auto uniforms = PackedByteArray{};
        if (uniforms.resize(128) != OK)
        {
            return fail(error, "Could not allocate inactive particle uniforms", Result::InsufficientWork);
        }
        uniforms.fill(0);
        const auto list = device->compute_list_begin();
        if (list < 0)
        {
            return fail(error, "Could not begin inactive particle compute", Result::NotReady);
        }
        device->compute_list_bind_compute_pipeline(list, tracePipeline);
        const auto start = candidate->cursor;
        struct PrepareContext {
            Impl* owner;
            Emitter* candidate;
            std::int64_t list;
            std::uint32_t start, count;
        };
        auto prepare = PrepareContext{this, candidate.get(), list, start, 0};
        const auto recorded = recordParticleSimulation(*device, list, *candidate, candidate->particleResources(),
            uniforms, elapsed, delta, spawnPerSecond, [](void* opaque, std::uint32_t count)
            {
                auto& context = *static_cast<PrepareContext*>(opaque);
                context.count = count;
                context.owner->recordReceipt(context.list, *context.candidate, context.start, count, 0);
                context.owner->device->compute_list_add_barrier(context.list);
                context.owner->device->compute_list_bind_compute_pipeline(context.list, context.owner->tracePipeline);
            }, &prepare, true); // Private zero-time control frames still run the real kernels.
        // Test-only GPU failure: seal recomputes a deliberately wrong
        // admission range after the REAL kernels. Not a forged CPU receipt.
        const auto sealedCount = rejectSealForVerification ?
            (prepare.count == candidate->capacity ? prepare.count - 1u : prepare.count + 1u) : prepare.count;
        recordReceipt(list, *candidate, start, sealedCount, 1);
        device->compute_list_add_barrier(list);
        recordReceipt(list, *candidate, start, prepare.count, 2);
        device->compute_list_add_barrier(list);
        candidate->recordedStart = start;
        candidate->recordedCount = prepare.count;
        device->compute_list_end();
        if (!recorded)
        {
            return fail(error, "Inactive GPU producer was sealed before recording", Result::NotReady);
        }
        if (!recordRenderGraph(*device, renderPipeline, *candidate))
        {
            return fail(error, "Could not record the inactive Render Graph", Result::NotReady);
        }
        if (!publishParticleTexture(*device,
            candidate->selectedPresentation ? selectedPublishPipeline : publishPipeline, *candidate))
        {
            return fail(error, "Could not record inactive presentation", Result::NotReady);
        }
        return Result::Ok;
    }, error);
    if (result == Result::Ok)
    {
        if (!sourcePhysical.isCurrent() || !candidate->sourceTicket.isCurrent())
        {
            return fail(error, "Inactive particle transaction was revoked while recording", Result::NotReady);
        }
        candidate->writeSealed = true; // CPU producer seal, not GPU completion.
        pending = std::move(candidate);
    }
    // Failed/aborted candidates use the existing render-thread RID cleanup.
    // This is NOT a fence-authorized reusable generation slot.
    return result;
}


} // namespace liberafx::godot_adapter
#endif
