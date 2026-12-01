// Included after State and the development readback helpers. No public mode.
// Intentionally expensive, serialized GT -> RT -> actual GPU -> GT validation.
#if WITH_DEV_AUTOMATION_TESTS
struct FLibraGpuSelectedReadback final
{
    TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> Source;
    TSharedPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe> Candidate;
    FRHIGPUBufferReadback SourceData{TEXT("LibraGpu.SelectedSource")};
    FRHIGPUBufferReadback Receipt{TEXT("LibraGpu.SelectedReceipt")};
    FRHIGPUBufferReadback Selector{TEXT("LibraGpu.SelectedSelector")};
    FRHIGPUBufferReadback Particles{TEXT("LibraGpu.SelectedParticles")};
    FRHIGPUBufferReadback Ids{TEXT("LibraGpu.SelectedIds")};
    FRHIGPUBufferReadback Plan{TEXT("LibraGpu.SelectedBirthPlan")};
    FRHIGPUBufferReadback Ribbon{TEXT("LibraGpu.SelectedGpuRibbon")};
    FGPUFenceRHIRef Fence;
    TArray<TRefCountPtr<FRDGPooledBuffer>> Programs;
    explicit FLibraGpuSelectedReadback(TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> source)
        : Source(source) {}
};

static auto ReadLibraGpuSelectedDiagnostic(FRHICommandListImmediate& commands,
    const std::shared_ptr<const FLibraGpuSelectedFrame>& selected, TArray<uint8>& bytes) -> bool
{
    const auto admission = liberafx::gpu::captureGeneration(selected->Admission);
    const auto physical = liberafx::gpu::captureGeneration(selected->Owner->Epoch);
    if (!selected->Host || selected->Host->terminal() ||
        !selected->Scope.isCurrent() || !admission.isCurrent() || !physical.isCurrent())
    {
        return false;
    }
    const auto work = MakeShared<FLibraGpuSelectedReadback, ESPMode::ThreadSafe>(selected->Owner);
    FRDGBuilder graph(commands);
    AddEnqueueCopyPass(graph, &work->SourceData, graph.RegisterExternalBuffer(work->Source->Particles), bytes.Num());
    graph.Execute();
    work->Fence = RHICreateGPUFence(TEXT("LibraGpu.SelectedDiagnostic"));
    if (work->Fence) commands.WriteGPUFence(work->Fence);
    commands.SubmitCommandsAndFlushGPU();
    commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    const auto complete = [&]()
    {
        return work->Fence && work->Fence->Poll() && work->SourceData.IsReady();
    };
    while (!complete() && FPlatformTime::Seconds() < deadline)
    {
        FPlatformProcess::SleepNoStats(0.001f);
    }
    if (!complete())
    {
        static auto* quarantine = new TArray<TSharedRef<FLibraGpuSelectedReadback, ESPMode::ThreadSafe>>();
        quarantine->Add(work);
        UE_LOG(LogTemp, Error, TEXT("Libra GPU selected diagnostic timed out; readback and owner quarantined."));
        return false;
    }
    if (!selected->Scope.isCurrent() || !admission.isCurrent() || !physical.isCurrent())
    {
        return false;
    }
    const auto* data = work->SourceData.Lock(bytes.Num());
    if (!data) return false;
    FMemory::Memcpy(bytes.GetData(), data, bytes.Num());
    work->SourceData.Unlock();
    return true;
}

