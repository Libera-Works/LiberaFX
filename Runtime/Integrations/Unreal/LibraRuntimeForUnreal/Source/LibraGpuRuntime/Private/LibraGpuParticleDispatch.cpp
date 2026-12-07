// FLibraGpuState::DispatchParticles: one simulation step of the shared interpreter, its Topology and Field passes.
#include "LibraGpuState.h"

auto FLibraGpuState::DispatchParticles(FRHICommandListImmediate& commandList, const FLibraGpuFrame& frame,
    const TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> resourceOwner,
    const FLibraGpuParticleResources* copySource) -> bool
{
    if (resourceOwner->ScopeEpoch != ScopeEpoch ||
        !liberafx::gpu::captureGeneration(ScopeEpoch).isCurrent())
    {
        return false; // Stop/reset revoked this scope, including queued dispatches.
    }
    if (resourceOwner->bWriteSealed || !liberafx::gpu::captureGeneration(resourceOwner->Epoch).isCurrent() ||
        (!copySource && resourceOwner->ExecutionTrace))
    {
        UE_LOG(LogTemp, Error, TEXT("Cannot mutate an evidence-bearing Libra GPU candidate through legacy dispatch."));
        return false;
    }
    if (!copySource)
    {
        // Direct legacy dispatches (including private verification) mutate
        // the scope too. Inactive writes must not revoke their own source.
        if (resourceOwner->PhysicalBudget)
        {
            if (resourceOwner->Particles)
            {
                return false; // Immutable private bootstrap, never reset in-place.
            }
        }
        else
        {
            ScopeEpoch->invalidate();
        }
    }
    resourceOwner->Epoch->invalidate();
    if (!liberafx::gpu::captureGeneration(ScopeEpoch).isCurrent() ||
        !liberafx::gpu::captureGeneration(resourceOwner->Epoch).isCurrent())
    {
        return false; // Epoch exhaustion is terminal, never reopen admission.
    }
    FRDGBuilder graph(commandList);
    FRDGBufferRef particles;
    FRDGBufferRef registers;
    FRDGBufferRef customData;
    auto executionTrace = FRDGBufferRef{};
    auto identityIds = FRDGBufferRef{};
    auto expectedBirths = FRDGBufferRef{};
    auto receipt = FRDGBufferRef{};
    auto frameSelector = FRDGBufferRef{};
    auto sourceParticles = FRDGBufferRef{};
    auto sourceIds = FRDGBufferRef{};
    auto sourceReceipt = FRDGBufferRef{};
    if (copySource)
    {
        check(&resourceOwner.Get() != copySource);
        check(!resourceOwner->Particles && !resourceOwner->CustomData && !resourceOwner->Registers);
        executionTrace = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, (uint32(Capacity) + 1) * 2),
            TEXT("LibraGpu.ExecutionTrace"));
        AddClearUAVPass(graph, graph.CreateUAV(executionTrace), 0);
        resourceOwner->ExecutionTrace = graph.ConvertToExternalBuffer(executionTrace);
#if WITH_DEV_AUTOMATION_TESTS
        resourceOwner->ExecutionPasses = TestTraceFirstOrdinal;
