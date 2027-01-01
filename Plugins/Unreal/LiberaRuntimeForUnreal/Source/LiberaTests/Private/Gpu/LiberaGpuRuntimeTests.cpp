#include "LiberaGpuState.h"
#include "LiberaGpuVerification.h"
#include "LiberaGpuWork.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "RHIGPUReadback.h"
#include "TextureResource.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
uint32 ComponentPacketWord(const TArray<uint8>& bytes, int32 offset)
{
    return uint32(bytes[offset]) | uint32(bytes[offset + 1]) << 8 |
        uint32(bytes[offset + 2]) << 16 | uint32(bytes[offset + 3]) << 24;
}

void TestWord(TArray<uint8>& bytes, int32 offset, uint32 value)
{
    for (auto i = 0; i < 4; ++i) bytes[offset + i] = uint8(value >> (i * 8));
}

// #225 LGPK: a 64-byte header, 32-byte instructions (op | type << 16, destination word, a, b, c, d, aux, integer),
// then the constant pool. An operand is a word offset with its type in bits 24-27 and bit 31 for a pool constant.
constexpr uint32 TestFloat3 = 5u << 24;
constexpr uint32 TestConstant = 0x80000000u;

void TestInstruction(TArray<uint8>& bytes, int32 index, uint32 op, uint32 type, uint32 destination, uint32 a, uint32 d,
    uint32 aux, uint32 integer)
{
    const auto base = 64 + index * 32;
    TestWord(bytes, base, op | type << 16);
    TestWord(bytes, base + 4, destination);
    TestWord(bytes, base + 8, a);
    TestWord(bytes, base + 12, MAX_uint32);
    TestWord(bytes, base + 16, MAX_uint32);
    TestWord(bytes, base + 20, d);
    TestWord(bytes, base + 24, aux);
    TestWord(bytes, base + 28, integer);
}

void TestHeader(TArray<uint8>& bytes, uint32 count, uint32 registerWords, uint32 stage, uint32 constants)
{
    FMemory::Memcpy(bytes.GetData(), "LGPK", 4);
    TestWord(bytes, 4, 1);
    TestWord(bytes, 8, 32);
    TestWord(bytes, 12, count);
    TestWord(bytes, 16, registerWords);
    TestWord(bytes, 20, stage);
    TestWord(bytes, 24, liberafx::gpu::kLbGpuBuiltInPacketHash);
    TestWord(bytes, 28, constants);
    TestWord(bytes, 48, stage);
    TestWord(bytes, 52, liberafx::gpu::kLbGpuFullParticleLayout); // and no custom data
}

// Update: Position += (movement, 0, 0) (read, add a pool constant, store); Spawn: no instructions.
// A kernel as this file makes it; RunsKernels gives it to the state as Core's.
struct FTestKernel
{
    FString Id;
    bool bUpdate = false;
    TArray<uint8> Bytes;
};

void RunsKernels(FLiberaGpuState& state, TConstArrayView<FTestKernel> kernels)
{
    const auto program = std::make_shared<liberafx::gpu_payload::Program>();
    for (auto index = 0; index < kernels.Num(); ++index)
        program->kernels[index].packet.assign(kernels[index].Bytes.GetData(), kernels[index].Bytes.GetData() + kernels[index].Bytes.Num());
    state.Program = program;
}

FTestKernel TestPacket(bool update, float movement)
{
    FTestKernel packet;
    packet.bUpdate = update;
    packet.Bytes.SetNumZeroed(update ? 64 + 3 * 32 + 16 : 64);
    TestHeader(packet.Bytes, update ? 3 : 0, update ? 8 : 1, update ? 1 : 0, update ? 3 : 0);
    if (!update) return packet;
    TestInstruction(packet.Bytes, 0, 1, 5, 0, MAX_uint32, MAX_uint32, 0, 0);
    TestInstruction(packet.Bytes, 1, 3, 5, 4, 0u | TestFloat3, MAX_uint32, 0, 0);
    TestWord(packet.Bytes, 64 + 32 + 12, TestConstant | TestFloat3); // b = the pool constant
    TestInstruction(packet.Bytes, 2, 18, 5, MAX_uint32, 4u | TestFloat3, MAX_uint32, 0, 0);
    uint32 bits;
    FMemory::Memcpy(&bits, &movement, sizeof(bits));
    TestWord(packet.Bytes, 64 + 3 * 32, bits);
    return packet;
}

