// Included inside Impl, exclusively under LIBERAFX_GODOT_TEST_HOOKS.
// Main-thread serialized validation path, NOT an asynchronous/public API.
// Selection is local to the diagnostic/controller session: Impl must not own these
// snapshots (the emitter deleter retains Impl and would form a strong cycle).
struct SelectedSpatialConsumer;
struct SceneConsumerRegistry;
struct CommittedFrame final {
    std::shared_ptr<SelectedSpatialConsumer> spatial;
    std::shared_ptr<SceneConsumerRegistry> scenes;
    gpu::VerificationHostFrame::Frame host;
    gpu::VerificationTopologyFrame::Frame topology;
    std::shared_ptr<const Emitter> owner;
    EmitterFrame cpuFrame;
    double elapsed = 0, delta = 0;
    RID output;
    std::uint32_t selector = 0;
    std::array<std::uint32_t, 9> receipt{};
    std::shared_ptr<gpu::GenerationEpoch> admission = std::make_shared<gpu::GenerationEpoch>();
};
using SelectedFrame = std::shared_ptr<const CommittedFrame>;

struct FrameProposal final {
    gpu::VerificationHostFrame::Frame host;
    SelectedFrame expected;
    gpu::GenerationTicket sourceTicket;
    gpu::GenerationTicket admissionTicket;
    gpu::GenerationTicket physicalTicket;
    std::shared_ptr<Emitter> candidate;
    std::array<std::uint32_t, 9> receipt{};
    double elapsed = 0, delta = 0;
};

struct SelectedLease final {
    SelectedFrame snapshot;
    gpu::GenerationTicket admission, physical, scope;

    auto isCurrent() const -> bool
    {
        return snapshot && admission.isCurrent() && physical.isCurrent() && scope.isCurrent() &&
            snapshot->host && snapshot->host->isCurrent() && !snapshot->host->terminal() &&
            scope.origin == snapshot->owner->scopeEpoch;
    }
};


// Private image ABI: one header row, then the unchanged particle/custom rows.
// Five RGBA32F texels carry all nine receipt uints plus the selector as u16 pairs.
static auto selectedImageMatches(const Emitter& owner, const PackedByteArray& image,
    const std::array<std::uint32_t, 9>& receipt, std::uint32_t selector) -> bool
{
    if (!owner.selectedPresentation || owner.presentationColumns == 0 || owner.presentationStride < 5)
    {
        return false;
    }
    const auto rows = (owner.capacity + owner.presentationColumns - 1u) / owner.presentationColumns;
    const auto bytes = std::uint64_t{owner.presentationColumns} * owner.presentationStride * (rows + 1u) * 16;
    if (image.size() != bytes)
    {
        return false;
    }
    for (auto index = std::size_t{}; index < 10; ++index)
    {
        const auto value = index < receipt.size() ? receipt[index] : selector;
        if (floatWord(image.ptr() + index * 8) != float(value & 65535u) ||
            floatWord(image.ptr() + index * 8 + 4) != float(value >> 16u))
        {
            return false;
        }
    }
    return true;
}

static auto prepareSelectedMaterial(Emitter& candidate, const std::array<std::uint32_t, 9>& receipt,
    std::uint32_t selector, String& error) -> Result
{
    if (!candidate.privateSelectionFixture || !candidate.selectedPresentation ||
        candidate.texture.is_valid() || candidate.generatedTexture || candidate.hasSpriteAnimation ||
        !candidate.proceduralMaterial.empty())
    {
        return fail(error, "Selected material requires frozen static-white fixture inputs", Result::NotReady);
    }
    // Native material/Texture2DRD belong to this candidate; never retarget an
    // older generation's wrapper. This does NOT authorize SceneTree attachment.
    auto expected = PackedVector4Array{};
    if (expected.resize(5) != OK)
    {
        return fail(error, "Could not allocate selected image header", Result::InsufficientWork);
    }
    for (auto index = std::size_t{}; index < 5; ++index)
    {
        const auto first = receipt[index * 2];
        const auto second = index == 4 ? selector : receipt[index * 2 + 1];
        expected.set(index, Vector4(first & 65535u, first >> 16u, second & 65535u, second >> 16u));
    }
    candidate.material.instantiate();
    candidate.outputTexture.instantiate();
    candidate.outputTexture->set_texture_rd_rid(candidate.output);
    candidate.material->set_shader(makeParticleMaterialShader(candidate.additive, true));
    candidate.material->set_shader_parameter("particle_state", candidate.outputTexture);
    candidate.material->set_shader_parameter("particle_state_columns", int(candidate.presentationColumns));
    candidate.material->set_shader_parameter("particle_state_stride", int(candidate.presentationStride));
    candidate.material->set_shader_parameter("particle_custom_stride", int(candidate.customFloatStride));
    candidate.material->set_shader_parameter("particle_size_scale", candidate.sizeScale);
    candidate.material->set_shader_parameter("selected_frame_header", expected);
    return Result::Ok;
}