#endif
        const auto copy = [&](const TRefCountPtr<FRDGPooledBuffer>& source,
            const FRDGBufferDesc& description, const TCHAR* name, uint64 bytes)
        {
            auto target = graph.CreateBuffer(description, name);
            AddCopyBufferPass(graph, target, 0, graph.RegisterExternalBuffer(source), 0, bytes);
            return target;
        };
        const auto customCount = FMath::Max(1u, uint32(Capacity) * CustomFloatStride);
        const auto registerCount = FMath::Max(1u, uint32(Capacity) * MaximumRegisters);
        particles = copy(copySource->Particles, FRDGBufferDesc::CreateStructuredDesc(80, Capacity),
            TEXT("LibraGpu.InactiveParticles"), uint64(Capacity) * 80);
        customData = copy(copySource->CustomData, FRDGBufferDesc::CreateStructuredDesc(4, customCount),
            TEXT("LibraGpu.InactiveCustom"), uint64(customCount) * 4);
        registers = copy(copySource->Registers, FRDGBufferDesc::CreateStructuredDesc(16, registerCount),
            TEXT("LibraGpu.InactiveRegisters"), uint64(registerCount) * 16);
        resourceOwner->Particles = graph.ConvertToExternalBuffer(particles);
        resourceOwner->CustomData = graph.ConvertToExternalBuffer(customData);
        resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
        sourceParticles = graph.RegisterExternalBuffer(copySource->Particles);
        identityIds = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(8, Capacity), TEXT("LibraGpu.IdentityIds"));
        expectedBirths = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, Capacity), TEXT("LibraGpu.ExpectedBirths"));
        receipt = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 9), TEXT("LibraGpu.ParticleReceipt"));
        frameSelector = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 1), TEXT("LibraGpu.FrameSelector"));
        AddClearUAVPass(graph, graph.CreateUAV(receipt), 0);
        AddClearUAVPass(graph, graph.CreateUAV(frameSelector), 0);
        resourceOwner->IdentityIds = graph.ConvertToExternalBuffer(identityIds);
        resourceOwner->ExpectedBirths = graph.ConvertToExternalBuffer(expectedBirths);
        resourceOwner->ParticleReceipt = graph.ConvertToExternalBuffer(receipt);
        resourceOwner->FrameSelector = graph.ConvertToExternalBuffer(frameSelector);
        if (copySource->ParticleReceipt)
        {
            sourceIds = graph.RegisterExternalBuffer(copySource->IdentityIds);
            sourceReceipt = graph.RegisterExternalBuffer(copySource->ParticleReceipt);
        }
        else
        {
            const auto zeroId = uint64{};
            const auto zeroReceipt = std::array<uint32, 9>{};
            sourceIds = CreateStructuredBuffer(graph, TEXT("LibraGpu.EmptyIdentity"), 8, 1, &zeroId, 8);
            sourceReceipt = CreateStructuredBuffer(graph, TEXT("LibraGpu.EmptyReceipt"), 4, 9, zeroReceipt.data(), 36);
        }
    }
    else
    {
        if (!resourceOwner->CustomData)
        {
            customData = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(1u, uint32(Capacity) * CustomFloatStride)), TEXT("LibraGpu.CustomData"));
            AddClearUAVPass(graph, graph.CreateUAV(customData), 0);
            resourceOwner->CustomData = graph.ConvertToExternalBuffer(customData);
        }
        else
        {
            customData = graph.RegisterExternalBuffer(resourceOwner->CustomData);
        }
        if (!resourceOwner->Particles)
        {
#if WITH_DEV_AUTOMATION_TESTS
            if (TestInitialParticles.Num() == Capacity * 80)
            {
                particles = CreateStructuredBuffer(graph, TEXT("LibraGpu.TestParticles"), 80, Capacity,
                    TestInitialParticles.GetData(), TestInitialParticles.Num());
            }
            else
#endif
            {
                particles = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(80, Capacity), TEXT("LibraGpu.Particles"));
                AddClearUAVPass(graph, graph.CreateUAV(particles), 0);
            }
            registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, FMath::Max(1u, uint32(Capacity) * MaximumRegisters)), TEXT("LibraGpu.Registers"));
            resourceOwner->Particles = graph.ConvertToExternalBuffer(particles);
            resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
        }
        else
        {
            particles = graph.RegisterExternalBuffer(resourceOwner->Particles);
            registers = graph.RegisterExternalBuffer(resourceOwner->Registers);
        }
    }
    const auto recordReceipt = [&](uint32 phase)
    {
        auto parameters = graph.AllocParameters<FLibraGpuRecordedReceiptCS::FParameters>();
        parameters->LibraGpuReceiptSourceParticles = graph.CreateSRV(sourceParticles);
        parameters->LibraGpuReceiptCandidateParticles = graph.CreateSRV(particles);
        parameters->LibraGpuReceiptSourceIds = graph.CreateSRV(sourceIds);
        parameters->LibraGpuReceiptSourceReceipt = graph.CreateSRV(sourceReceipt);
        parameters->LibraGpuReceiptExecutionTrace = graph.CreateSRV(executionTrace);
        parameters->LibraGpuReceiptCandidateIds = graph.CreateUAV(identityIds);
        parameters->LibraGpuReceiptExpectedBirths = graph.CreateUAV(expectedBirths);
        parameters->LibraGpuReceiptReceipt = graph.CreateUAV(receipt);
        parameters->LibraGpuReceiptFrameSelector = graph.CreateUAV(frameSelector);
        parameters->LibraGpuReceiptCapacity = Capacity;
        parameters->LibraGpuReceiptSpawnStart = frame.SpawnStart == uint32(Capacity) ? 0u : frame.SpawnStart;
        parameters->LibraGpuReceiptSpawnCount = frame.SpawnCount;
        parameters->LibraGpuReceiptExpectedPasses = phase == 0 ? 1u : resourceOwner->ExecutionPasses;
        parameters->LibraGpuReceiptBootstrap = copySource->ParticleReceipt ? 0u : 1u;
        parameters->LibraGpuReceiptSourceSelector = resourceOwner->RecordedSourceSelector;
        parameters->LibraGpuReceiptPhase = phase;
        parameters->LibraGpuReceiptScope = FUintVector2(uint32(resourceOwner->RecordedScope), uint32(resourceOwner->RecordedScope >> 32));
        parameters->LibraGpuReceiptNonce = FUintVector2(uint32(resourceOwner->RecordedNonce), uint32(resourceOwner->RecordedNonce >> 32));
        parameters->LibraGpuReceiptSourceNonce = FUintVector2(uint32(copySource->RecordedNonce), uint32(copySource->RecordedNonce >> 32));
        TShaderMapRef<FLibraGpuRecordedReceiptCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.RealReceipt.%u", phase),
            shader, parameters, FIntVector(1, 1, 1));
    };
    if (copySource)
    {
        recordReceipt(0);
    }
    // Program packets are immutable scope inputs, not per-payload scratch.
    // Binding another payload must not append duplicate program resources.
    if (Programs.IsEmpty())
    {
        Programs.Reserve(Kernels.Num());
        for (const auto& kernel : Kernels)
        {
            auto program = CreateStructuredBuffer(graph, TEXT("LibraGpu.Program"), 16,
                kernel.Bytes.Num() / 16, kernel.Bytes.GetData(), kernel.Bytes.Num());
            Programs.Add(graph.ConvertToExternalBuffer(program));
        }
    }
    if (copySource || resourceOwner->bStrictRetirement)
    {
        resourceOwner->RecordedPrograms = Programs;
    }
    auto shader = TShaderRef<FLibraGpuInterpreterCS>(TShaderMapRef<FLibraGpuInterpreterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)));
    // Untraced frames bind a stand-in trace (LibraGpuTraceCount = 0 switches tracing off).
    auto traceBuffer = executionTrace;
    if (!traceBuffer)
    {
        traceBuffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 2), TEXT("LibraGpu.NoExecutionTrace"));
        AddClearUAVPass(graph, graph.CreateUAV(traceBuffer), 0u);
    }
    // W6-1: one upload of the World Field bindings for every kernel this frame (a zero word when none).
    static const uint32 noWorldFields = 0;
    const auto worldFieldWords = frame.WorldFields ? frame.WorldFields->Num() : 0;
    auto worldFields = CreateStructuredBuffer(graph, TEXT("LibraGpu.WorldFields"), 4, FMath::Max(worldFieldWords, 1),
        worldFieldWords ? frame.WorldFields->GetData() : &noWorldFields, worldFieldWords ? worldFieldWords * 4 : 4);
    // Fluid 3D: the one volume producer's Published buffer (validated per asset), else a cleared stand-in.
    auto volumeFields = FRDGBufferRef{};
    for (const auto& texture : Textures)
        if (texture.bGeneratedVolume && texture.GeneratedOwner && texture.GeneratedOwner->Volume &&
            texture.GeneratedOwner->Volume->HasPublished())
            volumeFields = graph.RegisterExternalBuffer(texture.GeneratedOwner->Volume->Published());
    if (!volumeFields)
    {
        volumeFields = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), 2), TEXT("LibraGpu.NoVolumeFields"));
        AddClearUAVPass(graph, graph.CreateUAV(volumeFields), 0u);
    }
    for (const auto& step : Flow)
    {
        if (step.Kind != TEXT("Spawn") && step.Kind != TEXT("Update")) continue;
        const auto& kernel = Kernels[step.Index];
        auto program = graph.RegisterExternalBuffer(Programs[step.Index]);
        auto dispatch = [&](uint32 start, uint32 count)
        {
            RDG_EVENT_SCOPE(graph, "LibraGpu.Simulate");
            auto parameters = graph.AllocParameters<FLibraGpuInterpreterCS::FParameters>();
            auto fieldMappings = TArray<FVector4f>{};
            fieldMappings.Init(FVector4f(0, 0, 0, 0), 256);
            parameters->LibraGpuParticles = graph.CreateUAV(particles);
            parameters->LibraGpuCustomData = graph.CreateUAV(customData);
            parameters->LibraGpuRegisters = graph.CreateUAV(registers);
            parameters->LibraGpuInstructions = graph.CreateUAV(program);
            parameters->LibraGpuTrace = graph.CreateUAV(traceBuffer);
            parameters->LibraGpuTracePass = executionTrace ? ++resourceOwner->ExecutionPasses : 0;
            parameters->LibraGpuTraceCount = executionTrace && executionTrace->Desc.BytesPerElement == 4 ? executionTrace->Desc.NumElements / 2 : 0;
            parameters->LibraGpuWorldFieldData = graph.CreateUAV(worldFields);
            parameters->LibraGpuWorldFieldWordCount = uint32(worldFieldWords);
            parameters->LibraGpuVolumeFields = graph.CreateUAV(volumeFields);
            for (auto textureIndex = 0; textureIndex < LibraGpuFlowMapTextureCount; ++textureIndex)
            {
                auto texture = textureIndex < Textures.Num() ? Textures[textureIndex].GetTexture() : nullptr;
                if (!texture)
                {
                    texture = GWhiteTexture ? GWhiteTexture->TextureRHI.GetReference() : nullptr;
                }
                BindFlowMapTexture(*parameters, textureIndex, texture);
                if (textureIndex < Textures.Num() && Textures[textureIndex].bGeneratedVolume &&
                    Textures[textureIndex].GeneratedOwner && Textures[textureIndex].GeneratedOwner->Volume)
                    LibraFluid3DFieldMapping(*Textures[textureIndex].GeneratedOwner->Volume, DrawTransform,
                        &fieldMappings[textureIndex * 4]);
                if (textureIndex < Textures.Num() && Textures[textureIndex].bGeneratedFields)
                {
                    const auto& producer = Textures[textureIndex].GeneratedOwner;
                    if (producer)
                    {
                        const auto inverse = producer->FluidLocalToWorld.Inverse() * DrawTransform;
                        const auto worldToConsumer = DrawTransform.Inverse();
                        const auto width = producer->FluidSettings.domainWidth * producer->FluidSizeScale;
                        const auto height = producer->FluidSettings.domainHeight * producer->FluidSizeScale;
                        auto& u = fieldMappings[textureIndex * 4];
                        auto& v = fieldMappings[textureIndex * 4 + 1];
                        u = FVector4f(inverse.M[0][0], inverse.M[0][1], inverse.M[0][2], inverse.M[0][3]) / width; u.W += .5f;
                        v = FVector4f(inverse.M[1][0], inverse.M[1][1], inverse.M[1][2], inverse.M[1][3]) / height; v.W += .5f;
                        for (auto axis = 0; axis < 2; ++axis)
                        {
                            const auto basis = FVector4f(producer->FluidLocalToWorld.M[0][axis], producer->FluidLocalToWorld.M[1][axis], producer->FluidLocalToWorld.M[2][axis], 0) * producer->FluidSizeScale;
                            // W carries the grid resolution so Field2D Nearest sampling can snap to cell centres.
                            fieldMappings[textureIndex * 4 + 2 + axis] = FVector4f(
                                worldToConsumer.M[0][0] * basis.X + worldToConsumer.M[0][1] * basis.Y + worldToConsumer.M[0][2] * basis.Z,
                                worldToConsumer.M[1][0] * basis.X + worldToConsumer.M[1][1] * basis.Y + worldToConsumer.M[1][2] * basis.Z,
                                worldToConsumer.M[2][0] * basis.X + worldToConsumer.M[2][1] * basis.Y + worldToConsumer.M[2][2] * basis.Z,
                                float(axis == 0 ? producer->FluidSettings.width : producer->FluidSettings.height));
                        }
                    }
                }
            }
            parameters->LibraGpuFlowMapSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
            parameters->LibraGpuCapacity = Capacity;
            parameters->LibraGpuSpawnStart = start;
            parameters->LibraGpuSpawnCount = count;
            parameters->LibraGpuDeltaTime = frame.Delta;
            parameters->LibraGpuTime = frame.Time;
            parameters->LibraGpuEmitterSeed = frame.Seed;
            parameters->LibraGpuFrameIndex = frame.Frame;
            parameters->LibraGpuEmitterPosition = FVector4f(frame.Position, 0.0f);
            for (auto row = 0; row < 4; ++row)
                parameters->LibraGpuEmitterRows[row] = FVector4f(frame.EmitterTransform.M[row][0], frame.EmitterTransform.M[row][1],
                    frame.EmitterTransform.M[row][2], frame.EmitterTransform.M[row][3]);
            // Counts, stage and the default-age flag are read from the packet header by the shader.
            parameters->LibraGpuFieldMappings = graph.CreateUAV(CreateStructuredBuffer(graph, TEXT("LibraGpu.FieldMappings"),
                sizeof(FVector4f), fieldMappings.Num(), fieldMappings.GetData(), fieldMappings.Num() * sizeof(FVector4f)));
            FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.Interpret.%s", *ProfileName, *kernel.Id),
                shader, parameters, FIntVector(FMath::DivideAndRoundUp(Capacity, 64), 1, 1));
        };
        if (step.Kind == TEXT("Spawn"))
        {
            auto first = FMath::Min(frame.SpawnCount, uint32(Capacity) - frame.SpawnStart);
            if (first) dispatch(frame.SpawnStart, first);
            if (frame.SpawnCount > first) dispatch(0, frame.SpawnCount - first);
        }
        else dispatch(0, 0);
    }
    if (copySource)
    {
        recordReceipt(1);
        recordReceipt(2);
        graph.SetBufferAccessFinal(identityIds, ERHIAccess::SRVMask);
        graph.SetBufferAccessFinal(expectedBirths, ERHIAccess::SRVMask);
        graph.SetBufferAccessFinal(receipt, ERHIAccess::SRVMask);
        graph.SetBufferAccessFinal(frameSelector, ERHIAccess::SRVMask);
        graph.SetBufferAccessFinal(executionTrace, ERHIAccess::SRVMask);
    }
    if (!copySource)
    {
        for (auto& topology : Topologies)
            AddLibraGpuTopologyBuildPasses(graph, topology, particles, Capacity, frame.Time, *ProfileName);
        if (FieldReadback) FieldReadback->AddPasses(commandList, graph, particles, Capacity, *ProfileName);
    }
    if (resourceOwner->PhysicalBudget)
    {
        const auto completion=RHICreateGPUFence(TEXT("LibraGpu.ProducerAndSourceRead"));
        if (!resourceOwner->RegisterConsumer(completion) ||
            (copySource && !copySource->RegisterConsumer(completion)))
        {
            UE_LOG(LogTemp,Error,TEXT("Private GPU producer fence unavailable; recording rejected."));
            return false;
        }
        auto parameters=graph.AllocParameters<FLibraGpuRecordedFenceParameters>();
        parameters->Particles=particles;
        parameters->CustomData=customData;
        parameters->Registers=registers;
        graph.AddPass(RDG_EVENT_NAME("LibraGpu.ProducerCompletion"),parameters,
            ERDGPassFlags::Compute|ERDGPassFlags::NeverCull,
            [completion](FRHICommandList& commands)
            {
                // Executed after the tracked writes AND source-copy/mesh
                // reads, not merely after CPU graph construction.
                commands.WriteGPUFence(completion);
            });
    }
    graph.Execute();
    return true; // Command recording only, NOT GPU completion.
}