// A particle's values in the groups these tests compare. Read and Write are the only places that know a GPU buffer's bytes.
struct FTestParticle
{
    FVector4f PositionAge = FVector4f(0, 0, 0, 0);
    FVector4f VelocityLifetime = FVector4f(0, 0, 0, 0);
    FVector4f Color = FVector4f(0, 0, 0, 0);
    FVector4f SizeRotation = FVector4f(0, 0, 0, 0);
    FUintVector4 SeedAlive = FUintVector4(0, 0, 0, 0);

    static constexpr auto GpuBytes = liberafx::gpu::kLbGpuFullParticleBytes;
    static FTestParticle Read(const void* buffer, int32 index = 0, uint32 layout = liberafx::gpu::kLbGpuFullParticleLayout)
    {
        const auto p = liberafx::gpu::readGpuParticle(buffer, index, layout);
        FTestParticle result;
        result.PositionAge = FVector4f(p.position[0], p.position[1], p.position[2], p.age);
        result.VelocityLifetime = FVector4f(p.velocity[0], p.velocity[1], p.velocity[2], p.lifetime);
        result.Color = FVector4f(p.color[0], p.color[1], p.color[2], p.color[3]);
        result.SizeRotation = FVector4f(p.size[0], p.size[1], p.rotation, 0);
        result.SeedAlive = FUintVector4(p.seed, p.alive ? 1 : 0, 0, 0);
        return result;
    }
    void Write(void* buffer, int32 index = 0, uint32 layout = liberafx::gpu::kLbGpuFullParticleLayout) const
    {
        auto p = liberafx::gpu::LbGpuParticleValues{};
        for (auto lane = 0; lane < 3; ++lane)
        {
            p.position[lane] = PositionAge[lane];
            p.velocity[lane] = VelocityLifetime[lane];
        }
        for (auto lane = 0; lane < 4; ++lane) p.color[lane] = Color[lane];
        p.size[0] = SizeRotation.X;
        p.size[1] = SizeRotation.Y;
        p.rotation = SizeRotation.Z;
        p.age = PositionAge.W;
        p.lifetime = VelocityLifetime.W;
        p.seed = SeedAlive.X;
        p.alive = SeedAlive.Y != 0;
        liberafx::gpu::writeGpuParticle(buffer, index, p, layout);
    }
};

TSharedRef<FLiberaGpuState, ESPMode::ThreadSafe> TestState(float movement)
{
    auto state = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    state->Capacity = 1;
    state->MaximumRegisters = 8;
    RunsKernels(*state, {TestPacket(false, 0), TestPacket(true, movement)});
    FLiberaGpuFlowStep spawn;
    spawn.Kind = TEXT("Spawn");
    spawn.Index = 0;
    FLiberaGpuFlowStep update;
    update.Kind = TEXT("Update");
    update.Index = 1;
    state->Flow = {spawn, update};
    return state;
}