auto acquireSelected(const SelectedFrame& selected) const -> SelectedLease
{
    if (!Thread::is_main_thread() || stopping || !selected || selected->selector == 0 ||
        !selected->owner || !selected->owner->privateSelectionFixture)
    {
        return {};
    }
    auto lease = SelectedLease{selected, gpu::captureGeneration(selected->admission),
        gpu::captureGeneration(selected->owner->epoch), selected->owner->sourceTicket};
    return lease.isCurrent() ? lease : SelectedLease{};
}

auto stageFromExpectedSource(const SelectedFrame& expected, const EmitterFrame& inputs,
    FrameProposal& proposal, double elapsed, double delta, String& error, bool rejectSeal = false,
    bool forceRoot = false, bool lifecyclePulse = false) -> Result
{
    if (!Thread::is_main_thread() || stopping || !expected || !expected->owner ||
        !expected->host || !expected->host->emissionOpen() ||
        expected->host->clock().effectTime != expected->elapsed ||
        expected->host->clock().realTime != expected->elapsed ||
        !expected->owner->privateSelectionFixture || proposal.candidate ||
        !gpu::captureGeneration(expected->admission).isCurrent() ||
        !std::isfinite(delta) || delta < 0 || !std::isfinite(elapsed) ||
        elapsed != expected->elapsed + delta)
    {
        return fail(error, "Selected staging requires an admitted static-white fixture", Result::InvalidArgument);
    }
    const auto& source = *expected->owner;
    auto host = gpu::VerificationHostFrame::Frame{};
    const auto hostPrepared = gpu::VerificationHostFrame::prepare(expected->host, elapsed, delta, 1, false, host,
        expected->admission->value(), forceRoot, lifecyclePulse);
    if (hostPrepared != Result::Ok || host->clock().effectTime != elapsed || host->clock().effectDelta != delta ||
        host->clock().realTime != elapsed || host->clock().realDelta != delta ||
        (!host->terminal() && !host->emissionOpen()))
    {
        return fail(error, "Private Host VM/clock proposal could not be prepared",
            hostPrepared != Result::Ok ? hostPrepared : Result::NotReady);
    }
    const auto sourcePhysical = gpu::captureGeneration(source.epoch);
    auto candidate = std::shared_ptr<Emitter>{};
    auto frozenInputs = inputs;
    if (forceRoot)
    {
        frozenInputs.pendingBurst = 0;
        frozenInputs.emissionOpen = false;
        frozenInputs.emissionSeconds = 0;
    }
    const auto staged = recordInactiveFrame(source, frozenInputs, candidate, elapsed, delta, 0, error,
        rejectSeal, host);
    if (staged != Result::Ok)
    {
        return staged;
    }
    // Derive the entire expected tuple from the actual source payload and the
    // recorded admission range, not from a CPU "GPU succeeded" flag.
    auto tuple = std::array<std::uint32_t, 9>{};
    const auto inspected = runOnRenderThread([&]() -> Result
    {
        const auto particles = device->buffer_get_data(source.particles);
        if (particles.size() != source.capacity * particleStride)
        {
            return Result::NotReady;
        }
        auto last = std::uint64_t{};
        if (expected->selector != 0)
        {
            const auto prior = device->buffer_get_data(source.particleReceipt);
            if (prior.size() != 36)
            {
                return Result::NotReady;
            }
            for (auto index = std::size_t{}; index < tuple.size(); ++index)
            {
                if (word(prior.ptr() + index * 4) != expected->receipt[index])
                {
                    return Result::NotReady;
                }
            }
            last = std::uint64_t{expected->receipt[3]} | (std::uint64_t{expected->receipt[4]} << 32);
        }
        auto births = 0u;
        for (auto index = 0u; index < source.capacity; ++index)
        {
            const auto alive = word(particles.ptr() + index * particleStride + 68);
            if (alive > 1 || (expected->selector == 0 && alive != 0))
            {
                return Result::NotReady;
            }
            if (alive == 0 && (index + source.capacity - candidate->recordedStart) % source.capacity <
                candidate->recordedCount)
            {
                ++births;
            }
        }
        if (last > std::uint64_t(std::numeric_limits<std::int64_t>::max()) - births)
        {
            return Result::NotReady;
        }
        last += births;
        tuple = {1u, std::uint32_t(candidate->recordedScope), std::uint32_t(candidate->recordedScope >> 32),
            std::uint32_t(last), std::uint32_t(last >> 32), births, candidate->recordedSourceSelector,
            std::uint32_t(candidate->recordedNonce), std::uint32_t(candidate->recordedNonce >> 32)};
        return Result::Ok;
    }, error);
    if (inspected != Result::Ok || !sourcePhysical.isCurrent())
    {
        return fail(error, "Could not derive the selected frame receipt tuple",
            inspected != Result::Ok ? inspected : Result::NotReady);
    }
    proposal = FrameProposal{std::move(host), expected, candidate->sourceTicket, gpu::captureGeneration(expected->admission),
        sourcePhysical, std::move(candidate), tuple, elapsed, delta};
    return Result::Ok;
}