static auto CompleteLibraGpuSelected(FRHICommandListImmediate& commands,
    const TSharedRef<FLibraGpuState, ESPMode::ThreadSafe>& state,
    const std::shared_ptr<const FLibraGpuSelectedFrame>& source, const FLibraGpuFrame& frame,
    std::shared_ptr<FLibraGpuSelectedFrame>& next, FString& error) -> bool
{
    const auto work = MakeShared<FLibraGpuSelectedReadback, ESPMode::ThreadSafe>(source->Owner);
    work->Programs = state->Programs;
    work->Candidate = state->RecordInactiveFrame(commands, frame, error, source->Owner, next->Host, source->bGpuRibbon);
    if (!work->Candidate) return false;
    FRDGBuilder graph(commands);
    AddEnqueueCopyPass(graph, &work->SourceData, graph.RegisterExternalBuffer(work->Source->Particles), state->Capacity * 80);
    AddEnqueueCopyPass(graph, &work->Receipt, graph.RegisterExternalBuffer(work->Candidate->ParticleReceipt), 36);
    AddEnqueueCopyPass(graph, &work->Selector, graph.RegisterExternalBuffer(work->Candidate->FrameSelector), 4);
    AddEnqueueCopyPass(graph, &work->Particles, graph.RegisterExternalBuffer(work->Candidate->Particles), state->Capacity * 80);
    AddEnqueueCopyPass(graph, &work->Ids, graph.RegisterExternalBuffer(work->Candidate->IdentityIds), state->Capacity * 8);
    AddEnqueueCopyPass(graph, &work->Plan, graph.RegisterExternalBuffer(work->Candidate->ExpectedBirths), state->Capacity * 4);
    if (source->bGpuRibbon)
    {
        AddEnqueueCopyPass(graph, &work->Ribbon, graph.RegisterExternalBuffer(work->Candidate->RibbonState), 80);
    }
    graph.Execute();
    work->Fence = RHICreateGPUFence(TEXT("LibraGpu.SelectedProducerAndReadbacks"));
    if (work->Fence) commands.WriteGPUFence(work->Fence);
    commands.SubmitCommandsAndFlushGPU();
    commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    const auto complete = [&]()
    {
        return work->Fence && work->Fence->Poll() && work->SourceData.IsReady() &&
            work->Receipt.IsReady() && work->Selector.IsReady() && work->Particles.IsReady() &&
            work->Ids.IsReady() && work->Plan.IsReady() && (!source->bGpuRibbon || work->Ribbon.IsReady());
    };
    while (!complete() && FPlatformTime::Seconds() < deadline)
    {
        FPlatformProcess::SleepNoStats(0.001f);
    }
    if (!complete())
    {
        // Keep readback staging allocations AND both owners. Their destructors
        // must not run while a failed/timed-out GPU copy can still reference them.
        static auto* quarantine = new TArray<TSharedRef<FLibraGpuSelectedReadback, ESPMode::ThreadSafe>>();
        quarantine->Add(work);
        error = TEXT("Private selected GPU completion failed; readbacks and owners quarantined.");
        return false;
    }
    auto words = std::array<uint32, 9>{};
    auto target = uint32{};
    const auto* receipt = work->Receipt.Lock(36);
    if (!receipt) { error = TEXT("Selected receipt mapping failed."); return false; }
    FMemory::Memcpy(words.data(), receipt, 36);
    work->Receipt.Unlock();
    const auto* selector = work->Selector.Lock(4);
    if (!selector) { error = TEXT("Selected selector mapping failed."); return false; }
    FMemory::Memcpy(&target, selector, 4);
    work->Selector.Unlock();
    auto before = std::vector<std::uint8_t>(state->Capacity * 80);
    auto after = std::vector<std::uint8_t>(state->Capacity * 80);
    auto ids = std::vector<std::uint32_t>(state->Capacity * 2);
    auto plan = std::vector<std::uint32_t>(state->Capacity);
    const auto* particles = static_cast<const uint8*>(work->SourceData.Lock(state->Capacity * 80));
    if (!particles) { error = TEXT("Selected source mapping failed."); return false; }
    auto valid = true;
    FMemory::Memcpy(before.data(), particles, before.size());
    auto births = uint32{};
    for (auto index = 0u; index < uint32(state->Capacity); ++index)
    {
        auto alive = uint32{};
        FMemory::Memcpy(&alive, particles + index * 80 + 68, 4);
        if (alive > 1 || (source->Selector == 0 && alive != 0)) valid = false;
        if (alive == 0 && (index + uint32(state->Capacity) - frame.SpawnStart) %
            uint32(state->Capacity) < frame.SpawnCount) ++births;
    }
    work->SourceData.Unlock();
    const auto copy = [](FRHIGPUBufferReadback& readback, void* output, uint32 bytes)
    {
        const auto* mapped = readback.Lock(bytes);
        if (!mapped)
        {
            return false;
        }
        FMemory::Memcpy(output, mapped, bytes);
        readback.Unlock();
        return true;
    };
    if (!copy(work->Particles, after.data(), uint32(after.size())) ||
        !copy(work->Ids, ids.data(), uint32(ids.size() * 4)) ||
        !copy(work->Plan, plan.data(), uint32(plan.size() * 4)))
    {
        error = TEXT("Actual GPU topology readback mapping failed.");
        return false;
    }
    auto last = uint64(source->Receipt[3]) | (uint64(source->Receipt[4]) << 32);
    if (last > uint64(MAX_int64) - births) valid = false;
    else last += births;
    const auto& candidate = *work->Candidate;
    const auto expected = std::array<uint32, 9>{1u, uint32(candidate.RecordedScope),
        uint32(candidate.RecordedScope >> 32), uint32(last), uint32(last >> 32), births,
        candidate.RecordedSourceSelector, uint32(candidate.RecordedNonce), uint32(candidate.RecordedNonce >> 32)};
    const auto expectedSelector = (((candidate.RecordedSourceSelector >> 1u) + 1u) << 1u) |
        ((candidate.RecordedSourceSelector & 1u) ^ 1u);
    if (!valid || words != expected || target != expectedSelector || !source->Scope.isCurrent() ||
        !candidate.SourceTicket.isCurrent())
    {
        error = TEXT("Selected receipt, selector or source validation rejected the candidate.");
        return false;
    }
    if (liberafx::gpu::VerificationTopologyFrame::prepare(source->Topology, before.data(), after.data(),
            ids.data(), plan.data(), state->Capacity, frame.SpawnStart, frame.SpawnCount, source->Selector,
            words, next->Topology) != liberafx::Result::Ok)
    {
        error = TEXT("Actual GPU lifecycle IDs/birth plan could not form a complete topology cohort.");
        return false;
    }
    next->Owner = work->Candidate.ToSharedRef();
    if (source->bGpuRibbon)
    {
        auto ribbonState = liberafx::gpu::OrderedRibbonWire::State{};
        if (!copy(work->Ribbon, ribbonState.data(), 80) ||
            !liberafx::gpu::OrderedRibbonWire::matches(ribbonState, words, target, state->Capacity))
        {
            error = TEXT("GPU ordered topology/mesh failed; no Host/event/particle publication.");
            return false;
        }
    }
    next->bGpuRibbon = source->bGpuRibbon;
    next->Receipt = words;
    next->RequiredReceipt = expected;
    next->Selector = target;
    return true;
}