// A step as Core would write it, for a program of no effect.
struct FTestStep
{
    explicit FTestStep(const FLiberaGpuState& state, uint32 births = 0, float delta = 0)
    {
        auto values = liberafx::gpu_work::ParticleStepInput{};
        values.capacity = uint32(state.Capacity);
        values.spawnCount = births;
        values.clearEvents = 1;
        values.deltaTime = delta;
        for (auto lane = 0; lane < 4; ++lane) values.emitterRows[lane][lane] = 1;
        values.fieldMappings = Mappings;
        FMemory::Memcpy(&Step.values, &values, sizeof values);
        Frame.mappings = Mappings;
    }
    FLiberaGpuStep Get() const { return {&Frame, &Step}; }

private:
    LiberaGpuFrame Frame{};
    LiberaGpuFrameStep Step{};
    float Mappings[liberafx::gpu::kLbGpuFieldMappingRowCount * 4]{};
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuScopeLifetimeTest,
    "Libera.GPU.Scope.Lifetime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuScopeLifetimeTest::RunTest(const FString& parameters)
{
    // Who may read the particles, on the CPU side only: no RHI buffers and no shaders.
    auto state = TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>(
        MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>());
    const auto scope = state->ScopeEpoch;
    auto root = TSharedPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(state->ParticleResources);
    auto rootLease = FLiberaGpuParticleConsumerLease::Acquire(root.ToSharedRef());
    if (!TestTrue(TEXT("A live scope admits an initial lease"), rootLease.IsSet())) return false;
    // #388: every drawn system takes one in a frame, so it lies in the caller's variable and not on the heap.
    const auto offset = reinterpret_cast<const uint8*>(&rootLease.GetValue()) - reinterpret_cast<const uint8*>(&rootLease);
    TestTrue(TEXT("A lease is no object on the heap"), offset >= 0 && offset < int64(sizeof(rootLease)));
    const auto rootWeak = TWeakPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(root);
    root->RetirePhysical();
    TestFalse(TEXT("Retiring a physical owner revokes its own lease"), rootLease->IsCurrent());
    TestFalse(TEXT("Retired buffers refuse a new lease"), FLiberaGpuParticleConsumerLease::Acquire(root.ToSharedRef()).IsSet());
    TestTrue(TEXT("Retiring buffers does not close the scope"), liberafx::gpu::generationOpen(scope));
    rootLease.Reset();
    root.Reset();
    state.Reset();
    TestFalse(TEXT("Nothing keeps retired buffers"), rootWeak.IsValid());
    scope->invalidate();
    const auto fresh = MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(scope);
    const auto freshLease = FLiberaGpuParticleConsumerLease::Acquire(fresh);
    TestTrue(TEXT("Nonterminal scope mutation admits a fresh lease"),
        freshLease && freshLease->IsCurrent());
    scope->invalidate(); // GT is ahead of the RT's normal mutable frame.
    TestTrue(TEXT("GT admission revocation does not drop an already-recorded normal RT draw"),
        freshLease && !freshLease->IsCurrent() && freshLease->CanSubmit());
    scope->close();
    TestTrue(TEXT("Terminal scope close suppresses even an already-recorded normal draw"),
        freshLease && !freshLease->CanSubmit());
    TestTrue(TEXT("Scope close revokes leases but does not close a physical epoch"),
        freshLease && !freshLease->IsCurrent() && liberafx::gpu::captureGeneration(fresh->Epoch).isCurrent());
    TestFalse(TEXT("Closed scope refuses new draw/readback acquisition"),
        FLiberaGpuParticleConsumerLease::Acquire(fresh).IsSet());
    scope->invalidate();
    TestEqual(TEXT("Closed scope cannot be reopened by normal mutation"), scope->value(), std::uint64_t{0});

    // Actual GT Stop must close the stable scope handle, not whichever physical
    // owner the render thread might have selected after initialization.
    auto runtime = TStrongObjectPtr<ULiberaGpuEffectRuntime>(NewObject<ULiberaGpuEffectRuntime>());
    FLiberaGpuVerification::State(*runtime) = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    FLiberaGpuVerification::State(*runtime)->Capacity = 8;
    const auto expectScopeRevoked = [&](const TCHAR* label, auto mutate)
    {
        const auto ticket = liberafx::gpu::captureGeneration(FLiberaGpuVerification::State(*runtime)->ScopeEpoch);
        mutate();
        TestFalse(label, ticket.isCurrent());
    };
    expectScopeRevoked(TEXT("Pause revokes pending scope work"), [&]() { runtime->Pause(); });
    expectScopeRevoked(TEXT("A failed reset still aborts pending scope work"), [&]()
    {
        TestFalse(TEXT("Reset without a live owner is rejected"), runtime->ResetEffect());
    });
    TestTrue(TEXT("Rejected reset preserves the old scope for the playback that follows"),
        liberafx::gpu::captureGeneration(FLiberaGpuVerification::State(*runtime)->ScopeEpoch).isCurrent());
    const auto stoppedPhysical = FLiberaGpuVerification::State(*runtime)->ParticleResources;
    const auto stoppedLease = FLiberaGpuParticleConsumerLease::Acquire(stoppedPhysical);
    runtime->Stop();
    TestFalse(TEXT("Stop detaches the runtime state on GT"), runtime->HasRuntimeState());
    TestTrue(TEXT("Stop revokes the leases of the scope"), stoppedLease && !stoppedLease->IsCurrent() && !stoppedLease->CanSubmit());
    TestTrue(TEXT("Stop does not retire or rewrite a retained physical payload"),
        liberafx::gpu::captureGeneration(stoppedPhysical->Epoch).isCurrent());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuInterpreterShaderCompileTest,
    "Libera.GPU.Compute.InterpreterShaderCompilation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuInterpreterShaderCompileTest::RunTest(const FString& parameters)
{
    const auto shader = GetGlobalShaderMap(GMaxRHIFeatureLevel)->GetShader(LiberaGpuModule().Kernels[0].Type);
    TestTrue(TEXT("GPU interpreter shader is compiled for the current feature level"), shader.IsValid());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuInterpreterReadbackTest,
    "Libera.GPU.Compute.SpawnUpdateReadback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuInterpreterReadbackTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for this test."));
        return false;
    }
    auto first = TestState(1);
    auto edited = TestState(3);
    FTestParticle result[4]{};
    bool revoked[2]{}, open[2]{};
    ENQUEUE_RENDER_COMMAND(LiberaGpuReadbackTest)([first, edited, &result, &revoked, &open](FRHICommandListImmediate& commandList)
    {
        auto read = [&commandList](const TSharedRef<FLiberaGpuState, ESPMode::ThreadSafe>& state, FTestParticle& output)
        {
            FRHIGPUBufferReadback readback(TEXT("LiberaGpu.TestReadback"));
            FRDGBuilder graph(commandList);
            const auto resourceOwner = state->ParticleResources;
            AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer()), FTestParticle::GpuBytes);
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback))
            {
                return;
            }
            if (const auto* data = readback.Lock(FTestParticle::GpuBytes))
            {
                output = FTestParticle::Read(data);
                readback.Unlock();
            }
        };
        // Rate, bursts and the matrices of the emitter come with the step, so the step is what revokes: what was taken before it is no longer
        // current, but a draw that is already recorded may go on.
        const auto step = [&](int32 index, uint32 births, float delta)
        {
            const auto lease = FLiberaGpuParticleConsumerLease::Acquire(first->ParticleResources);
            first->Dispatch(commandList, FTestStep(*first, births, delta).Get());
            revoked[index] = lease && !lease->IsCurrent();
            open[index] = lease && lease->CanSubmit();
        };
        step(0, 1, 0.5f);
        read(first, result[0]);
        edited->Dispatch(commandList, FTestStep(*edited, 1, 0.5f).Get());
        read(edited, result[1]);
        step(1, 0, 0.5f); // with the birth again it would be new: a step of 0, and no age
        read(first, result[2]);
        first->Dispatch(commandList, FTestStep(*first, 0, 2).Get()); // the Lifetime
        read(first, result[3]);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("A step with births revokes what was taken before it"), revoked[0] && open[0]);
    TestTrue(TEXT("So does a step without births"), revoked[1] && open[1]);
    TestTrue(TEXT("Spawn and update produced a live particle"), result[0].SeedAlive.Y == 1);
    TestTrue(TEXT("GPU position changed"), FMath::IsNearlyEqual(result[0].PositionAge.X, 1.0f));
    TestEqual(TEXT("The first Update of a new particle has a step of 0 (#562)"), result[0].PositionAge.W, 0.0f);
    TestTrue(TEXT("GPU age advanced"), result[2].SeedAlive.Y == 1 && FMath::IsNearlyEqual(result[2].PositionAge.W, 0.5f));
    TestTrue(TEXT("GPU color initialized"), FMath::IsNearlyEqual(result[0].Color.X, 1.0f));
    TestTrue(TEXT("Different IR produced different GPU position"), FMath::IsNearlyEqual(result[1].PositionAge.X, 3.0f));
    TestTrue(TEXT("Lifetime killed the particle"), result[3].SeedAlive.Y == 0);
    return true;
}