#include "LibraFxGodotGpuSpatial.inc"

auto commitSelected(SelectedFrame& selected, FrameProposal& proposal, String& error,
    bool spatial = false, bool rejectPreparedSpatial = false) -> Result
{
    const auto sourceStillSelected = [&]()
    {
        return !stopping && selected && selected == proposal.expected && selected->owner && proposal.sourceTicket.isCurrent() &&
            selected->host && proposal.host && proposal.host->isPreparedFrom(selected->host) &&
            proposal.host->clock().effectTime == proposal.elapsed &&
            proposal.host->clock().effectDelta == proposal.delta &&
            proposal.host->clock().realTime == proposal.elapsed &&
            proposal.host->clock().realDelta == proposal.delta &&
            proposal.host->clock().timeScale == 1 &&
            (proposal.host->terminal() || proposal.host->emissionOpen()) &&
            proposal.sourceTicket.origin == selected->owner->scopeEpoch && proposal.admissionTicket.isCurrent() &&
            proposal.admissionTicket.origin == selected->admission;
    };
    if (!Thread::is_main_thread() || stopping || !sourceStillSelected() || !proposal.physicalTicket.isCurrent() ||
        proposal.physicalTicket.origin != selected->owner->epoch || !proposal.candidate ||
        proposal.candidate.use_count() != 1 || !proposal.candidate->writeSealed ||
        proposal.candidate->verificationHost != proposal.host ||
        !proposal.candidate->privateSelectionFixture ||
        !gpu::captureGeneration(proposal.candidate->epoch).isCurrent() ||
        proposal.candidate->sourceTicket.origin != proposal.sourceTicket.origin ||
        proposal.candidate->sourceTicket.revision != proposal.sourceTicket.revision ||
        proposal.elapsed != selected->elapsed + proposal.delta)
    {
        return fail(error, "Selected frame proposal is stale, aliased or unsealed", Result::NotReady);
    }
    const auto& candidate = *proposal.candidate;
    const auto selector = (((candidate.recordedSourceSelector >> 1u) + 1u) << 1u) |
        ((candidate.recordedSourceSelector & 1u) ^ 1u);
    auto observedReceipt = std::array<std::uint32_t, 9>{};
    auto sourceParticles = PackedByteArray{}, candidateParticles = PackedByteArray{};
    auto identityBytes = PackedByteArray{}, planBytes = PackedByteArray{};
    const auto completed = runOnRenderThread([&]() -> Result
    {
        // All recording, including presentation, precedes this all-frame GPU
        // fence wait in Godot 4.7-stable. force_sync alone is never the proof.
        const auto receipt = device->buffer_get_data(candidate.particleReceipt);
        const auto target = device->buffer_get_data(candidate.frameSelector);
        {
            const auto output = device->texture_get_data(candidate.output, 0);
            sourceParticles = device->buffer_get_data(selected->owner->particles);
            candidateParticles = device->buffer_get_data(candidate.particles);
            identityBytes = device->buffer_get_data(candidate.identityIds);
            planBytes = device->buffer_get_data(candidate.expectedBirths);
            if (sourceParticles.size()!=candidate.capacity*80 || candidateParticles.size()!=candidate.capacity*80 ||
                identityBytes.size()!=candidate.capacity*8 || planBytes.size()!=candidate.capacity*4 ||
                !selectedImageMatches(candidate,output,proposal.receipt,selector))
            {
                return Result::NotReady;
            }
        }
        if (receipt.size() != 36 || target.size() != 4 || word(target.ptr()) != selector)
        {
            return Result::NotReady;
        }
        for (auto index = std::size_t{}; index < proposal.receipt.size(); ++index)
        {
            observedReceipt[index] = word(receipt.ptr() + index * 4);
            if (observedReceipt[index] != proposal.receipt[index])
            {
                return Result::NotReady;
            }
        }
        return Result::Ok;
    }, error);
    if (completed != Result::Ok || !sourceStillSelected() || !proposal.physicalTicket.isCurrent())
    {
        return fail(error, "Selected receipt/selector/presentation completion was rejected", Result::NotReady);
    }
    const auto prepared = proposal.host->terminal() ? Result::Ok :
        prepareSelectedMaterial(*proposal.candidate, proposal.receipt, selector, error);
    if (prepared != Result::Ok)
    {
        return prepared;
    }
    if (!sourceStillSelected() || !proposal.physicalTicket.isCurrent())
    {
        return fail(error, "Selected material preparation lost source admission", Result::NotReady);
    }
    auto next = std::make_shared<CommittedFrame>();
    next->host = proposal.host;
    {
        auto ids = std::vector<std::uint32_t>(candidate.capacity * 2);
        auto planned = std::vector<std::uint32_t>(candidate.capacity);
        for (auto index = std::size_t{}; index < ids.size(); ++index)
        {
            ids[index] = word(identityBytes.ptr() + index * 4);
        }
        for (auto index = std::size_t{}; index < planned.size(); ++index)
        {
            planned[index] = word(planBytes.ptr() + index * 4);
        }
        const auto topologyPrepared = gpu::VerificationTopologyFrame::prepare(selected->topology,
            sourceParticles.ptr(), candidateParticles.ptr(), ids.data(), planned.data(), candidate.capacity,
            candidate.recordedStart, candidate.recordedCount, selected->selector, observedReceipt, next->topology);
        if (topologyPrepared != Result::Ok)
        {
            return fail(error, "Actual GPU lifecycle ID readback could not form an owned topology", topologyPrepared);
        }
    }
    next->cpuFrame = static_cast<const EmitterFrame&>(candidate);
    next->elapsed = proposal.elapsed;
    next->delta = proposal.delta;
    next->output = candidate.output;
    next->selector = selector;
    next->receipt = proposal.receipt;
    next->owner = std::move(proposal.candidate); // No mutable producer alias remains.
    if (spatial && !proposal.host->terminal())
    {
        const auto attached = prepareExclusiveSpatial(next, error);
        if (attached != Result::Ok)
        {
            return attached; // Candidate scene tears down; old selection is unchanged.
        }
        if (rejectPreparedSpatial)
        {
            return fail(error, "Injected abort after actual native scene preparation", Result::NotReady);
        }
    }
    if (!sourceStillSelected() || !proposal.physicalTicket.isCurrent())
    {
        return fail(error, "Selected scene preparation lost source admission", Result::NotReady);
    }
    if (!next->topology || next->topology->receipt() != observedReceipt ||
        proposal.host->validatePublication(selected->host, proposal.admissionTicket.revision, selected->selector,
            observedReceipt, proposal.receipt, selector) != Result::Ok)
    {
        return fail(error, "Private Host generation/revision/ACK/receipt binding rejected", Result::NotReady);
    }
    const auto previous = selected;
    // THE commit point: the isolated real Host/VM + owned event ledger, complete
    // clock/cursor/burst/transform, resource owner,
    // presentation, selector and tuple become selected together. Render tasks
    // capture a SelectedLease, never independent mutable active scalar fields.
    selected = std::move(next);
    if (previous->scenes)
    {
        previous->scenes->admission->close(); // No additional native aliases of a retired selection.
    }
    previous->admission->close(); // Revoke selected admission, NOT the scope.
    previous->owner->epoch->close(); // Leases still pin bytes until final fence/free.
    if (selected->host->terminal())
    {
        // No new native scene exists for the terminal cohort. Detach every
        // known old alias before exposing the real Host event to the caller.
        // Already-submitted GPU work still needs its separate final drain.
        auto detached = false;
        try
        {
            detached = closeSceneConsumers(previous->scenes) == Result::Ok;
        }
        catch (...)
        {
            // Publication already happened: NEVER report an ordinary rollback.
        }
        if (!detached || stopping || !selected->host->isCurrent())
        {
            selected->admission->close();
            selected->host->cancelScope();
            selected->owner->scopeEpoch->close();
            return fail(error, "Terminal cohort published but native detach failed; isolated, not rolled back",
                Result::NotReady);
        }
    }
    return Result::Ok;
}