bool ULibraGpuEffectRuntime::BeginSelectedVerification(bool lifecycleEvents, bool gpuRibbon,
    std::shared_ptr<void> physicalBudget)
{
    check(IsInGameThread());
    if (!State || State->bFluid2D || State->PrivateSelection.load() || Elapsed != 0 || FrameIndex != 0 ||
        PendingBurst != 0 || bHasDrawTransform || EmitterTransform != FMatrix44f::Identity ||
        (gpuRibbon && State->Capacity > int32(liberafx::gpu::OrderedRibbonWire::maxCapacity)))
    {
        LastError = TEXT("Private selection requires a fresh particle scope with identity presentation.");
        return false;
    }
    const auto state = State.ToSharedRef();
    auto host = liberafx::gpu::VerificationHostFrame::Frame{};
    if (liberafx::gpu::VerificationHostFrame::create(
            lifecycleEvents ? liberafx::gpu::VerificationHostFrame::eventFixture() :
                liberafx::gpu::VerificationHostFrame::clockFixture(), 0, 0, host,
            state->SelectionInputs->value()) != liberafx::Result::Ok)
    {
        LastError = TEXT("Private verification Host could not be independently reserved.");
        return false;
    }
    auto accepted = false;
    auto error = FString{};
    state->PrivateSelection.store(true); // RT must not publish the empty root via legacy rendering.
    ENQUEUE_RENDER_COMMAND(LibraGpuBeginSelected)([state, host, gpuRibbon, physicalBudget, &accepted, &error](FRHICommandListImmediate& commands)
    {
        if (!liberafx::gpu::captureGeneration(state->ScopeEpoch).isCurrent() || state->Capacity <= 0 ||
            state->Capacity > 4096 || state->CustomFloatStride != 0 || state->PixelCount != 0 ||
            !state->RendererMaterials.IsEmpty() || state->Flow.IsEmpty() || state->DrawTransform != FMatrix44f::Identity)
        {
            error = TEXT("Private selection does not freeze custom/material/unsupported payloads.");
            return;
        }
        for (const auto& texture : state->Textures)
        {
            if (!texture.bBuiltinWhite || texture.bGenerated)
            {
                error = TEXT("Private selection cannot freeze external or generated textures.");
                return;
            }
        }
        auto stage = 0;
        auto renderers = 0;
        for (const auto& step : state->Flow)
        {
            if (step.bSpriteAnimation)
            {
                error = TEXT("Private selection does not freeze sprite timelines.");
                return;
            }
            if (step.Kind == TEXT("RenderBillboard"))
            {
                if (stage != 2) { error = TEXT("Topology draw precedes complete Spawn/Update."); return; }
                ++renderers;
                if (gpuRibbon && renderers!=1)
                {
                    error=TEXT("Private GPU Ribbon requires exactly one explicit renderer.");
                    return;
                }
            }
            else if (stage >= 2 || step.Kind != (stage == 0 ? TEXT("Spawn") : TEXT("Update")))
            {
                error = TEXT("Topology requires one Spawn then one Update.");
                return;
            }
            else ++stage;
        }
        if (stage != 2 || (gpuRibbon && renderers!=1))
        {
            error = TEXT("Topology simulation stages or the single GPU Ribbon renderer are missing.");
            return;
        }
        state->ParticleResources->bStrictRetirement = true;
        state->ParticleResources->PhysicalBudget=physicalBudget;
        if (!state->DispatchParticles(commands, FLibraGpuFrame{},state->ParticleResources))
        {
            error=TEXT("Private empty initialization could not be recorded.");
            return; // No initialized root if producer/fence recording failed.
        }
        if (!state->ParticleResources->Particles) return;
        auto initial = std::make_shared<FLibraGpuSelectedFrame>(state->ParticleResources);
        initial->Host = host;
        initial->bGpuRibbon = gpuRibbon;
        state->ParticleResources->VerificationHost = host;
        std::shared_ptr<const FLibraGpuSelectedFrame> published = initial;
        std::atomic_store(&state->Selected, std::move(published));
        accepted = true;
    });
    FlushRenderingCommands(); // CPU queue drain only. Root selector remains zero.
    if (!accepted || State.Get() != &state.Get() || !liberafx::gpu::captureGeneration(state->ScopeEpoch).isCurrent())
    {
        state->PrivateSelection.store(false);
        if (physicalBudget)
        {
            // Partially recorded root/program initialization is not reusable.
            // Do not reopen legacy rendering or reuse unsubmitted program data.
            state->ScopeEpoch->close();
        }
        LastError = error.IsEmpty() ? TEXT("Private selected initialization was revoked.") : error;
        return false;
    }
    LastError.Reset();
    return true;
}