namespace
{
FString LiberaGpuFixturePath(const FString& name)
{
    auto plugin = IPluginManager::Get().FindPlugin(TEXT("LiberaRuntimeForUnreal"));
    return plugin ? FPaths::Combine(plugin->GetBaseDir(),
        TEXT("Source/LiberaTests/Private/Gpu/Fixtures"), name) : FString();
}

TSharedPtr<FJsonObject> LiberaGpuReadReference(const FString& name)
{
    FString text;
    TSharedPtr<FJsonObject> result;
    if (FFileHelper::LoadFileToString(text, *LiberaGpuFixturePath(name)))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), result);
    return result;
}

// The compiled kernels of a canonical reference fixture (math, noise, noiseguards): each kernel is evaluated on its own,
// so the fixture (<name>.kernels.json) is a list of packets, not a program delivery.
bool LiberaGpuReadKernels(const FString& name, TArray<FTestKernel>& kernels, FString& error)
{
    const auto root = LiberaGpuReadReference(name + TEXT(".kernels.json"));
    const TArray<TSharedPtr<FJsonValue>>* values = nullptr;
    if (!root || !root->TryGetArrayField(TEXT("kernels"), values))
    {
        error = TEXT("Missing generated canonical UE GPU kernel fixture.");
        return false;
    }
    for (const auto& value : *values)
    {
        const auto item = value->AsObject();
        auto& kernel = kernels.AddDefaulted_GetRef();
        if (!item || !item->TryGetStringField(TEXT("id"), kernel.Id) ||
            !FBase64::Decode(item->GetStringField(TEXT("base64")), kernel.Bytes) || kernel.Bytes.Num() < 64)
        {
            error = TEXT("Invalid canonical UE GPU kernel fixture.");
            return false;
        }
        kernel.bUpdate = item->GetStringField(TEXT("stage")) == TEXT("Update");
    }
    return true;
}