auto readSelected(const SelectedLease& lease, PackedByteArray& particles, PackedByteArray& output,
    RID& selectedOutput, String& error) -> Result
{
    if (!Thread::is_main_thread() || stopping || !lease.isCurrent())
    {
        return fail(error, "Selected diagnostic lease is stale", Result::NotReady);
    }
    auto readParticles = PackedByteArray{}, readOutput = PackedByteArray{};
    const auto result = runOnRenderThread([&]() -> Result
    {
        const auto& snapshot = *lease.snapshot;
        const auto& owner = *snapshot.owner;
        const auto target = device->buffer_get_data(owner.frameSelector);
        const auto receipt = device->buffer_get_data(owner.particleReceipt);
        if (target.size() != 4 || receipt.size() != 36 || word(target.ptr()) != snapshot.selector)
        {
            return Result::NotReady;
        }
        for (auto index = std::size_t{}; index < snapshot.receipt.size(); ++index)
        {
            if (word(receipt.ptr() + index * 4) != snapshot.receipt[index])
            {
                return Result::NotReady;
            }
        }
        readParticles = device->buffer_get_data(owner.particles);
        readOutput = device->texture_get_data(snapshot.output, 0);
        return readParticles.size() == owner.capacity * particleStride &&
            selectedImageMatches(owner, readOutput, snapshot.receipt, snapshot.selector) ?
            Result::Ok : Result::NotReady;
    }, error);
    if (result != Result::Ok || !lease.isCurrent())
    {
        return fail(error, "Selected diagnostic GPU readback failed or was revoked", Result::NotReady);
    }
    particles = std::move(readParticles);
    output = std::move(readOutput);
    selectedOutput = lease.snapshot->output;
    return Result::Ok;
}