// Owner-thread pull of the CURRENT cohort only. No callbacks and no GPU ACK.
static auto ClaimLibraSelectedHost(const TSharedRef<FLibraGpuState, ESPMode::ThreadSafe>& state,
    liberafx::gpu::VerificationEventCursor& cursor, liberafx::SpawnableHostEvent& event) -> liberafx::Result
{
    check(IsInGameThread());
    const auto selected = std::atomic_load(&state->Selected);
    if (!selected || !selected->Host || !selected->Scope.isCurrent() ||
        !liberafx::gpu::captureGeneration(selected->Admission).isCurrent())
    {
        return liberafx::Result::NotReady;
    }
    return selected->Host->claimEvent(cursor, event);
}

static auto AcknowledgeLibraSelectedHost(const TSharedRef<FLibraGpuState, ESPMode::ThreadSafe>& state,
    const liberafx::gpu::VerificationEventCursor& cursor) -> liberafx::Result
{
    check(IsInGameThread());
    const auto selected = std::atomic_load(&state->Selected);
    if (!selected || !selected->Host || !selected->Scope.isCurrent() ||
        !liberafx::gpu::captureGeneration(selected->Admission).isCurrent())
    {
        return liberafx::Result::NotReady;
    }
    return selected->Host->acknowledgeEvent(cursor);
}