FVector4f LiberaGpuReferenceVector(const TSharedPtr<FJsonObject>& object, const FString& field,
    FVector4f fallback = FVector4f(0, 0, 0, 0))
{
    const TArray<TSharedPtr<FJsonValue>>* values = nullptr;
    if (!object->TryGetArrayField(field, values)) return fallback;
    auto result = fallback;
    for (auto i = 0; i < FMath::Min(values->Num(), 4); ++i) result[i] = float((*values)[i]->AsNumber());
    return result;
}

FTestParticle LiberaGpuReferenceInput(const TSharedPtr<FJsonObject>& reference)
{
    FTestParticle result;
    result.PositionAge = LiberaGpuReferenceVector(reference, TEXT("inputPosition"));
    result.VelocityLifetime = LiberaGpuReferenceVector(reference, TEXT("inputVelocity"));
    result.VelocityLifetime.W = 1000;
    result.Color = LiberaGpuReferenceVector(reference, TEXT("inputColor"), FVector4f(1, 1, 1, 1));
    result.SizeRotation = FVector4f(1, 1, 0, 0);
    double seed = 0;
    reference->TryGetNumberField(TEXT("seed"), seed);
    result.SeedAlive = FUintVector4(uint32(seed), 1, 0, 0);
    return result;
}

// Runs one kernel over the inputs.
bool LiberaGpuEvaluateReferences(const TArray<FTestKernel>& kernels, const FString& kernelId,
    const TArray<FTestParticle>& inputs, TArray<FTestParticle>& outputs)
{
    auto kernel = kernels.FindByPredicate([&kernelId](const FTestKernel& packet) { return packet.Id == kernelId; });
    if (!kernel || inputs.IsEmpty()) return false;
    auto state = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    state->Capacity = inputs.Num();
    RunsKernels(*state, MakeArrayView(kernel, 1));
    state->MaximumRegisters = ComponentPacketWord(kernel->Bytes, 16);
    state->ParticleLayout = ComponentPacketWord(kernel->Bytes, 52) & 0xffffu;
    FLiberaGpuFlowStep step;
    step.Kind = kernel->bUpdate ? TEXT("Update") : TEXT("Spawn");
    step.Index = 0;
    state->Flow.Add(step);
    TArray<uint8> particles;
    particles.SetNumZeroed(inputs.Num() * state->ParticleBytes());
    for (auto index = 0; index < inputs.Num(); ++index) inputs[index].Write(particles.GetData(), index, state->ParticleLayout);
    outputs.SetNum(inputs.Num());
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuReferenceReadback)([state, &particles, &outputs, &copied](FRHICommandListImmediate& commandList)
    {
        {
            // The dispatch takes the buffers that are there: these inputs in place of new, empty particles.
            FRDGBuilder graph(commandList);
            state->ParticleResources->Particles = graph.ConvertToExternalBuffer(CreateStructuredBuffer(graph, TEXT("LiberaGpu.TestParticles"),
                liberafx::gpu::kLbGpuParticleRowBytes, state->Capacity * liberafx::gpu::gpuParticleRows(state->ParticleLayout),
                particles.GetData(), particles.Num()));
            const auto registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4,
                FMath::Max(1u, uint32(state->Capacity) * state->MaximumRegisters)), TEXT("LiberaGpu.Registers"));
            AddClearUAVPass(graph, graph.CreateUAV(registers), 0);
            state->ParticleResources->Registers = graph.ConvertToExternalBuffer(registers);
            graph.Execute();
        }
        state->Dispatch(commandList, FTestStep(*state).Get());
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.CanonicalReference"));
        FRDGBuilder graph(commandList);
        auto bytes = outputs.Num() * state->ParticleBytes();
        const auto resourceOwner = state->ParticleResources;
        AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer()), bytes);
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback))
        {
            return;
        }
        auto data = readback.Lock(bytes);
        if (data)
        {
            for (auto index = 0; index < outputs.Num(); ++index) outputs[index] = FTestParticle::Read(data, index, state->ParticleLayout);
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    return copied;
}