auto createSelectedFixture(SelectedFrame& output, String& error, bool lifecycleEvents = false) -> Result
{
    // Explicit built-in white fixture, not a fallback for authored/generated
    // assets. Zero-instruction LGPK uses the REAL interpreter's default spawn
    // and age update. No sampled textures, producers, material or FlowMap op.
    auto config = EmitterConfig{};
    config.capacity = 4;
    config.spawnRate = 0;
    config.seed = 27;
    for (auto stage = 0u; stage < 2; ++stage)
    {
        auto& packet = config.kernels[stage].packet;
        if (packet.resize(blockBytes) != OK)
        {
            return Result::InsufficientWork;
        }
        packet.fill(0);
        std::memcpy(packet.ptrw(), "LGPK", 4);
        putWord(packet.ptrw() + 4, 1);
        putWord(packet.ptrw() + 8, blockBytes);
        putWord(packet.ptrw() + 20, stage);
        putWord(packet.ptrw() + 24, particleStride);
        putWord(packet.ptrw() + 28, 48);
        putWord(packet.ptrw() + 48, stage == 1 ? 1u : 0u);
    }
    auto root = std::shared_ptr<Emitter>(new Emitter(makeEmitter(std::move(config))),
        [context = shared_from_this()](Emitter* emitter) mutable { delete emitter; context.reset(); });
    root->privateValidation = true;
    root->privateSelectionFixture = true;
    // The Impl-owned empty texture stands in as flow map 0 so candidates freeze a real texture.
    // These kernels never sample it.
    root->flowMaps[0] = emptyField;
    if (!root->flowMaps[0].is_valid())
    {
        fail(error, "Static-white selection fixture needs the adapter empty flow texture", Result::NotReady);
        return Result::NotReady;
    }
    auto initial = std::make_shared<CommittedFrame>();
    if (gpu::VerificationHostFrame::create(lifecycleEvents ? gpu::VerificationHostFrame::eventFixture() :
        gpu::VerificationHostFrame::clockFixture(), 0.875, 0.875,
        initial->host) != Result::Ok)
    {
        return Result::NotReady;
    }
    root->verificationHost = initial->host;
    if (runOnRenderThread([&]() -> Result
        {
            return setupEmitter(*device, shader, publishShader, publishPipeline,
                fieldSampler, emptyField, renderShader, standIns, *root, error);
        }, error) != Result::Ok)
    {
        return Result::NotReady;
    }
    initial->owner = root;
    initial->cpuFrame = static_cast<const EmitterFrame&>(*root);
    initial->elapsed = 0.875; // Explicit fixture clock before its first 0.125 step.
    initial->output = root->output;
    output = std::move(initial);
    return Result::Ok;
}