static auto CopyLibraSelectedRibbon(const TSharedRef<FLibraGpuState, ESPMode::ThreadSafe>& state,
    liberafx::gpu::VerificationTopologyFrame::RibbonCopy& output) -> liberafx::Result
{
    check(IsInGameThread());
    const auto selected = std::atomic_load(&state->Selected);
    if (!selected || !selected->Host || !selected->Topology || selected->Host->terminal() ||
        !selected->Host->isCurrent() || !selected->Scope.isCurrent() ||
        !liberafx::gpu::captureGeneration(selected->Admission).isCurrent())
    {
        return liberafx::Result::NotReady;
    }
    return selected->Topology->copyRibbon(output); // CPU geometry only, not GPU completion.
}

void ULibraGpuEffectRuntime::TickSelectedVerification(float deltaTime, float emissionDelta, bool forceRoot,
    bool lifecyclePulse)
{
    check(IsInGameThread());
    if (!State || !FMath::IsFinite(deltaTime) || deltaTime < 0 ||
        !FMath::IsFinite(emissionDelta) || emissionDelta < 0)
    {
        LastError = TEXT("Private selected frame requires live state and finite nonnegative deltas.");
        return;
    }
    const auto state = State.ToSharedRef();
    const auto source = std::atomic_load(&state->Selected);
    const auto inputs = liberafx::gpu::captureGeneration(state->SelectionInputs);
    const auto admission = source ? liberafx::gpu::captureGeneration(source->Admission) :
        liberafx::gpu::GenerationTicket{};
    const auto physical = source ? liberafx::gpu::captureGeneration(source->Owner->Epoch) :
        liberafx::gpu::GenerationTicket{};
    if (!Owner.IsValid())
    {
        LastError = TEXT("Private selected input owner is unavailable.");
        return;
    }
    const auto dynamicRate = DynamicSpawnRate >= 0;
    const auto rate = dynamicRate ? DynamicSpawnRate : double(SpawnPerSecond);
    const auto burst = PendingBurst;
    const auto seed = EmitterSeed;
    const auto emitter = EmitterTransform;
    const auto position = bCanonicalSimulation ? FVector3f::ZeroVector : FVector3f(Owner->GetActorLocation());
    if (!source || !source->Host || !source->Host->isCurrent() || source->Host->terminal() ||
        (forceRoot && (deltaTime != 0 || emissionDelta != 0)) ||
        !source->Scope.isCurrent() || !inputs.isCurrent() || !admission.isCurrent() ||
        !physical.isCurrent() || source->Frame == MAX_uint32 ||
        !FMath::IsFinite(rate) || rate < 0 || !FMath::IsFinite(source->Elapsed + deltaTime) ||
        source->Elapsed + deltaTime > MAX_flt || position.ContainsNaN() ||
        !IsFiniteAffineDrawTransform(emitter))
    {
        LastError = TEXT("Private selected source or clock is unavailable.");
        return;
    }
    const auto amount = source->Remainder + rate * FMath::Min(deltaTime, emissionDelta);
    if (!FMath::IsFinite(amount)) { LastError = TEXT("Private spawn overflow."); return; }
    const auto bounded = dynamicRate ? amount : FMath::Min(amount, double(state->Capacity));
    const auto whole = FMath::FloorToDouble(bounded);
    auto count = uint32(FMath::Min(whole, double(state->Capacity)));
    count += FMath::Min(uint32(state->Capacity) - count, burst);
    if (forceRoot)
    {
        count = 0; // Discard pending burst ONLY when the terminal cohort commits.
    }
    auto next = std::make_shared<FLibraGpuSelectedFrame>(source->Owner);
    if (liberafx::gpu::VerificationHostFrame::prepare(source->Host, source->Elapsed + deltaTime,
            deltaTime, 1, false, next->Host, inputs.revision, forceRoot, lifecyclePulse) != liberafx::Result::Ok ||
        next->Host->clock().effectTime != source->Elapsed + deltaTime ||
        next->Host->clock().realTime != source->Elapsed + deltaTime ||
        next->Host->clock().effectDelta != deltaTime || next->Host->clock().timeScale != 1)
    {
        LastError = TEXT("Private root Host proposal/clock rejected; active cohort retained.");
        return;
    }
    next->Elapsed = source->Elapsed + deltaTime;
    next->Remainder = forceRoot ? source->Remainder : bounded - whole;
    next->Frame = source->Frame + 1;
    next->Cursor = (source->Cursor + count) % uint32(state->Capacity);
    auto frame = FLibraGpuFrame{};
    frame.SpawnStart = source->Cursor; frame.SpawnCount = count;
    frame.Frame = source->Frame; frame.Time = float(next->Elapsed);
    frame.Delta = deltaTime; frame.Seed = uint32(seed); frame.Position = position;
    frame.EmitterTransform = emitter;
    next->Inputs = frame;
    next->InputRate = rate;
    next->InputBurst = burst;
    next->bDynamicInputRate = dynamicRate;
    auto completed = false;
    auto error = FString{};
    ENQUEUE_RENDER_COMMAND(LibraGpuStageSelected)(
        [state, source, frame, &next, &completed, &error](FRHICommandListImmediate& commands)
        {
            completed = CompleteLibraGpuSelected(commands, state, source, frame, next, error);
        });
    FlushRenderingCommands(); // Only Complete's actual fence/readbacks prove GPU completion.
    const auto reject = RejectNextSelectedForVerification;
    RejectNextSelectedForVerification = false;
    if (!completed || reject || State.Get() != &state.Get() || !bIsPlaying || !inputs.isCurrent() ||
        !admission.isCurrent() || !physical.isCurrent() ||
        !source->Scope.isCurrent() || std::atomic_load(&state->Selected) != source || PendingBurst != burst ||
        EmitterSeed != seed || (DynamicSpawnRate >= 0) != dynamicRate || EmitterTransform != emitter ||
        (DynamicSpawnRate >= 0 ? DynamicSpawnRate : double(SpawnPerSecond)) != rate ||
        !Owner.IsValid() || (bCanonicalSimulation ? FVector3f::ZeroVector : FVector3f(Owner->GetActorLocation())) != position)
    {
        LastError = error.IsEmpty() ? TEXT("Private selected proposal aborted; committed frame retained.") : error;
        return;
    }
    const auto hostClock = next->Host->clock();
    if (!next->Topology || next->Topology->receipt() != next->Receipt ||
        next->Owner->VerificationHost != next->Host ||
        hostClock.effectTime != next->Elapsed || hostClock.realTime != next->Elapsed ||
        hostClock.effectDelta != deltaTime || hostClock.realDelta != deltaTime || hostClock.timeScale != 1 ||
        next->Host->validatePublication(source->Host, inputs.revision, source->Selector,
            next->Receipt, next->RequiredReceipt, next->Selector) != liberafx::Result::Ok)
    {
        LastError = TEXT("Private Host revision/ACK/receipt binding rejected.");
        return;
    }
    // GT-only scalar mirrors; no callbacks or engine calls until atomic publish.
    Elapsed = next->Elapsed; SpawnRemainder = next->Remainder;
    SpawnCursor = next->Cursor; FrameIndex = next->Frame; PendingBurst = next->PendingBurst;
    std::shared_ptr<const FLibraGpuSelectedFrame> published = next;
    std::atomic_store(&state->Selected, std::move(published)); // THE GT/RT commit point.
    source->Admission->close();
    source->Owner->RetirePhysical(); // Never closes the descendants' scope.
    const auto owner = next->Owner;
    ENQUEUE_RENDER_COMMAND(LibraGpuDropLegacyAnchor)([state, owner](FRHICommandListImmediate&)
    {
        state->ParticleResources = owner; // RT-only ownership, NOT the selected registry.
    });
    LastError.Reset();
}
#endif