bool LiberaGpuReferenceClose(FAutomationTestBase& test, const FString& label, const FVector4f& actual,
    const FVector4f& expected, int32 components, float absolute, float relative = 0)
{
    auto passed = true;
    for (auto i = 0; i < components; ++i)
        passed &= test.TestTrue(FString::Printf(TEXT("%s lane%d actual=%.9g expected=%.9g"), *label, i, actual[i], expected[i]),
            FMath::IsFinite(actual[i]) && FMath::Abs(actual[i] - expected[i]) <= absolute + relative * FMath::Abs(expected[i]));
    return passed;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuExtendedMathTest,
    "Libera.GPU.Compute.ExtendedMathCanonicalReferences",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuExtendedMathTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) { AddError(TEXT("Real SM5 GPU required.")); return false; }
    FString error;
    auto asset = TArray<FTestKernel>{};
    const auto read = LiberaGpuReadKernels(TEXT("math"), asset, error);
    auto reference = LiberaGpuReadReference(TEXT("math.reference.json"));
    if (!read || !reference) { AddError(FString::Printf(TEXT("Canonical math fixture unavailable: %s"), *error)); return false; }
    TMap<FString, TArray<TSharedPtr<FJsonObject>>> groups;
    for (const auto& value : reference->GetArrayField(TEXT("cases")))
    {
        auto item = value->AsObject();
        groups.FindOrAdd(item->GetStringField(TEXT("kernelId"))).Add(item);
    }
    auto compared = 0;
    for (const auto& group : groups)
    {
        TArray<FTestParticle> inputs, outputs;
        for (const auto& item : group.Value) inputs.Add(LiberaGpuReferenceInput(item));
        if (!LiberaGpuEvaluateReferences(asset, group.Key, inputs, outputs))
        {
            AddError(FString::Printf(TEXT("GPU reference dispatch failed: %s"), *group.Key));
            return false;
        }
        for (auto i = 0; i < outputs.Num(); ++i)
        {
            auto target = group.Value[i]->GetStringField(TEXT("outputAttribute"));
            FVector4f actual(0, 0, 0, 0);
            auto components = 4;
            if (target == TEXT("Color")) actual = outputs[i].Color;
            else if (target == TEXT("Position")) { actual = outputs[i].PositionAge; components = 3; }
            else if (target == TEXT("Rotation")) { actual.X = outputs[i].SizeRotation.Z; components = 1; }
            else { AddError(TEXT("Unknown canonical math output attribute.")); return false; }
            LiberaGpuReferenceClose(*this, group.Key, actual, LiberaGpuReferenceVector(group.Value[i], TEXT("expected")),
                components, float(group.Value[i]->GetNumberField(TEXT("absoluteTolerance"))), float(group.Value[i]->GetNumberField(TEXT("relativeTolerance"))));
            TestEqual(TEXT("Math output remains alive"), outputs[i].SeedAlive.Y, 1u);
            ++compared;
        }
    }
    AddInfo(FString::Printf(TEXT("Canonical GPU math proof: %d cases across %d kernels"), compared, groups.Num()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuNoiseReferenceTest,
    "Libera.GPU.Compute.NoiseCanonicalReferencesAndCurlDivergence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuNoiseReferenceTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) { AddError(TEXT("Real SM5 GPU required.")); return false; }
    FString error;
    auto asset = TArray<FTestKernel>{};
    const auto read = LiberaGpuReadKernels(TEXT("noise"), asset, error);
    auto reference = LiberaGpuReadReference(TEXT("noise.reference.json"));
    if (!read || !reference) { AddError(FString::Printf(TEXT("Canonical noise fixture unavailable: %s"), *error)); return false; }
    const auto& cases = reference->GetArrayField(TEXT("cases"));
    TArray<FTestParticle> inputs, outputs;
    for (const auto& value : cases) inputs.Add(LiberaGpuReferenceInput(value->AsObject()));
    if (!LiberaGpuEvaluateReferences(asset, TEXT("noise"), inputs, outputs)) { AddError(TEXT("GPU noise dispatch failed.")); return false; }
    auto tolerance = float(reference->GetNumberField(TEXT("floatTolerance")));
    TMap<FString, FVector3f> curl;
    for (auto i = 0; i < cases.Num(); ++i)
    {
        auto item = cases[i]->AsObject();
        auto label = item->GetStringField(TEXT("label"));
        LiberaGpuReferenceClose(*this, label + TEXT(".curl"), outputs[i].PositionAge,
            LiberaGpuReferenceVector(item, TEXT("expectedPosition")), 3, tolerance);
        LiberaGpuReferenceClose(*this, label + TEXT(".velocity"), outputs[i].VelocityLifetime,
            LiberaGpuReferenceVector(item, TEXT("expectedVelocity")), 3, tolerance);
        LiberaGpuReferenceClose(*this, label + TEXT(".color"), outputs[i].Color,
            LiberaGpuReferenceVector(item, TEXT("expectedColor")), 4, tolerance);
        LiberaGpuReferenceClose(*this, label + TEXT(".size"), outputs[i].SizeRotation,
            LiberaGpuReferenceVector(item, TEXT("expectedSize")), 2, tolerance);
        TestEqual(TEXT("Noise retains live finite particle"), outputs[i].SeedAlive.Y, 1u);
        curl.Add(label, FVector3f(outputs[i].PositionAge.X, outputs[i].PositionAge.Y, outputs[i].PositionAge.Z));
    }
    auto h = float(reference->GetNumberField(TEXT("finiteDifferenceEpsilon")));
    auto divergence = ((curl[TEXT("divergence_plus_x")].X - curl[TEXT("divergence_minus_x")].X) +
        (curl[TEXT("divergence_plus_y")].Y - curl[TEXT("divergence_minus_y")].Y) +
        (curl[TEXT("divergence_plus_z")].Z - curl[TEXT("divergence_minus_z")].Z)) / (2 * h);
    TestTrue(TEXT("Analytic GPU curl field has near-zero central divergence"),
        FMath::IsFinite(divergence) && FMath::Abs(divergence) <= reference->GetNumberField(TEXT("divergenceTolerance")));
    TestTrue(TEXT("Noise seed variation is observable"), !curl[TEXT("positive")].Equals(curl[TEXT("seed_one")], tolerance));

    auto guards = TArray<FTestKernel>{};
    if (!LiberaGpuReadKernels(TEXT("noiseguards"), guards, error)) { AddError(error); return false; }
    TArray<FTestParticle> guardInput = {LiberaGpuReferenceInput(cases[0]->AsObject())};
    TArray<FTestParticle> guardOutput;
    if (!LiberaGpuEvaluateReferences(guards, TEXT("noiseGuards"), guardInput, guardOutput)) return false;
    LiberaGpuReferenceClose(*this, TEXT("Computed invalid noise parameters return zero position"), guardOutput[0].PositionAge,
        FVector4f(0, 0, 0, 0), 3, tolerance);
    LiberaGpuReferenceClose(*this, TEXT("Computed invalid noise parameters return zero velocity"), guardOutput[0].VelocityLifetime,
        FVector4f(0, 0, 0, 0), 3, tolerance);
    TestEqual(TEXT("Guarded noise result stays alive"), guardOutput[0].SeedAlive.Y, 1u);
    AddInfo(FString::Printf(TEXT("Canonical GPU noise proof: %d cases, curl divergence=%.9g"), cases.Num(), divergence));
    return true;
}

#endif