auto verifySelectedCommit(Dictionary& fields, String& error) -> bool
{
    auto selected = SelectedFrame{};
    if (createSelectedFixture(selected, error) != Result::Ok)
    {
        return false;
    }
    auto inputs = selected->cpuFrame;
    inputs.pendingBurst = 1;
    inputs.lastBurstCounter = 7;
    inputs.emissionSeconds = 0.125;
    inputs.remainder = 0.25;
    inputs.emitterTransform[12] = 3.0f;
    auto first = FrameProposal{}, sibling = FrameProposal{};
    const auto bootstrap = selected;
    if (stageFromExpectedSource(selected, inputs, first, 1.0, 0.125, error) != Result::Ok ||
        stageFromExpectedSource(selected, inputs, sibling, 1.0, 0.125, error) != Result::Ok)
    {
        return false;
    }
    // Abort a completed real GPU proposal: selected CPU state/output unchanged.
    sibling = {};
    if (bootstrap->host->clock().effectTime != 0.875 || !bootstrap->host->events().empty())
    {
        return false;
    }
    auto* spatialRoot = memnew(godot::Node3D);
    const auto spatialResult = attachEmitter(*spatialRoot, *first.candidate, error);
    const auto spatialRejected = spatialResult == Result::NotReady && spatialRoot->get_child_count() == 0 &&
        first.candidate->visualId == 0 && first.candidate->material.is_null() && first.candidate->outputTexture.is_null();
    memdelete(spatialRoot);
    if (!spatialRejected)
    {
        error = "Selected candidate was not rejected cleanly by the spatial attachment boundary";
        return false;
    }
    error = String{};
    if (selected != bootstrap || selected->cpuFrame.frame != 0 || selected->cpuFrame.pendingBurst != 0 ||
        commitSelected(selected, first, error) != Result::Ok)
    {
        return false;
    }
    first = {};
    auto lease = acquireSelected(selected);
    auto particles = PackedByteArray{}, output = PackedByteArray{};
    auto selectedOutput = RID{};
    const auto headerBytes = std::uint64_t{selected->owner->presentationColumns} * selected->owner->presentationStride * 16;
    if (!lease.isCurrent() || selected->cpuFrame.frame != 1 || selected->cpuFrame.cursor != 1 ||
        selected->cpuFrame.pendingBurst != 0 || selected->cpuFrame.lastBurstCounter != 7 ||
        selected->cpuFrame.emissionSeconds != 0.125 || selected->cpuFrame.remainder != 0.25 ||
        selected->cpuFrame.emitterTransform != inputs.emitterTransform || selected->selector != 5 ||
        selected->elapsed != 1.0 || selected->delta != 0.125 ||
        readSelected(lease, particles, output, selectedOutput, error) != Result::Ok ||
        selectedOutput != selected->owner->output || word(particles.ptr() + 68) != 1 ||
        std::memcmp(output.ptr() + headerBytes, particles.ptr(), 16) != 0 ||
        floatWord(output.ptr() + headerBytes + 32) != 1.0f || floatWord(output.ptr() + headerBytes + 44) != 1.0f)
    {
        return false;
    }
    fields["selected_state"] = particles;
    fields["selected_output"] = output;
    fields["selected_selector"] = std::int64_t(selected->selector);
    fields["selected_cpu_frame"] = std::int64_t(selected->cpuFrame.frame);
    fields["selected_cpu_cursor"] = std::int64_t(selected->cpuFrame.cursor);
    fields["selected_cpu_elapsed"] = selected->elapsed;
    auto clockValue = std::array<double, 4>{};
    auto clockWidth = std::uint8_t{};
    auto clockId = std::array<std::uint8_t, 16>{};
    clockId[15] = 1;
    if (!selected->host || selected->host->clock().effectTime != selected->elapsed ||
        selected->host->rootValue(clockId.data(), clockValue.data(), clockWidth) != Result::Ok ||
        clockWidth != 1 || clockValue[0] != selected->elapsed || bootstrap->host->clock().effectTime != 0.875)
    {
        return false;
    }
    fields["selected_host_vm_clock_contract"] = true;
    fields["selected_output_header_rows"] = 1;
    if (!selected->owner->frozenFlowMaps[0].is_valid() ||
        selected->owner->flowMaps[0] != selected->owner->frozenFlowMaps[0] ||
        selected->owner->flowMaps[0] == bootstrap->owner->flowMaps[0] ||
        runOnRenderThread([&]() -> Result
        {
            const auto prior = device->texture_get_data(bootstrap->owner->flowMaps[0], 0);
            const auto frozen = device->texture_get_data(selected->owner->flowMaps[0], 0);
            return !frozen.is_empty() && prior == frozen ? Result::Ok : Result::NotReady;
        }, error) != Result::Ok)
    {
        return false;
    }
    fields["selected_frozen_flow_contract"] = true;
    // CPU receiver faults on COPIES of real image bytes, not GPU fault evidence.
    // Every receipt word and selector must participate, including high halves.
    for (auto index = std::size_t{}; index < 20; ++index)
    {
        auto corrupted = output;
        const auto previous = floatWord(corrupted.ptr() + index * 4);
        putFloat(corrupted.ptrw() + index * 4, previous == 65535.0f ? 0.0f : previous + 1.0f);
        if (selectedImageMatches(*selected->owner, corrupted, selected->receipt, selected->selector))
        {
            return false;
        }
    }
    // Fail the REAL GPU seal before image publication. The selected owner and
    // CPU state must stay intact; the rejected candidate image must be empty.
    auto rejectedImage = std::shared_ptr<Emitter>{};
    auto retained = selected;
    if (recordInactiveFrame(*selected->owner, selected->cpuFrame, rejectedImage, 1.125, 0.125, 0, error, true) != Result::Ok ||
        runOnRenderThread([&]() -> Result
        {
            const auto receipt = device->buffer_get_data(rejectedImage->particleReceipt);
            const auto image = device->texture_get_data(rejectedImage->output, 0);
            const auto priorImage = device->texture_get_data(selected->output, 0);
            const auto target = device->buffer_get_data(rejectedImage->frameSelector);
            if (receipt.size() != 36 || word(receipt.ptr()) == 1 || target.size() != 4 ||
                word(target.ptr()) != 0 || image.is_empty() || priorImage != output ||
                !std::all_of(image.ptr(), image.ptr() + image.size(), [](auto value) { return value == 0; }))
            {
                return Result::NotReady;
            }
            return Result::Ok;
        }, error) != Result::Ok || selected != retained || selected->elapsed != 1.0 ||
        selected->cpuFrame.cursor != 1 || selected->cpuFrame.lastBurstCounter != 7 ||
        selected->host != retained->host || selected->host->clock().effectTime != 1.0)
    {
        return false;
    }
    rejectedImage.reset();
    retained.reset();
    fields["selected_failed_image_empty_contract"] = true;
    fields["selected_image_header_contract"] = true;
    fields["selected_spatial_draw_supported"] = false;
    // Bootstrap still retains its descriptor inputs here. Replay on the REAL
    // receipt pipeline must leave a finalized descriptor completely unchanged.
    if (runOnRenderThread([&]() -> Result
        {
            const auto list = device->compute_list_begin();
            if (list < 0)
            {
                return Result::NotReady;
            }
            recordReceipt(list, *selected->owner, 0, 1, 1);
            device->compute_list_end();
            const auto receipt = device->buffer_get_data(selected->owner->particleReceipt);
            const auto target = device->buffer_get_data(selected->owner->frameSelector);
            if (receipt.size() != 36 || target.size() != 4 || word(target.ptr()) != selected->selector)
            {
                return Result::NotReady;
            }
            for (auto index = std::size_t{}; index < selected->receipt.size(); ++index)
            {
                if (word(receipt.ptr() + index * 4) != selected->receipt[index])
                {
                    return Result::NotReady;
                }
            }
            return Result::Ok;
        }, error) != Result::Ok)
    {
        return false;
    }
    auto next = FrameProposal{}, outOfOrder = FrameProposal{}, failed = FrameProposal{};
    if (stageFromExpectedSource(selected, selected->cpuFrame, next, 1.125, 0.125, error) != Result::Ok ||
        stageFromExpectedSource(selected, selected->cpuFrame, outOfOrder, 1.125, 0.125, error) != Result::Ok ||
        stageFromExpectedSource(selected, selected->cpuFrame, failed, 1.125, 0.125, error) != Result::Ok)
    {
        return false;
    }
    auto before = selected;
    // Same time, wrong Host origin: cannot splice an unrelated VM into an
    // otherwise valid real-GPU proposal, even when both clocks agree.
    const auto preparedHost = failed.host;
    auto foreignRoot = gpu::VerificationHostFrame::Frame{};
    if (gpu::VerificationHostFrame::create(gpu::VerificationHostFrame::clockFixture(), 1.0, 1.0,
            foreignRoot) != Result::Ok ||
        gpu::VerificationHostFrame::prepare(foreignRoot, 1.125, 0.125, 1, false, failed.host) != Result::Ok ||
        commitSelected(selected, failed, error) != Result::NotReady || selected != before)
    {
        return false;
    }
    failed.host = preparedHost;
    error = String{};
    // Same EFFECT time is insufficient: real-time/rate and lifecycle must
    // describe the same frame, not a rescaled interval or a terminated Host.
    for (auto fault = 0u; fault < 2; ++fault)
    {
        const auto hostTime = fault == 0 ? 1.0625 : 1.125;
        const auto hostDelta = fault == 0 ? 0.0625 : 0.125;
        const auto hostScale = fault == 0 ? 2.0 : 1.0;
        if (gpu::VerificationHostFrame::prepare(before->host, hostTime, hostDelta,
                hostScale, fault == 1, failed.host) != Result::Ok ||
            failed.host->clock().effectTime != 1.125 ||
            commitSelected(selected, failed, error) != Result::NotReady || selected != before)
        {
            return false;
        }
        failed.host = preparedHost;
        error = String{};
    }
    // Corrupt the candidate-local target, never the active snapshot/receipt.
    if (runOnRenderThread([&]() -> Result
        {
            return device->buffer_clear(failed.candidate->frameSelector, 0, 4) == OK ? Result::Ok : Result::NotReady;
        }, error) != Result::Ok ||
        commitSelected(selected, failed, error) != Result::NotReady || selected != before ||
        selected->host != before->host || selected->host->clock().effectTime != 1.0)
    {
        return false;
    }
    failed = {};
    error = String{};
    // Keep a valid descriptor target but reject status 3 (Ready|Failed), then
    // separately reject an exact-Ready receipt with the wrong nonce tuple.
    for (auto fault = 0u; fault < 2; ++fault)
    {
        if (stageFromExpectedSource(selected, selected->cpuFrame, failed, 1.125, 0.125, error) != Result::Ok)
        {
            return false;
        }
        auto invalidStatus = PackedByteArray{};
        if (invalidStatus.resize(4) != OK)
        {
            return false;
        }
        putWord(invalidStatus.ptrw(), 3u);
        if (runOnRenderThread([&]() -> Result
            {
                const auto changed = fault == 0 ?
                    device->buffer_update(failed.candidate->particleReceipt, 0, 4, invalidStatus) :
                    device->buffer_clear(failed.candidate->particleReceipt, 28, 8);
                return changed == OK ? Result::Ok : Result::NotReady;
            }, error) != Result::Ok ||
            commitSelected(selected, failed, error) != Result::NotReady || selected != before ||
            selected->host->clock().effectTime != 1.0 ||
            selected->host->rootValue(clockId.data(), clockValue.data(), clockWidth) != Result::Ok ||
            clockValue[0] != 1.0)
        {
            return false;
        }
        failed = {};
        error = String{};
    }
    if (commitSelected(selected, next, error) != Result::Ok || lease.isCurrent() ||
        commitSelected(selected, outOfOrder, error) != Result::NotReady ||
        selected->cpuFrame.frame != 2 || selected->cpuFrame.cursor != 1 ||
        selected->elapsed != 1.125 || selected->delta != 0.125 ||
        selected->host == before->host || selected->host->clock().effectTime != 1.125 ||
        !selected->host->isPreparedFrom(before->host) || before->host->clock().effectTime != 1.0)
    {
        return false;
    }
    next = {};
    outOfOrder = {};
    error = String{};
    auto current = acquireSelected(selected);
    if (readSelected(current, particles, output, selectedOutput, error) != Result::Ok ||
        selectedOutput != selected->output || selectedOutput == before->output ||
        !(floatWord(particles.ptr() + 12) > 0) || selected->selector != 6)
    {
        return false;
    }
    // Closed selected admission denies new reads while an old lease still pins
    // its immutable bytes. Releasing it performs the final GPU drain before free.
    const auto retiredBefore = strictRetirementsCompleted;
    if (readSelected(lease, particles, output, selectedOutput, error) != Result::NotReady ||
        strictRetirementsCompleted != retiredBefore)
    {
        return false;
    }
    before.reset();
    lease = {};
    if (strictRetirementsCompleted != retiredBefore + 1)
    {
        return false;
    }
    error = String{};
    // Physical parent admission is closed, scope remains open: next recording
    // still works. Scope advance/stop reject proposals without changing clocks.
    auto stale = FrameProposal{};
    if (stageFromExpectedSource(selected, selected->cpuFrame, stale, 1.25, 0.125, error) != Result::Ok)
    {
        return false;
    }
    const auto saved = selected;
    const auto savedParticles = particles, savedOutput = output;
    const auto savedOutputRid = selectedOutput;
    selected->host->cancelScope();
    if (commitSelected(selected, stale, error) != Result::NotReady || selected != saved || current.isCurrent() ||
        stale.host->isCurrent() || readSelected(current, particles, output, selectedOutput, error) != Result::NotReady ||
        particles != savedParticles || output != savedOutput || selectedOutput != savedOutputRid)
    {
        return false;
    }
    selected->owner->scopeEpoch->invalidate();
    if (commitSelected(selected, stale, error) != Result::NotReady || selected != saved || current.isCurrent())
    {
        return false;
    }
    selected->owner->scopeEpoch->close();
    if (commitSelected(selected, stale, error) != Result::NotReady || selected != saved)
    {
        return false;
    }
    error = String{};
    fields["selected_output_selection_contract"] = true;
    // Header/guard exist, but no final spatial consumer completion proof.
    fields["selected_spatial_draw_supported"] = false;
    return true;
}
