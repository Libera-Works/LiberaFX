#include "../LiberaGpuState.h"
#include "liberafx/gpu/LbGpuInstructions.generated.h"
#include "liberafx/gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "LiberaTestCapture.h"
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
}

// Update: Position += (movement, 0, 0) (read, add a pool constant, store); Spawn: no instructions.
FLiberaGpuKernelPacket TestPacket(bool update, float movement)
{
    FLiberaGpuKernelPacket packet;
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

// Velocity = Flow Map (slot 0) at the Position projected on axes y (u) and x (v), bounds (-1, -1, 2, 2).
FLiberaGpuKernelPacket FlowMapTestPacket()
{
    FLiberaGpuKernelPacket packet;
    packet.Id = TEXT("wind");
    packet.bUpdate = true;
    packet.Bytes.SetNumZeroed(64 + 3 * 32 + 16);
    TestHeader(packet.Bytes, 3, 8, 1, 4);
    TestInstruction(packet.Bytes, 0, 1, 5, 0, MAX_uint32, MAX_uint32, 0, 0);
    TestInstruction(packet.Bytes, 1, 41, 5, 4, 0u | TestFloat3, TestConstant | 6u << 24, 0, 1u << 16);
    TestInstruction(packet.Bytes, 2, 18, 5, MAX_uint32, 4u | TestFloat3, MAX_uint32, 1, 0);
    for (auto index = 0; index < 4; ++index)
    {
        float value = index < 2 ? -1.0f : 2.0f;
        uint32 bits = 0;
        FMemory::Memcpy(&bits, &value, sizeof(bits));
        TestWord(packet.Bytes, 64 + 3 * 32 + index * 4, bits);
    }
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

    static constexpr auto GpuBytes = liberafx::gpu::kLbGpuParticleStrideBytes;
    static FTestParticle Read(const void* buffer, int32 index = 0)
    {
        const auto p = liberafx::gpu::readGpuParticle(buffer, index);
        FTestParticle result;
        result.PositionAge = FVector4f(p.position[0], p.position[1], p.position[2], p.age);
        result.VelocityLifetime = FVector4f(p.velocity[0], p.velocity[1], p.velocity[2], p.lifetime);
        result.Color = FVector4f(p.color[0], p.color[1], p.color[2], p.color[3]);
        result.SizeRotation = FVector4f(p.size[0], p.size[1], p.rotation, p.custom0);
        result.SeedAlive = FUintVector4(p.seed, p.alive ? 1 : 0, FMath::AsUInt(p.custom1), FMath::AsUInt(p.custom2));
        return result;
    }
    void Write(void* buffer, int32 index = 0) const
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
        p.custom0 = SizeRotation.W;
        p.age = PositionAge.W;
        p.lifetime = VelocityLifetime.W;
        p.seed = SeedAlive.X;
        p.alive = SeedAlive.Y != 0;
        p.custom1 = FMath::AsFloat(SeedAlive.Z);
        p.custom2 = FMath::AsFloat(SeedAlive.W);
        liberafx::gpu::writeGpuParticle(buffer, index, p);
    }
};

TSharedRef<FLiberaGpuState, ESPMode::ThreadSafe> TestState(float movement)
{
    auto state = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    state->Capacity = 1;
    state->MaximumRegisters = 8;
    state->Kernels.Add(TestPacket(false, 0));
    state->Kernels.Add(TestPacket(true, movement));
    FLiberaGpuFlowStep spawn;
    spawn.Kind = TEXT("Spawn");
    spawn.Index = 0;
    FLiberaGpuFlowStep update;
    update.Kind = TEXT("Update");
    update.Index = 1;
    state->Flow = {spawn, update};
    return state;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuScopeLifetimeTest,
    "Libera.GPU.Scope.PhysicalRetirementDoesNotRevokeDescendants",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuScopeLifetimeTest::RunTest(const FString& parameters)
{
    // CPU admission/ownership only. No RHI buffers, receipts, shader execution,
    // or synthetic GPU Ready state is created by this test.
    auto state = TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>(
        MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>());
    const auto scope = state->ScopeEpoch;
    auto root = TSharedPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(state->ParticleResources);
    auto rootLease = FLiberaGpuParticleConsumerLease::AcquireLegacy(root.ToSharedRef());
    if (!TestTrue(TEXT("Live legacy scope admits an initial lease"), rootLease.IsValid())) return false;
    auto child = TSharedPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(
        MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(scope, rootLease->ScopeTicket));
    auto childLease = TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>(
        MakeShared<FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>(child.ToSharedRef()));
    const auto descendant = MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(scope, childLease->ScopeTicket);
    const auto descendantLease = FLiberaGpuParticleConsumerLease(descendant);
    const auto rootWeak = TWeakPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(root);
    const auto childWeak = TWeakPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(child);
    TestTrue(TEXT("Descendant inherits the scope origin, not its ancestor physical epoch"),
        descendantLease.ScopeTicket.origin == scope && descendantLease.ScopeTicket.origin != root->Epoch &&
        descendantLease.ScopeTicket.origin != child->Epoch);
    TestFalse(TEXT("Candidate provenance cannot enter legacy draw/readback before commit"),
        FLiberaGpuParticleConsumerLease::AcquireLegacy(child.ToSharedRef()).IsValid());

    root->RetirePhysical();
    TestFalse(TEXT("Retiring a physical owner revokes its own lease"), rootLease->IsCurrent());
    TestTrue(TEXT("Root physical close preserves child and descendant admission"),
        childLease->IsCurrent() && descendantLease.IsCurrent());
    rootLease.Reset();
    root.Reset();
    state.Reset();
    TestFalse(TEXT("Descendants do not retain their physical root or State"), rootWeak.IsValid());
    TestTrue(TEXT("Root destruction does not close the logical scope"), descendantLease.IsCurrent());

    child->Epoch->invalidate();
    TestFalse(TEXT("Local physical mutation revokes that owner's old lease"), childLease->IsCurrent());
    TestTrue(TEXT("Intermediate physical mutation does not revoke descendants"), descendantLease.IsCurrent());
    childLease.Reset();
    child.Reset();
    TestFalse(TEXT("Intermediate physical owner can retire independently"), childWeak.IsValid());
    TestTrue(TEXT("Descendant remains current after all ancestors retire"), descendantLease.IsCurrent());

    scope->invalidate();
    TestFalse(TEXT("Normal scope mutation revokes inherited leases"), descendantLease.IsCurrent());
    const auto fresh = MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(scope);
    const auto freshLease = FLiberaGpuParticleConsumerLease::AcquireLegacy(fresh);
    TestTrue(TEXT("Nonterminal scope mutation admits a fresh legacy revision"),
        freshLease && freshLease->IsCurrent());
    scope->invalidate(); // GT is ahead of the RT's normal mutable frame.
    TestTrue(TEXT("GT admission revocation does not drop an already-recorded normal RT draw"),
        freshLease && !freshLease->IsCurrent() && freshLease->CanSubmit());
    const auto foreign = std::make_shared<liberafx::gpu::GenerationEpoch>();
    foreign->invalidate();
    foreign->invalidate(); // Same numeric revision as scope, different origin.
    TestEqual(TEXT("Foreign-origin fixture uses the same numeric scope revision"), foreign->value(), scope->value());
    const auto mismatched = MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(
        scope, liberafx::gpu::captureGeneration(foreign));
    TestFalse(TEXT("Equal numeric revisions from another scope are not interchangeable"),
        FLiberaGpuParticleConsumerLease(mismatched).IsCurrent());
    scope->close();
    TestTrue(TEXT("Terminal scope close suppresses even an already-recorded normal draw"),
        freshLease && !freshLease->CanSubmit());
    TestTrue(TEXT("Scope close revokes leases but does not close a physical epoch"),
        freshLease && !freshLease->IsCurrent() && liberafx::gpu::captureGeneration(fresh->Epoch).isCurrent());
    TestFalse(TEXT("Closed scope refuses new draw/readback acquisition"),
        FLiberaGpuParticleConsumerLease::AcquireLegacy(fresh).IsValid());
    scope->invalidate();
    TestEqual(TEXT("Closed scope cannot be reopened by normal mutation"), scope->value(), std::uint64_t{0});

    // Actual GT Stop must close the stable scope handle, not whichever physical
    // owner the render thread might have selected after initialization.
    auto runtime = TStrongObjectPtr<ULiberaGpuEffectRuntime>(NewObject<ULiberaGpuEffectRuntime>());
    runtime->State = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    runtime->State->Capacity = 8;
    const auto expectScopeRevoked = [&](const TCHAR* label, auto mutate)
    {
        const auto ticket = liberafx::gpu::captureGeneration(runtime->State->ScopeEpoch);
        mutate();
        TestFalse(label, ticket.isCurrent());
    };
    expectScopeRevoked(TEXT("Emitter configuration revokes pending scope work"), [&]()
    {
        TestTrue(TEXT("Emitter configuration accepted"), runtime->ConfigureEmitter(10, 7));
    });
    expectScopeRevoked(TEXT("Dynamic rate revokes pending scope work"), [&]()
    {
        TestTrue(TEXT("Dynamic rate accepted"), runtime->SetDynamicSpawnRate(5));
    });
    expectScopeRevoked(TEXT("Emitter Matrix revokes pending scope work"), [&]()
    {
        TestTrue(TEXT("Emitter Matrix accepted"), runtime->SetEmitterTransform(FMatrix44f::Identity));
    });
    expectScopeRevoked(TEXT("Queued burst revokes pending scope work"), [&]() { runtime->QueueBurst(1); });
    expectScopeRevoked(TEXT("Clearing a burst revokes pending scope work"), [&]() { runtime->ClearPendingBursts(); });
    expectScopeRevoked(TEXT("Pause revokes pending scope work"), [&]() { runtime->Pause(); });
    expectScopeRevoked(TEXT("A failed reset still aborts pending scope work"), [&]()
    {
        TestFalse(TEXT("Reset without a live owner is rejected"), runtime->ResetEffect());
    });
    TestTrue(TEXT("Rejected reset preserves the old scope for subsequent legacy playback"),
        liberafx::gpu::captureGeneration(runtime->State->ScopeEpoch).isCurrent());
    const auto stoppedPhysical = runtime->State->ParticleResources;
    const auto stoppedLease = FLiberaGpuParticleConsumerLease::AcquireLegacy(stoppedPhysical);
    const auto stoppedChild = MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(
        runtime->State->ScopeEpoch, liberafx::gpu::captureGeneration(runtime->State->ScopeEpoch));
    const auto stoppedChildLease = FLiberaGpuParticleConsumerLease(stoppedChild);
    runtime->Stop();
    TestFalse(TEXT("Stop detaches the runtime state on GT"), runtime->HasRuntimeState());
    TestTrue(TEXT("Stop revokes both selected and descendant admission"),
        stoppedLease && !stoppedLease->IsCurrent() && !stoppedChildLease.IsCurrent());
    TestTrue(TEXT("Stop does not retire or rewrite a retained physical payload"),
        liberafx::gpu::captureGeneration(stoppedPhysical->Epoch).isCurrent());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuInterpreterShaderCompileTest,
    "Libera.GPU.Compute.InterpreterShaderCompilation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuInterpreterShaderCompileTest::RunTest(const FString& parameters)
{
    TShaderMapRef<FLiberaGpuInterpreterCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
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
    FTestParticle result[3]{};
    ENQUEUE_RENDER_COMMAND(LiberaGpuReadbackTest)([first, edited, &result](FRHICommandListImmediate& commandList)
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
        FLiberaGpuFrame frame;
        frame.SpawnCount = 1;
        frame.Delta = 0.5f;
        first->Dispatch(commandList, frame);
        read(first, result[0]);
        edited->Dispatch(commandList, frame);
        read(edited, result[1]);
        first->Dispatch(commandList, frame);
        read(first, result[2]);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Spawn and update produced a live particle"), result[0].SeedAlive.Y == 1);
    TestTrue(TEXT("GPU position changed"), FMath::IsNearlyEqual(result[0].PositionAge.X, 1.0f));
    TestTrue(TEXT("GPU age advanced"), FMath::IsNearlyEqual(result[0].PositionAge.W, 0.5f));
    TestTrue(TEXT("GPU color initialized"), FMath::IsNearlyEqual(result[0].Color.X, 1.0f));
    TestTrue(TEXT("Different IR produced different GPU position"), FMath::IsNearlyEqual(result[1].PositionAge.X, 3.0f));
    TestTrue(TEXT("Lifetime killed the particle"), result[2].SeedAlive.Y == 0);
    return true;
}

// #274: a step's spawn range that wraps the ring is one range: Spawn Index runs 0..n-1 across the wrap, as in Godot and
// Unity (one dispatch there too) and in the batched dispatch. Spawn: Position.x = Spawn Index; capacity 8, the range
// starts at slot 5 with 5 particles (slots 5, 6, 7, 0, 1). Before, Unreal dispatched the wrapped part separately and
// its Spawn Index restarted at 0 in slot 0.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuSpawnIndexWrapTest,
    "Libera.GPU.Compute.SpawnIndexAcrossWrap",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuSpawnIndexWrapTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for this test."));
        return false;
    }
    constexpr auto Capacity = 8;
    auto state = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    state->Capacity = Capacity;
    state->MaximumRegisters = 8;
    FLiberaGpuKernelPacket spawn;
    spawn.Bytes.SetNumZeroed(64 + 2 * 32);
    TestHeader(spawn.Bytes, 2, 8, 0, 0);
    TestInstruction(spawn.Bytes, 0, 2, 5, 0, MAX_uint32, MAX_uint32, 13, 0); // words 0-3 = (Spawn Index, 0, 0)
    TestInstruction(spawn.Bytes, 1, 18, 5, MAX_uint32, 0u | TestFloat3, MAX_uint32, 0, 0); // Position = it
    state->Kernels.Add(spawn);
    FLiberaGpuFlowStep step;
    step.Kind = TEXT("Spawn");
    step.Index = 0;
    state->Flow = {step};
    FTestParticle result[Capacity]{};
    ENQUEUE_RENDER_COMMAND(LiberaGpuSpawnIndexWrapTest)([state, &result](FRHICommandListImmediate& commandList)
    {
        FLiberaGpuFrame frame;
        frame.SpawnStart = 5;
        frame.SpawnCount = 5;
        frame.Delta = 0.1f;
        state->Dispatch(commandList, frame);
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.TestReadback"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(state->ParticleResources->ParticleBuffer()), Capacity * FTestParticle::GpuBytes);
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback)) return;
        if (const auto* data = readback.Lock(Capacity * FTestParticle::GpuBytes))
        {
            for (auto slot = 0; slot < Capacity; ++slot) result[slot] = FTestParticle::Read(data, slot);
            readback.Unlock();
        }
    });
    FlushRenderingCommands();
    const int32 expected[Capacity] = {3, 4, -1, -1, -1, 0, 1, 2}; // -1: not spawned
    for (auto slot = 0; slot < Capacity; ++slot)
    {
        if (expected[slot] < 0)
            TestTrue(*FString::Printf(TEXT("Slot %d is not spawned"), slot), result[slot].SeedAlive.Y == 0);
        else
            TestTrue(*FString::Printf(TEXT("Slot %d: Spawn Index %d (read %f)"), slot, expected[slot], result[slot].PositionAge.X),
                result[slot].SeedAlive.Y == 1 && result[slot].PositionAge.X == float(expected[slot]));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuInactiveRecordingTest,
    "Libera.GPU.Compute.InactiveRecording",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuInactiveRecordingTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for inactive recording."));
        return false;
    }
    const auto state = TestState(1);
    state->Capacity = 3; // Active lane, new birth, and untouched dead lane.
    auto rejected = false;
    auto independent = false;
    auto unchanged = false;
    auto preserved = false;
    auto simulated = false;
    auto witnessed = false;
    auto invalidOrder = false;
    auto leased = false;
    auto identitySealed = false;
    auto legacyIdentityRejected = false;
    auto physicalIndependent = false;
    auto legacyMutationRevoked = false;
    auto selectorFinalized = false;
    auto selectorRejected = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuInactiveRecording)(
        [state, &rejected, &independent, &unchanged, &preserved, &simulated, &witnessed, &invalidOrder, &leased, &identitySealed,
            &legacyIdentityRejected, &physicalIndependent, &legacyMutationRevoked, &selectorFinalized, &selectorRejected](FRHICommandListImmediate& commandList)
    {
        auto error = FString{};
        auto frame = FLiberaGpuFrame{};
        frame.Delta = 0.125f;
        frame.SpawnCount = 1;
        const auto source = state->ParticleResources;
        rejected = !state->RecordInactiveFrame(commandList, frame, error) && !error.IsEmpty();
        auto emptyFrame = frame;
        emptyFrame.SpawnCount = 0;
        state->Dispatch(commandList, emptyFrame); // Real empty initialized scope.
        const auto firstIdentity = state->RecordInactiveFrame(commandList, frame, error);
        const auto secondIdentity = firstIdentity ?
            state->RecordInactiveFrame(commandList, emptyFrame, error, firstIdentity) : nullptr;
        const auto descendantLease = secondIdentity ?
            FLiberaGpuParticleConsumerLease::AcquireImmutable(secondIdentity.ToSharedRef()) : nullptr;
        if (firstIdentity && descendantLease && descendantLease->IsCurrent())
        {
            firstIdentity->RetirePhysical(); // Physical source retirement only.
            physicalIndependent = descendantLease->IsCurrent();
        }
        state->Dispatch(commandList, frame);
        legacyMutationRevoked = descendantLease && !descendantLease->IsCurrent();
        {
            FRDGBuilder graph(commandList);
            // Unused custom placeholder and register lanes carry nonzero bits.
            AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(source->CustomBuffer())), 0x12345678u);
            AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(source->Registers)), 0x9abcdef0u);
            graph.Execute();
        }
        const auto read = [&](const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 bytes, TArray<uint8>& output)
        {
            FRHIGPUBufferReadback readback(TEXT("LiberaGpu.InactiveReadback"));
            FRDGBuilder graph(commandList);
            AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(buffer), bytes);
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback))
            {
                return false;
            }
            const auto* data = readback.Lock(bytes);
            if (!data)
            {
                return false;
            }
            output.SetNumUninitialized(bytes);
            FMemory::Memcpy(output.GetData(), data, bytes);
            readback.Unlock();
            return true;
        };
        auto before = TArray<uint8>{};
        if (firstIdentity && secondIdentity)
        {
            auto first = TArray<uint8>{}, second = TArray<uint8>{}, ids = TArray<uint8>{}, nextIds = TArray<uint8>{};
            auto firstSelector = TArray<uint8>{}, secondSelector = TArray<uint8>{};
            if (read(firstIdentity->ParticleReceipt, 36, first) && read(secondIdentity->ParticleReceipt, 36, second) &&
                read(firstIdentity->IdentityIds, 3 * 8, ids) && read(secondIdentity->IdentityIds, 3 * 8, nextIds) &&
                read(firstIdentity->FrameSelector, 4, firstSelector) && read(secondIdentity->FrameSelector, 4, secondSelector))
            {
                auto a = std::array<uint32, 9>{}, b = std::array<uint32, 9>{};
                FMemory::Memcpy(a.data(), first.GetData(), 36);
                FMemory::Memcpy(b.data(), second.GetData(), 36);
                auto birthId = uint64{};
                FMemory::Memcpy(&birthId, ids.GetData(), 8);
                identitySealed = a[0] == 1 && b[0] == 1 && a[3] == 1 && a[4] == 0 && a[5] == 1 &&
                    a[6] == 2 && b[6] == 5 && b[3] == 1 && b[4] == 0 && b[5] == 0 && a[1] == b[1] && a[2] == b[2] &&
                    (a[7] != b[7] || a[8] != b[8]) && birthId == 1 && ids == nextIds;
                auto selectedA = uint32{}, selectedB = uint32{};
                FMemory::Memcpy(&selectedA, firstSelector.GetData(), 4);
                FMemory::Memcpy(&selectedB, secondSelector.GetData(), 4);
                selectorFinalized = identitySealed && selectedA == 5 && selectedB == 6 &&
                    a[1] == uint32(firstIdentity->RecordedScope) && a[2] == uint32(firstIdentity->RecordedScope >> 32) &&
                    a[7] == uint32(firstIdentity->RecordedNonce) && a[8] == uint32(firstIdentity->RecordedNonce >> 32) &&
                    b[1] == uint32(secondIdentity->RecordedScope) && b[2] == uint32(secondIdentity->RecordedScope >> 32) &&
                    b[7] == uint32(secondIdentity->RecordedNonce) && b[8] == uint32(secondIdentity->RecordedNonce >> 32);
            }
        }
        auto custom = TArray<uint8>{};
        auto registers = TArray<uint8>{};
        if (!read(source->ParticleBuffer(), 3 * FTestParticle::GpuBytes, before) || !read(source->CustomBuffer(), 4, custom) ||
            !read(source->Registers, 3 * FMath::Max(1u, state->MaximumRegisters) * 4, registers))
        {
            return;
        }
        frame.SpawnStart = 1;
        const auto programCount = state->Programs.Num();
        auto pending = state->RecordInactiveFrame(commandList, frame, error);
        if (!pending || !error.IsEmpty())
        {
            return;
        }
        independent = pending->Particles.GetReference() != source->ParticleBuffer().GetReference() &&
            pending->CustomData.GetReference() != source->CustomBuffer().GetReference() &&
            pending->Registers.GetReference() != source->Registers.GetReference() &&
            &state->ParticleResources.Get() == &source.Get() &&
            state->Programs.Num() == programCount;
        auto after = TArray<uint8>{};
        auto pendingParticles = TArray<uint8>{};
        auto pendingCustom = TArray<uint8>{};
        auto pendingRegisters = TArray<uint8>{};
        auto afterCustom = TArray<uint8>{};
        auto afterRegisters = TArray<uint8>{};
        if (!read(source->ParticleBuffer(), 3 * FTestParticle::GpuBytes, after) ||
            !read(source->CustomBuffer(), 4, afterCustom) || !read(source->Registers, 3 * FMath::Max(1u, state->MaximumRegisters) * 4, afterRegisters) ||
            !read(pending->Particles, 3 * FTestParticle::GpuBytes, pendingParticles) || !read(pending->CustomData, 4, pendingCustom) ||
            !read(pending->Registers, 3 * FMath::Max(1u, state->MaximumRegisters) * 4, pendingRegisters))
        {
            return;
        }
        unchanged = before == after && custom == afterCustom && registers == afterRegisters;
        // #225: registers are word-major (word w of all 3 lanes at bytes w * 12); the Update packet writes words 0-2 and
        // 4-6, so words 3 and 7 are never touched.
        preserved = custom == pendingCustom &&
            FMemory::Memcmp(registers.GetData() + 3 * 12, pendingRegisters.GetData() + 3 * 12, 12) == 0 &&
            FMemory::Memcmp(registers.GetData() + 7 * 12, pendingRegisters.GetData() + 7 * 12, 12) == 0;
        const auto previous = FTestParticle::Read(before.GetData());
        const auto updated = FTestParticle::Read(pendingParticles.GetData());
        const auto born = FTestParticle::Read(pendingParticles.GetData(), 1);
        simulated = updated.PositionAge.W > previous.PositionAge.W && born.SeedAlive.Y == 1;
        auto trace = TArray<uint8>{};
        auto rejectedReceipt = TArray<uint8>{};
        if (read(pending->ParticleReceipt, 36, rejectedReceipt))
        {
            auto status = uint32{};
            FMemory::Memcpy(&status, rejectedReceipt.GetData(), 4);
            legacyIdentityRejected = (status & 2u) != 0;
            auto rejectedSelector = TArray<uint8>{};
            if (read(pending->FrameSelector, 4, rejectedSelector))
            {
                auto selected = uint32{};
                FMemory::Memcpy(&selected, rejectedSelector.GetData(), 4);
                selectorRejected = legacyIdentityRejected && selected == 0;
            }
        }
        if (read(pending->ExecutionTrace, 4 * 8, trace))
        {
            auto words = std::array<uint32, 8>{};
            FMemory::Memcpy(words.data(), trace.GetData(), sizeof(words));
            witnessed = pending->ExecutionPasses == 2 && words[0] == 2 && words[2] == 2 && words[4] == 2 &&
                words[1] == 0 && words[3] == 1 && words[5] == 0 && words[6] == 0 && words[7] == 0 &&
                !source->ExecutionTrace;
        }
        frame.SpawnCount = uint32(state->Capacity) + 1;
        rejected = rejected && !state->RecordInactiveFrame(commandList, frame, error) && !error.IsEmpty();
        frame.SpawnCount = 1;
        state->TestTraceFirstOrdinal = 1; // Skip ordinal one on the REAL interpreter path.
        const auto invalid = state->RecordInactiveFrame(commandList, frame, error);
        state->TestTraceFirstOrdinal = 0;
        if (invalid && read(invalid->ExecutionTrace, 4 * 8, trace) && read(source->ParticleBuffer(), 3 * FTestParticle::GpuBytes, after))
        {
            auto failure = uint32{};
            FMemory::Memcpy(&failure, trace.GetData() + 3 * 8, 4);
            invalidOrder = failure != 0 && before == after;
        }
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireImmutable(pending.ToSharedRef());
        if (consumer && consumer->IsImmutable() && consumer->IsCurrent())
        {
            const auto weak = TWeakPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(pending);
            pending.Reset(); // The consumer, not the producer, now owns this payload.
            state->ScopeEpoch->invalidate();
            auto retained = TArray<uint8>{};
            leased = weak.IsValid() && !consumer->IsCurrent() &&
                read(consumer->Owner->ParticleBuffer(), 3 * FTestParticle::GpuBytes, retained) && retained == pendingParticles;
            state->ScopeEpoch->close();
            leased = leased && !consumer->IsCurrent() &&
                !state->RecordInactiveFrame(commandList, frame, error) && !error.IsEmpty();
        }
        // All waits above are test readbacks, not production stage receipts.
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Uninitialized and invalid frames reject with a reason"), rejected);
    TestTrue(TEXT("Inactive payloads are independent and never selected"), independent);
    TestTrue(TEXT("Active particle/custom/register bytes are unchanged"), unchanged);
    TestTrue(TEXT("Custom and untouched register data survive the copy"), preserved);
    TestTrue(TEXT("Real interpreter spawn AND update execute on inactive data"), simulated);
    TestTrue(TEXT("Every real kernel lane completed in order and only the admitted birth was marked"), witnessed);
    TestTrue(TEXT("Real ready receipts finalize their candidate-local selectors"), selectorFinalized);
    TestTrue(TEXT("A failed receipt cannot finalize its candidate selector"), selectorRejected);
    TestTrue(TEXT("Missing first ordinal sets sticky GPU failure without changing the source"), invalidOrder);
    TestTrue(TEXT("Const consumer retains its payload after producer release and source revocation"), leased);
    TestTrue(TEXT("Real prepare/spawn/update/seal chain binds stable birth IDs to scope/generation/nonce"), identitySealed);
    TestTrue(TEXT("Untracked legacy live particles never acquire invented birth identities"), legacyIdentityRejected);
    TestTrue(TEXT("Actual recorded descendant survives its parent's physical retirement"), physicalIndependent);
    TestTrue(TEXT("Actual legacy dispatch revokes recorded descendant admission"), legacyMutationRevoked);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuBillboardReadbackTest,
    "Libera.GPU.Render.BillboardFramebuffer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuBillboardReadbackTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for framebuffer proof."));
        return false;
    }
    auto state = TestState(0);
    int32 litPixels[3]{}, leftPixels = 0, rightPixels = 0;
    auto translated = FMatrix44f::Identity;
    translated.M[0][3] = 0.75f;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFramebufferTest)([state, &litPixels, &leftPixels, &rightPixels, translated](FRHICommandListImmediate& commandList)
    {
        auto render = [&commandList](const TSharedRef<FLiberaGpuState, ESPMode::ThreadSafe>& renderState,
            int32& lit, int32* left, int32* right, const FMatrix44f& drawTransform)
        {
            FRHIGPUTextureReadback readback(TEXT("LiberaGpu.FramebufferProof"));
            FRDGBuilder graph(commandList);
            auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(32, 32),
                PF_R8G8B8A8, FClearValueBinding::Black,
                TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("LiberaGpu.TestFramebuffer"));
            AddClearRenderTargetPass(graph, target);
            auto draw = graph.AllocParameters<FLiberaGpuBillboardPassParameters>();
            const auto resourceOwner = renderState->ParticleResources;
            draw->VS.ParticleData = graph.CreateSRV(graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer()));
            draw->VS.ViewProjection = FMatrix44f::Identity;
            draw->VS.PreViewTranslation = FVector3f::ZeroVector;
            draw->PS.BillboardTexture = GWhiteTexture->TextureRHI;
            draw->PS.TextureFlags = 0;
            draw->PS.BillboardSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
            draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
            AddLiberaGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 32, 32), 1,
                GMaxRHIFeatureLevel, TEXT("LiberaGpu.TestBillboards"),
                ELiberaGpuBillboardBlend::Alpha, LiberaGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 1, 0), 1, drawTransform));
            AddEnqueueCopyPass(graph, &readback, target);
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback))
            {
                return;
            }
            int32 pitch = 0;
            auto pixels = static_cast<const uint8*>(readback.Lock(pitch));
            if (pixels)
            {
                for (auto y = 0; y < 32; ++y)
                    for (auto x = 0; x < 32; ++x)
                    {
                        auto pixel = pixels + (y * pitch + x) * 4;
                        if (pixel[0] > 16 || pixel[1] > 16 || pixel[2] > 16)
                        {
                            ++lit;
                            if (left && x < 16) ++*left;
                            if (right && x >= 16) ++*right;
                        }
                    }
            }
            readback.Unlock();
        };
        FLiberaGpuFrame frame;
        frame.SpawnCount = 1;
        frame.Delta = 0.5f;
        state->Dispatch(commandList, frame);
        render(state, litPixels[0], nullptr, nullptr, FMatrix44f::Identity);
        auto anchoredState = TestState(0);
        auto anchoredFrame = frame;
        anchoredFrame.Position = FVector3f(10, 0, 0);
        anchoredState->Dispatch(commandList, anchoredFrame);
        render(anchoredState, litPixels[1], &leftPixels, &rightPixels,
            RelativeToEmitter(translated, anchoredFrame.Position));
        state->Dispatch(commandList, frame);
        render(state, litPixels[2], nullptr, nullptr, FMatrix44f::Identity);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("GPU billboard vertex/pixel pipeline produced framebuffer pixels"), litPixels[0] > 512);
    TestTrue(TEXT("Connected draw Matrix rebases world-space particles and transforms the draw"), litPixels[1] > 512);
    TestTrue(TEXT("Translated draw Matrix moves billboard pixels to the expected side"), rightPixels > leftPixels);
    TestEqual(TEXT("Dead particles produce no framebuffer pixels"), litPixels[2], 0);
    auto sourceBounds = FBox(FVector(-1), FVector(1));
    auto rotatedScaled = FMatrix44f::Identity;
    rotatedScaled.M[0][0] = 0;
    rotatedScaled.M[0][1] = -1;
    rotatedScaled.M[1][0] = 2;
    rotatedScaled.M[1][1] = 0;
    rotatedScaled.M[0][3] = 0.75f;
    auto transformedBounds = FBox(ForceInit);
    TestTrue(TEXT("Affine draw Matrix produces conservative transformed bounds"),
        TransformGpuBounds(sourceBounds, rotatedScaled, transformedBounds));
    TestTrue(TEXT("Transformed bounds include authored translation and rotation/scale"),
        FMath::IsNearlyEqual(transformedBounds.Min.X, -0.25, 1e-5) &&
        FMath::IsNearlyEqual(transformedBounds.Max.X, 1.75, 1e-5) &&
        FMath::IsNearlyEqual(transformedBounds.Min.Y, -2.0, 1e-5) &&
        FMath::IsNearlyEqual(transformedBounds.Max.Y, 2.0, 1e-5));
    AddInfo(FString::Printf(TEXT("GPU framebuffer proof: identity=%d translated=%d dead=%d pixels"), litPixels[0], litPixels[1], litPixels[2]));
    return true;
}

namespace
{
FString LiberaGpuFixturePath(const FString& name)
{
    auto plugin = IPluginManager::Get().FindPlugin(TEXT("LiberaRuntimeForUnreal"));
    return plugin ? FPaths::Combine(plugin->GetBaseDir(),
        TEXT("Source/LiberaGpuRuntime/Private/Tests/Fixtures"), name) : FString();
}

TSharedPtr<FJsonObject> LiberaGpuReadReference(const FString& name)
{
    FString text;
    TSharedPtr<FJsonObject> result;
    if (FFileHelper::LoadFileToString(text, *LiberaGpuFixturePath(name)))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), result);
    return result;
}

ULiberaGpuEffectAsset* LiberaGpuReadFixture(const FString& name, FString& error)
{
    FString text;
    if (!FFileHelper::LoadFileToString(text, *LiberaGpuFixturePath(name + TEXT(".lfxgpu"))))
    {
        error = TEXT("Missing generated canonical UE GPU fixture.");
        return nullptr;
    }
    auto asset = NewObject<ULiberaGpuEffectAsset>();
    return asset->ImportBundle(text, error) ? asset : nullptr;
}

// The compiled kernels of a canonical reference fixture (math, noise, noiseguards): each kernel is evaluated on its own,
// so the fixture (<name>.kernels.json) is a list of packets, not a program delivery.
bool LiberaGpuReadKernels(const FString& name, TArray<FLiberaGpuKernelPacket>& kernels, FString& error)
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

// Runs one kernel over the inputs; textures fill the kernel's resource slots in order.
bool LiberaGpuEvaluateReferences(const TArray<FLiberaGpuKernelPacket>& kernels, const FString& kernelId,
    const TArray<FTestParticle>& inputs, TArray<FTestParticle>& outputs, TArray<UTexture2D*> textures = {})
{
    auto kernel = kernels.FindByPredicate([&kernelId](const FLiberaGpuKernelPacket& packet) { return packet.Id == kernelId; });
    if (!kernel || inputs.IsEmpty()) return false;
    auto state = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    state->Capacity = inputs.Num();
    state->Kernels.Add(*kernel);
    state->MaximumRegisters = ComponentPacketWord(kernel->Bytes, 16);
    for (const auto* texture : textures)
    {
        FLiberaGpuRenderTexture binding;
        binding.Reference = texture->TextureReference.TextureReferenceRHI;
        state->Textures.Add(MoveTemp(binding));
    }
    FLiberaGpuFlowStep step;
    step.Kind = kernel->bUpdate ? TEXT("Update") : TEXT("Spawn");
    step.Index = 0;
    state->Flow.Add(step);
    state->TestInitialParticles.SetNumZeroed(inputs.Num() * FTestParticle::GpuBytes);
    for (auto index = 0; index < inputs.Num(); ++index) inputs[index].Write(state->TestInitialParticles.GetData(), index);
    outputs.SetNum(inputs.Num());
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuReferenceReadback)([state, &outputs, &copied](FRHICommandListImmediate& commandList)
    {
        FLiberaGpuFrame frame;
        state->Dispatch(commandList, frame);
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.CanonicalReference"));
        FRDGBuilder graph(commandList);
        auto bytes = outputs.Num() * FTestParticle::GpuBytes;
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
            for (auto index = 0; index < outputs.Num(); ++index) outputs[index] = FTestParticle::Read(data, index);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuDefaultEmitterRendererTest,
    "Libera.GPU.Render.AuthoredDefaultEmitterBuiltinWhite",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuDefaultEmitterRendererTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for authored starter rendering proof."));
        return false;
    }
    FString error;
    auto asset = LiberaGpuReadFixture(TEXT("white-emitter"), error);
    if (!asset) { AddError(error); return false; }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaGpuStarterRenderWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    auto actor = world->SpawnActor<AActor>();
    if (!actor) { world->DestroyWorld(false); return false; }
    auto runtime = NewObject<ULiberaGpuEffectRuntime>(actor);
    runtime->Initialize(actor);
    TestTrue(TEXT("Actual GPU runtime accepts the canonical default starter"), runtime->SetEffect(asset));
    TestTrue(TEXT("Actual GPU runtime starts playback"), runtime->Play());
    runtime->Tick(0.2f);
    auto state = runtime->State;
    if (!state)
    {
        AddError(runtime->LastError);
        runtime->Stop();
        world->DestroyWorld(false);
        return false;
    }
    auto copied = false;
    FTestParticle first;
    auto readParticle = [&copied, &first, &state]()
    {
        copied = false;
        ENQUEUE_RENDER_COMMAND(LiberaGpuStarterParticle)([&copied, &first, state](FRHICommandListImmediate& commandList)
        {
            const auto resourceOwner = state->ParticleResources;
            if (!resourceOwner->ParticleBuffer()) return;
            FRHIGPUBufferReadback readback(TEXT("LiberaGpu.StarterParticle"));
            FRDGBuilder graph(commandList);
            AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer()), FTestParticle::GpuBytes);
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback))
            {
                return;
            }
            if (auto data = readback.Lock(FTestParticle::GpuBytes))
            {
                first = FTestParticle::Read(data);
                copied = true;
            }
            readback.Unlock();
        });
        FlushRenderingCommands();
    };
    readParticle();
    TestTrue(TEXT("Actual starter Spawn+Update dispatched to GPU"), copied);
    TestEqual(TEXT("Canonical Size stays 0.2 (the full width, #240); visibility is not a synthetic large particle"), first.SizeRotation.X, 0.2f);
    TestTrue(TEXT("Canonical gravity/position/age execute on GPU"),
        FMath::IsNearlyEqual(first.VelocityLifetime.Y, 1.038f, 0.0001f) &&
        FMath::IsNearlyEqual(first.PositionAge.Y, 0.2076f, 0.0001f) &&
        FMath::IsNearlyEqual(first.PositionAge.W, 0.2f, 0.0001f) && first.SeedAlive.Y == 1);
    int32 litPixels[3]{};
    int32 centerGreen[2]{};
    ENQUEUE_RENDER_COMMAND(LiberaGpuStarterFramebuffer)([state, &litPixels, &centerGreen](FRHICommandListImmediate& commandList)
    {
        auto render = [&commandList, state](int32& lit, int32* green, ELiberaGpuBillboardBlend blend, float sizeScale)
        {
            FRHIGPUTextureReadback readback(TEXT("LiberaGpu.AuthoredStarterFramebuffer"));
            FRDGBuilder graph(commandList);
            auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(128, 128),
                PF_R8G8B8A8, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource),
                TEXT("LiberaGpu.StarterFramebuffer"));
            AddClearRenderTargetPass(graph, target);
            auto draw = graph.AllocParameters<FLiberaGpuBillboardPassParameters>();
            const auto resourceOwner = state->ParticleResources;
            draw->VS.ParticleData = graph.CreateSRV(graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer()));
            // Perspective at 200 UE units, 90-degree FOV, Y-forward/Z-up: not an identity/huge-quad test.
            draw->VS.ViewProjection = FMatrix44f(
                FPlane4f(1, 0, 0, 0), FPlane4f(0, 0, 0, 1),
                FPlane4f(0, 1, 0, 0), FPlane4f(0, 0, 100, 200));
            draw->VS.PreViewTranslation = FVector3f::ZeroVector;
            draw->PS.BillboardTexture = state->Textures[0].GetTexture();
            draw->PS.TextureFlags = 0;
            draw->PS.BillboardSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
            draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
            AddLiberaGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 128, 128), state->Capacity,
                GMaxRHIFeatureLevel, TEXT("LiberaGpu.TestStarter"), blend,
                LiberaGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 0, 1), sizeScale));
            AddEnqueueCopyPass(graph, &readback, target);
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback))
            {
                return;
            }
            int32 pitch = 0;
            if (auto pixels = static_cast<const uint8*>(readback.Lock(pitch)))
            {
                for (auto y = 0; y < 128; ++y)
                    for (auto x = 0; x < 128; ++x)
                    {
                        auto pixel = pixels + (y * pitch + x) * 4;
                        if (pixel[0] > 16 || pixel[1] > 16 || pixel[2] > 16) ++lit;
                    }
                if (green) *green = pixels[(64 * pitch + 64) * 4 + 1];
            }
            readback.Unlock();
        };
        render(litPixels[0], nullptr, state->Flow.Last().BillboardBlend, state->Flow.Last().SizeScale);
        render(litPixels[1], nullptr, state->Flow.Last().BillboardBlend, 1);
        render(litPixels[2], &centerGreen[0], ELiberaGpuBillboardBlend::Alpha, 100);
        render(litPixels[2], &centerGreen[1], ELiberaGpuBillboardBlend::Additive, 100);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Explicit white/default Size0.1 renders visible pixels at a realistic camera distance"), litPixels[0] >= 16);
    TestTrue(TEXT("Explicit renderer sizeScale fixes the centimeter subpixel starter"), litPixels[0] > litPixels[1]);
    TestTrue(TEXT("Additive and alpha material presets actually produce different framebuffer colors"),
        centerGreen[1] > centerGreen[0] + 30);
    runtime->Pause();
    auto paused = first;
    runtime->Tick(0.25f);
    readParticle();
    TestTrue(TEXT("Pause preserves actual GPU particle bytes"), copied && FMemory::Memcmp(&first, &paused, sizeof(first)) == 0);
    TestTrue(TEXT("Resume retains the same GPU state"), runtime->Play());
    runtime->Tick(0.1f);
    readParticle();
    TestTrue(TEXT("Resume advances real GPU age"), copied && first.PositionAge.W > paused.PositionAge.W);
    auto previousState = TWeakPtr<FLiberaGpuState, ESPMode::ThreadSafe>(state);
    auto previousResources = TWeakPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(state->ParticleResources);
    auto consumerResources = TSharedPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(state->ParticleResources);
    FString editedBundle;
    if (FFileHelper::LoadFileToString(editedBundle, *LiberaGpuFixturePath(TEXT("white-emitter.lfxgpu"))))
    {
        editedBundle = editedBundle.Replace(TEXT("builtin:default-sprite-additive"), TEXT("builtin:default-sprite-alpha"));
        auto alphaAsset = ULiberaGpuEffectAsset::CreateInMemory(actor, editedBundle, error);
        TestTrue(TEXT("Accepted material edit can replace the GPU runtime effect"), alphaAsset && runtime->SetEffect(alphaAsset));
        TestTrue(TEXT("Material edit starts a fresh renderer snapshot"), runtime->Play() && runtime->State != state);
        TestEqual(TEXT("Effect replacement closes the old scope independently of retained physical resources"),
            consumerResources->ScopeEpoch->value(), std::uint64_t{0});
        TestTrue(TEXT("Effect replacement allocates a different scope token"),
            runtime->State && runtime->State->ScopeEpoch != consumerResources->ScopeEpoch);
        TestTrue(TEXT("Replacement owns a separate particle payload"),
            runtime->State && &runtime->State->ParticleResources.Get() != consumerResources.Get());
        if (runtime->State)
            TestEqual(TEXT("Replacement actually selects alpha instead of additive"),
                runtime->State->Flow.Last().BillboardBlend, ELiberaGpuBillboardBlend::Alpha);
    }
    else AddError(TEXT("Missing starter fixture for material replacement test."));
    state.Reset();
    FlushRenderingCommands();
    TestFalse(TEXT("Replacing the effect releases the previous render state"), previousState.IsValid());
    TestTrue(TEXT("An acquired consumer retains its payload without retaining the old effect state"),
        previousResources.IsValid() && consumerResources->ParticleBuffer() && consumerResources->CustomBuffer());
    consumerResources.Reset();
    TestFalse(TEXT("Payload owner releases after its last CPU consumer"), previousResources.IsValid());
    FBox bounds;
    TestFalse(TEXT("No invented dynamic particle bounds"), runtime->GetPreviewBounds(bounds));
    runtime->LocalPreviewBounds = FBox(FVector(-100), FVector(100));
    TestTrue(TEXT("Explicit conservative framing bounds are available"), runtime->GetPreviewBounds(bounds));
    const auto resetScope = runtime->State->ScopeEpoch;
    TestTrue(TEXT("Explicit reset of the current effect is accepted"), runtime->ResetEffect());
    TestEqual(TEXT("Explicit reset closes the old scope"), resetScope->value(), std::uint64_t{0});
    TestTrue(TEXT("Explicit reset installs a new scope identity"),
        runtime->State && runtime->State->ScopeEpoch != resetScope);
    TestTrue(TEXT("Private static-white selection can begin on the fresh real adapter"), runtime->BeginSelectedVerification());
    const auto selectedState = runtime->State;
    const auto bootstrap = LiberaLoadSelected(*selectedState);
    runtime->QueueBurst(1);
    runtime->RejectNextSelectedForVerification = true; // Abort AFTER real GPU completion, not a synthetic Ready receipt.
    runtime->Tick(0.125f, 0);
    TestTrue(TEXT("Completed GPU proposal abort preserves the selected CPU frame and pending burst"),
        LiberaLoadSelected(*selectedState) == bootstrap && runtime->GetSimulationTime() == 0 &&
        runtime->PendingBurst == 1 && runtime->FrameIndex == 0);
    runtime->Tick(0.125f, 0);
    const auto committed = LiberaLoadSelected(*selectedState);
    TestTrue(TEXT("GT commit publishes receipt/selector/clock/cursor/burst together"),
        committed && committed != bootstrap && committed->Selector == 5 && committed->Frame == 1 &&
        committed->Cursor == 1 && committed->Elapsed == 0.125 && runtime->GetSimulationTime() == 0.125 &&
        runtime->PendingBurst == 0 && runtime->FrameIndex == 1 && runtime->SpawnCursor == 1);
    TestTrue(TEXT("Selected real Host/VM shares the GPU cohort and immutable source lineage"),
        committed && bootstrap && committed->Host && bootstrap->Host &&
        committed->Host->isPreparedFrom(bootstrap->Host) &&
        committed->Host->stamp().generation == bootstrap->Host->stamp().generation &&
        committed->Host->stamp().revision == bootstrap->Host->stamp().revision + 1 &&
        committed->Host->clock().effectTime == 0.125 && bootstrap->Host->clock().effectTime == 0 &&
        committed->Owner->VerificationHost == committed->Host && committed->Host->pendingEvents() == 0);
    if (committed && committed->Selector != 0)
    {
        FString selectedReport;
        TestTrue(TEXT("Actual diagnostic readback acquires the selected cohort"), runtime->VerifyGpuSmoke(selectedReport));
        const auto lease = MakeShared<FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>(
            committed->Owner, liberafx::gpu::captureGeneration(committed->Admission), committed->Selector);
        auto recordedConsumer = false;
        ENQUEUE_RENDER_COMMAND(LiberaGpuSelectedRasterConsumer)(
            [selectedState, committed, lease, &recordedConsumer](FRHICommandListImmediate& commands)
            {
                FRDGBuilder graph(commands);
                auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(4, 4), PF_R8G8B8A8,
                    FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource),
                    TEXT("LiberaGpu.SelectedConsumerTarget"));
                AddClearRenderTargetPass(graph, target);
                auto draw = graph.AllocParameters<FLiberaGpuBillboardPassParameters>();
                draw->VS.ParticleData = graph.CreateSRV(graph.RegisterExternalBuffer(committed->Owner->Particles));
                draw->VS.SelectedReceipt = graph.CreateSRV(graph.RegisterExternalBuffer(committed->Owner->ParticleReceipt));
                draw->VS.SelectedSelector = graph.CreateSRV(graph.RegisterExternalBuffer(committed->Owner->FrameSelector));
                draw->VS.ViewProjection = FMatrix44f::Identity;
                draw->VS.PreViewTranslation = FVector3f::ZeroVector;
                draw->PS.PixelCount = 0; draw->PS.TextureFlags = 0;
                draw->PS.BillboardTexture = GWhiteTexture->TextureRHI;
                draw->PS.BillboardSampler = TStaticSamplerState<SF_Point>::GetRHI();
                draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
                AddLiberaGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 4, 4), selectedState->Capacity,
                    GMaxRHIFeatureLevel, TEXT("LiberaGpu.SelectedConsumer"), ELiberaGpuBillboardBlend::Alpha,
                    LiberaGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 1, 0), 1), nullptr, 1, false, lease);
                TRefCountPtr<IPooledRenderTarget> retainedTarget;
                graph.QueueTextureExtraction(target, &retainedTarget);
                graph.Execute();
                commands.SubmitAndBlockUntilGPUIdle();
                commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
                const auto lock = std::lock_guard<std::mutex>(committed->Owner->ConsumerMutex);
                recordedConsumer = !committed->Owner->ConsumerFences.IsEmpty();
            });
        FlushRenderingCommands(); // Recording assertion only; not a pixel/GPU completion claim.
        TestTrue(TEXT("Actual selected raster records a tracked final-consumer GPU fence"), recordedConsumer);
        runtime->Tick(0.125f, 0);
        const auto second = LiberaLoadSelected(*selectedState);
        TestTrue(TEXT("Next real generation revokes old admission without cancelling descendants"),
            second && second->Selector == 6 && second->Frame == 2 && second->Elapsed == 0.25 &&
            second->Host && second->Host->isCurrent() && second->Host->isPreparedFrom(committed->Host) &&
            second->Host->clock().effectTime == 0.25 && committed->Host->clock().effectTime == 0.125 &&
            !lease->CanSubmit() && committed->Scope.isCurrent() && committed->Owner->Particles);
        runtime->Pause();
        runtime->Tick(0.25f, 0);
        TestTrue(TEXT("Private pause cancels proposals, not the committed frame"),
            second && LiberaLoadSelected(*selectedState) == second && second->Scope.isCurrent() &&
            runtime->GetSimulationTime() == 0.25);
        TestTrue(TEXT("Private resume retains the selected scope"), runtime->Play());
        TestFalse(TEXT("Unsupported material/input mutation is visible, not partially applied"),
            runtime->SetDrawTransform(FMatrix44f::Identity, false));
        runtime->QueueBurst(1);
        runtime->RejectNextSelectedForVerification = true;
        runtime->TickSelectedVerification(0, 0, true);
        TestTrue(TEXT("Aborted REAL root force/GPU candidate preserves source and queued burst"),
            LiberaLoadSelected(*selectedState) == second && runtime->PendingBurst == 1 &&
            second->Host->emissionOpen() && second->Host->pendingEvents() == 0);
        runtime->TickSelectedVerification(0, 0, true);
        const auto terminal = LiberaLoadSelected(*selectedState);
        TestTrue(TEXT("Terminal cohort owns actual Host force event and zero-birth GPU receipt"),
            terminal && terminal != second && terminal->Host->terminal() && !terminal->Host->emissionOpen() &&
            terminal->Host->pendingEvents() == 1 && terminal->Receipt[5] == 0 &&
            terminal->Elapsed == second->Elapsed && runtime->PendingBurst == 0);
        auto cursor = liberafx::gpu::VerificationEventCursor{};
        auto event = liberafx::SpawnableHostEvent{};
        TestTrue(TEXT("Current selected adapter claims owned REAL Host event; second claim is Busy"),
            ClaimLiberaSelectedHost(selectedState.ToSharedRef(), cursor, event) == liberafx::Result::Ok &&
            event.kind == liberafx::SpawnableHostEventKind::ForceTerminated && event.instanceId == 0 &&
            event.time == terminal->Elapsed && cursor.sequence == 1 &&
            ClaimLiberaSelectedHost(selectedState.ToSharedRef(), cursor, event) == liberafx::Result::Busy);
        auto wrongCursor = cursor;
        ++wrongCursor.sequence;
        TestTrue(TEXT("Future ACK rejected; real current ACK and duplicate consume no GPU proof"),
            AcknowledgeLiberaSelectedHost(selectedState.ToSharedRef(), wrongCursor) == liberafx::Result::NotReady &&
            AcknowledgeLiberaSelectedHost(selectedState.ToSharedRef(), cursor) == liberafx::Result::Ok &&
            AcknowledgeLiberaSelectedHost(selectedState.ToSharedRef(), cursor) == liberafx::Result::Ok &&
            terminal->Host->pendingEvents() == 0 &&
            ClaimLiberaSelectedHost(selectedState.ToSharedRef(), cursor, event) == liberafx::Result::NotReady);
        runtime->Tick(0.125f, 0);
        TestTrue(TEXT("Terminal cohort cannot resume VM/GPU stepping after ACK"),
            LiberaLoadSelected(*selectedState) == terminal);
        TestFalse(TEXT("Terminal diagnostic does not fabricate empty particles"), runtime->VerifyGpuSmoke(selectedReport));
        TestTrue(TEXT("Reset returns private selection to a fresh legacy scope"), runtime->ResetEffect());
        TestTrue(TEXT("Reset invalidates even duplicate old real-event ACK"),
            AcknowledgeLiberaSelectedHost(selectedState.ToSharedRef(), cursor) == liberafx::Result::NotReady);
        TestTrue(TEXT("Reset revokes the old selected scope while retained leases pin its buffers"),
            !committed->Scope.isCurrent() && committed->Owner->Particles &&
            !committed->Host->isCurrent() &&
            !runtime->State->PrivateSelection.load());
        TestTrue(TEXT("Fresh root-only fixture can begin after terminal reset"), runtime->BeginSelectedVerification());
        const auto stopState = runtime->State;
        runtime->TickSelectedVerification(0, 0, true);
        TestTrue(TEXT("A real in-flight event is invalidated on explicit stop"),
            ClaimLiberaSelectedHost(stopState.ToSharedRef(), cursor, event) == liberafx::Result::Ok);
        runtime->Stop();
        TestTrue(TEXT("Stop rejects stale in-flight ACK without claiming GPU completion"),
            AcknowledgeLiberaSelectedHost(stopState.ToSharedRef(), cursor) == liberafx::Result::NotReady);
        TestTrue(TEXT("Restore fresh ordinary scope for existing teardown check"), runtime->ResetEffect());
        if (runtime->Play() && runtime->BeginSelectedVerification(true))
        {
            const auto eventState = runtime->State;
            const auto eventRoot = LiberaLoadSelected(*eventState);
            runtime->QueueBurst(1);
            runtime->RejectNextSelectedForVerification = true;
            runtime->TickSelectedVerification(0.0078125f, 0, false, true);
            TestTrue(TEXT("Aborted actual normal event/GPU proposal preserves the source and input"),
                LiberaLoadSelected(*eventState) == eventRoot &&
                eventRoot->Host->pendingEvents() == 0 && runtime->PendingBurst == 1);
            runtime->TickSelectedVerification(0.0078125f, 0, false, true);
            const auto spawned = LiberaLoadSelected(*eventState);
            TestTrue(TEXT("Normal actual Spawn owns the same GPU lifecycle topology cohort"),
                spawned && spawned != eventRoot && spawned->Topology &&
                spawned->Topology->receipt() == spawned->Receipt && !spawned->Host->terminal() &&
                spawned->Host->pendingEvents() == 1 && spawned->Inputs.SpawnCount == 1 &&
                spawned->InputBurst == 1 && spawned->Inputs.Seed == uint32(runtime->EmitterSeed) &&
                spawned->bDynamicInputRate == (runtime->DynamicSpawnRate >= 0));
            auto eventCursor = liberafx::gpu::VerificationEventCursor{};
            auto progressEvent = liberafx::SpawnableHostEvent{};
            TestTrue(TEXT("Claim actual progressing Spawn"), ClaimLiberaSelectedHost(eventState.ToSharedRef(),
                eventCursor, progressEvent) == liberafx::Result::Ok &&
                progressEvent.kind == liberafx::SpawnableHostEventKind::Spawn);
            runtime->Tick(0.25f, 0);
            TestTrue(TEXT("Normal pending event blocks another VM/GPU frame"),
                LiberaLoadSelected(*eventState) == spawned);
            TestTrue(TEXT("ACK actual Spawn"), AcknowledgeLiberaSelectedHost(eventState.ToSharedRef(), eventCursor) ==
                liberafx::Result::Ok);
            auto ribbon = liberafx::gpu::VerificationTopologyFrame::RibbonCopy{};
            TestTrue(TEXT("Actual GPU topology reaches core Ribbon CPU copy, not a draw ACK"),
                CopyLiberaSelectedRibbon(eventState.ToSharedRef(), ribbon) == liberafx::Result::Ok &&
                ribbon.vertices.empty() && ribbon.indices.empty()); // Single-node topology.
            runtime->Tick(0.25f, 0);
            TestTrue(TEXT("Actual expiry emits ordered Destroy then cleanup Stop"),
                ClaimLiberaSelectedHost(eventState.ToSharedRef(), eventCursor, progressEvent) == liberafx::Result::Ok &&
                progressEvent.kind == liberafx::SpawnableHostEventKind::Destroy &&
                AcknowledgeLiberaSelectedHost(eventState.ToSharedRef(), eventCursor) == liberafx::Result::Ok &&
                ClaimLiberaSelectedHost(eventState.ToSharedRef(), eventCursor, progressEvent) == liberafx::Result::Ok &&
                progressEvent.kind == liberafx::SpawnableHostEventKind::Stop);
            TestTrue(TEXT("Reset while actual normal batch is in flight"), runtime->ResetEffect());
            TestTrue(TEXT("Reset permanently invalidates old normal cursor"),
                AcknowledgeLiberaSelectedHost(eventState.ToSharedRef(), eventCursor) == liberafx::Result::NotReady);
            if (runtime->Play() && runtime->BeginSelectedVerification(true))
            {
                const auto normalStopState = runtime->State;
                runtime->TickSelectedVerification(0, 0, false, true);
                TestTrue(TEXT("Fresh normal Spawn can be claimed before stop"),
                    ClaimLiberaSelectedHost(normalStopState.ToSharedRef(), eventCursor, progressEvent) ==
                        liberafx::Result::Ok);
                runtime->Stop();
                TestTrue(TEXT("Stop invalidates a normal in-flight cursor"),
                    AcknowledgeLiberaSelectedHost(normalStopState.ToSharedRef(), eventCursor) ==
                        liberafx::Result::NotReady);
                TestTrue(TEXT("Restore ordinary playback after normal-event stop"), runtime->Play());
            }
            else
            {
                AddError(TEXT("Normal-progress stop scenario could not start."));
            }
        }
        else
        {
            AddError(TEXT("Bounded real lifecycle verification could not start."));
        }
    }
    auto finalState = TWeakPtr<FLiberaGpuState, ESPMode::ThreadSafe>(runtime->State);
    TestTrue(TEXT("A live renderer exists before Stop"), finalState.IsValid());
    runtime->Tick(0.1f);
    runtime->Stop();
    TestFalse(TEXT("Stop detaches the render state on the game thread"), runtime->HasRuntimeState());
    FlushRenderingCommands();
    TestFalse(TEXT("Stopped render state is released after queued rendering drains"), finalState.IsValid());
    world->DestroyWorld(false);
    FlushRenderingCommands();
    AddInfo(FString::Printf(TEXT("Canonical starter GPU render: size0.1 scale100=%d pixels, legacy scale1=%d; pause/resume verified"),
        litPixels[0], litPixels[1]));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuExtendedMathTest,
    "Libera.GPU.Compute.ExtendedMathCanonicalReferences",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuExtendedMathTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) { AddError(TEXT("Real SM5 GPU required.")); return false; }
    FString error;
    auto asset = TArray<FLiberaGpuKernelPacket>{};
    const auto read = LiberaGpuReadKernels(TEXT("math"), asset, error);
    auto reference = LiberaGpuReadReference(TEXT("math.reference.json"));
    if (!read || !reference) { AddError(FString::Printf(TEXT("Canonical math fixture unavailable: %s"), *error)); return false; }
    auto absolute = float(reference->GetNumberField(TEXT("absoluteTolerance")));
    auto relative = float(reference->GetNumberField(TEXT("relativeTolerance")));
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
                components, absolute, relative);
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
    auto asset = TArray<FLiberaGpuKernelPacket>{};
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

    auto guards = TArray<FLiberaGpuKernelPacket>{};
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFlowMapReadbackTest,
    "Libera.GPU.Compute.FlowMapTextureSampling",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFlowMapReadbackTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for FlowMap sampling verification."));
        return false;
    }

    auto texture = UTexture2D::CreateTransient(2, 2, PF_B8G8R8A8);
    if (!TestNotNull(TEXT("Transient FlowMap texture is created"), texture))
    {
        return false;
    }
    texture->SRGB = false;
    texture->Filter = TF_Bilinear;
    if (!texture->GetPlatformData() || texture->GetPlatformData()->Mips.IsEmpty())
    {
        AddError(TEXT("Transient FlowMap texture has no writable mip."));
        return false;
    }
    auto& mip = texture->GetPlatformData()->Mips[0];
    auto pixels = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
    if (!pixels)
    {
        mip.BulkData.Unlock();
        AddError(TEXT("Transient FlowMap texture mip could not be locked."));
        return false;
    }
    pixels[0] = FColor::Black;
    pixels[1] = FColor(255, 128, 0, 255);
    pixels[2] = FColor::Black;
    pixels[3] = FColor::Black;
    mip.BulkData.Unlock();
    texture->UpdateResource();
    FlushRenderingCommands();

    // Core reads and checks FlowMap2D slots (Runtime/tests/GpuPayloadTests.cpp); here the packet samples one texture.
    FTestParticle input;
    input.PositionAge = FVector4f(-0.5f, 0.5f, 0, 0);
    input.VelocityLifetime.W = 1000;
    input.SeedAlive = FUintVector4(1, 1, 0, 0);
    TArray<FTestParticle> outputs;
    if (!LiberaGpuEvaluateReferences({FlowMapTestPacket()}, TEXT("wind"), {input}, outputs, {texture}))
    {
        AddError(TEXT("FlowMap GPU kernel dispatch or readback failed."));
        return false;
    }
    TestTrue(TEXT("FlowMap red channel maps to selected U axis"),
        FMath::IsNearlyEqual(outputs[0].VelocityLifetime.Y, 1.0f, 0.02f));
    TestTrue(TEXT("FlowMap green channel is decoded from unsigned to signed values"),
        FMath::IsNearlyZero(outputs[0].VelocityLifetime.X, 0.02f));
    TestTrue(TEXT("FlowMap leaves the unused world axis at zero"),
        FMath::IsNearlyZero(outputs[0].VelocityLifetime.Z, 0.02f));
    TestEqual(TEXT("FlowMap writes a finite live particle"), outputs[0].SeedAlive.Y, 1u);
    AddInfo(TEXT("FlowMap world-axis projection, texture sampling and signed RG decoding executed on the GPU."));
    return true;
}

static bool ReadFluid2DField(const TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>& state,
    int32 fieldIndex, TArray<FVector4f>& values)
{
    FlushRenderingCommands();
    if (!state || !state->FluidFields.IsValidIndex(fieldIndex) || !state->FluidFields[fieldIndex])
        return false;
    const auto byteCount = int32(state->FluidSettings.width * state->FluidSettings.height * sizeof(FVector4f));
    auto copied = false;
    values.SetNumUninitialized(byteCount / sizeof(FVector4f));
    ENQUEUE_RENDER_COMMAND(LiberaGpuFluidFieldReadback)(
        [state, fieldIndex, byteCount, &values, &copied](FRHICommandListImmediate& commandList)
        {
            FRHIGPUBufferReadback readback(TEXT("LiberaGpu.Fluid2DField"));
            FRDGBuilder graph(commandList);
            AddEnqueueCopyPass(graph, &readback,
                graph.RegisterExternalBuffer(state->FluidFields[fieldIndex]), byteCount);
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback)) return;
            if (const auto* data = readback.Lock(byteCount))
            {
                FMemory::Memcpy(values.GetData(), data, byteCount);
                readback.Unlock();
                copied = true;
            }
        });
    FlushRenderingCommands();
    return copied;
}

static bool RenderFluidPlaneProof(const TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>& state,
    int32& nonblackPixels, TArray<FLinearColor>* capturedPixels = nullptr)
{
    nonblackPixels = 0;
    if (capturedPixels) capturedPixels->Reset();
    if (!state || !state->bFluid2D) return false;
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFluidPlaneReadback)(
        [state, &nonblackPixels, &copied, capturedPixels](FRHICommandListImmediate& commandList)
        {
            FRHIGPUTextureReadback readback(TEXT("LiberaGpu.Fluid2DPlane"));
            FRDGBuilder graph(commandList);
            auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(32, 32),
                PF_FloatRGBA, FClearValueBinding::Transparent,
                TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("LiberaGpu.FluidPlaneTarget"));
            AddClearRenderTargetPass(graph, target);
            if (state->bFluidVisible && state->FluidOutput)
            {
                auto draw = graph.AllocParameters<FLiberaFluidPlanePassParameters>();
                draw->Shader.LiberaFluid2DSurfaceViewProjection = FMatrix44f::Identity;
                draw->Shader.LiberaFluid2DSurfaceViewProjection.M[0][0] = 0.01f;
                draw->Shader.LiberaFluid2DSurfaceViewProjection.M[1][1] = 0.01f;
                draw->Shader.LiberaFluid2DSurfaceModelToWorld = state->FluidLocalToWorld;
                draw->Shader.LiberaFluid2DSurfacePreViewTranslation = FVector3f::ZeroVector;
                draw->Shader.LiberaFluid2DSurfaceDomainSize = FVector2f(state->FluidSettings.domainWidth * state->FluidSizeScale,
                    state->FluidSettings.domainHeight * state->FluidSizeScale);
                draw->Shader.LiberaFluid2DSurfaceDye = graph.RegisterExternalTexture(state->FluidOutput.GetReference());
                draw->Shader.LiberaFluid2DSurfaceLinear = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
                draw->RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
                AddLiberaFluidPlaneRasterPass(graph, draw, FIntRect(0, 0, 32, 32),
                    GMaxRHIFeatureLevel, TEXT("LiberaGpu.FluidPlaneProof"));
            }
            AddEnqueueCopyPass(graph, &readback, target);
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback)) return;
            auto rowPitch = int32{};
            const auto* data = static_cast<const uint8*>(readback.Lock(rowPitch));
            if (!data) return;
            for (auto y = 0; y < 32; ++y)
            {
                auto row = reinterpret_cast<const FFloat16*>(data + y * rowPitch * 4 * sizeof(FFloat16));
                for (auto x = 0; x < 32; ++x)
                {
                    const auto* rgba = row + x * 4;
                    if (rgba[0].GetFloat() > 0.01f || rgba[1].GetFloat() > 0.01f ||
                        rgba[2].GetFloat() > 0.01f)
                        ++nonblackPixels;
                    if (capturedPixels)
                        capturedPixels->Emplace(rgba[0].GetFloat(), rgba[1].GetFloat(),
                            rgba[2].GetFloat(), rgba[3].GetFloat());
                }
            }
            readback.Unlock();
            copied = true;
        });
    FlushRenderingCommands();
    return copied;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFluid2DExecutionTest,
    "Libera.GPU.Fluid2D.ExecutionAndPlaneFramebuffer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFluid2DExecutionTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for 2D fluid execution and framebuffer proof."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LiberaGpuFluid2DWorld")), nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated fluid test world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto runtime = NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient);
    runtime->Initialize(actor);

    auto settings = liberafx::gpu::Fluid2DSettings{};
    settings.width = 24;
    settings.height = 40;
    settings.pressureIterations = 39;
    settings.sourceRadius = 0.18f;
    settings.sourceY = 0.18f;
    settings.sourceVelocityY = 50;
    settings.densityDissipation = 10;
    settings.colorR = 1;
    settings.colorG = 0.25f;
    settings.colorB = 0.1f;
    TestTrue(TEXT("Portable 24x40 odd-iteration fluid settings are valid"),
        liberafx::gpu::validFluid2DSettings(settings));
    TestTrue(TEXT("Fluid runtime accepts only its validated settings and built-in display"),
        runtime->SetFluid2D(settings, 100, FMatrix44f::Identity, true));
    TestTrue(TEXT("Fluid runtime starts"), runtime->Play());
    runtime->Tick(0);
    auto pixels = TArray<FLinearColor>{};
    auto readbackReport = FString{};
    if (!TestTrue(TEXT("Zero-delta RGBA16F output can be read back"),
        runtime->VerifyFluid2DReadback(pixels, readbackReport)))
    {
        AddInfo(readbackReport);
        world->DestroyWorld(false);
        return false;
    }
    TestTrue(TEXT("Zero delta produces an entirely blank output"),
        pixels.Num() == 24 * 40 && pixels.ContainsByPredicate(
            [](const auto& pixel) { return pixel.R != 0 || pixel.G != 0 || pixel.B != 0 || pixel.A != 0; }) == false);

    runtime->Tick(settings.maximumStep);
    if (!TestTrue(TEXT("Source produces actual density output texels"),
        runtime->VerifyFluid2DReadback(pixels, readbackReport)))
    {
        AddInfo(readbackReport);
        world->DestroyWorld(false);
        return false;
    }
    auto injectedAlpha = 0.0f;
    for (const auto& pixel : pixels) injectedAlpha += pixel.A;
    TestTrue(TEXT("Density injection writes finite translucent RGBA16F output"), injectedAlpha > 0.01f);
    auto hasCorrectPremultipliedColor = false;
    for (const auto& pixel : pixels)
    {
        if (pixel.A <= 0.01f) continue;
        hasCorrectPremultipliedColor |= pixel.R <= pixel.A + 0.001f &&
            pixel.G <= pixel.A + 0.001f && pixel.B <= pixel.A + 0.001f &&
            pixel.R > pixel.G * 2 && pixel.G > pixel.B * 1.5f;
    }
    TestTrue(TEXT("Fluid color is preserved as premultiplied translucent RGBA"),
        hasCorrectPremultipliedColor);
    AddInfo(readbackReport);
    auto oddState = runtime->State;
    TestEqual(TEXT("One independent render-thread fluid state exists"), runtime->HasRuntimeState(), true);
    auto litPlanePixels = 0;
    auto initialPlanePixels = TArray<FLinearColor>{};
    TestTrue(TEXT("Production fluid plane vertex/pixel pipeline executes"),
        RenderFluidPlaneProof(oddState, litPlanePixels, &initialPlanePixels));
    TestTrue(TEXT("Fluid plane produces actual nonblack translucent pixels"), litPlanePixels > 0);
    double planeAlpha = 0;
    double planeCentroidX = 0;
    double planeCentroidY = 0;
    for (auto index = 0; index < initialPlanePixels.Num(); ++index)
    {
        const auto alpha = initialPlanePixels[index].A;
        if (alpha <= 0.001f) continue;
        const auto x = index % 32;
        const auto y = index / 32;
        planeAlpha += alpha;
        planeCentroidX += x * alpha;
        planeCentroidY += y * alpha;
    }
    TestTrue(TEXT("Logical source Y maps to the lower local-XY screen half"),
        planeAlpha > 0 && planeCentroidY / planeAlpha > 16.0);
    auto planeColorIsPremultiplied = false;
    for (const auto& pixel : initialPlanePixels)
        if (pixel.A > 0.01f)
            planeColorIsPremultiplied |= pixel.R <= pixel.A + 0.001f &&
                pixel.G <= pixel.A + 0.001f && pixel.B <= pixel.A + 0.001f &&
                pixel.R > pixel.G * 2 && pixel.G > pixel.B * 1.5f;
    TestTrue(TEXT("Production plane preserves color and premultiplied alpha"),
        planeColorIsPremultiplied);

    auto translated = FMatrix44f::Identity;
    translated.M[0][3] = 0.75f;
    TestTrue(TEXT("Fluid presentation accepts a translated affine world transform"),
        runtime->SetFluidPresentation(translated, true));
    FlushRenderingCommands();
    auto translatedPixels = TArray<FLinearColor>{};
    TestTrue(TEXT("Translated fluid plane still rasterizes"),
        RenderFluidPlaneProof(oddState, litPlanePixels, &translatedPixels));
    double translatedWeight = 0;
    double translatedCentroidX = 0;
    for (auto index = 0; index < translatedPixels.Num(); ++index)
    {
        const auto alpha = translatedPixels[index].A;
        if (alpha <= 0.001f) continue;
        translatedWeight += alpha;
        translatedCentroidX += (index % 32) * alpha;
    }
    AddInfo(FString::Printf(TEXT("Fluid raster centroid X: original=%.3f translated=%.3f; alpha=%.3f"),
        planeCentroidX / FMath::Max(planeAlpha, 1e-9),
        translatedCentroidX / FMath::Max(translatedWeight, 1e-9), translatedWeight));
    TestTrue(TEXT("Fluid local-to-world transform moves the rendered plane pixels"),
        translatedWeight > 0 &&
        FMath::Abs(translatedCentroidX / translatedWeight - planeCentroidX / planeAlpha) > 0.25);
    TestTrue(TEXT("Fluid visibility can be disabled without destroying simulation state"),
        runtime->SetFluidPresentation(translated, false));
    FlushRenderingCommands();
    TestTrue(TEXT("Hidden fluid plane leaves only its transparent framebuffer clear"),
        RenderFluidPlaneProof(oddState, litPlanePixels));
    TestEqual(TEXT("Hidden fluid emits no colored plane pixels"), litPlanePixels, 0);
    TestTrue(TEXT("Fluid presentation visibility can be restored"),
        runtime->SetFluidPresentation(FMatrix44f::Identity, true));
    FlushRenderingCommands();

    ENQUEUE_RENDER_COMMAND(LiberaGpuFluidDisableSourceForTest)(
        [oddState](FRHICommandListImmediate&) { oddState->FluidSettings.sourceEnabled = false; });
    for (auto step = 0; step < 10; ++step) runtime->Tick(settings.maximumStep);
    runtime->Tick(0.2f);
    TestTrue(TEXT("Source-disabled simulation returns a finite output"),
        runtime->VerifyFluid2DReadback(pixels, readbackReport));
    auto fadedAlpha = 0.0f;
    for (const auto& pixel : pixels) fadedAlpha += pixel.A;
    TestTrue(TEXT("Source disable prevents reinjection while density dissipates"),
        fadedAlpha < injectedAlpha);
    auto fadedPlanePixels = TArray<FLinearColor>{};
    TestTrue(TEXT("Faded fluid plane remains renderable with source disabled"),
        RenderFluidPlaneProof(oddState, litPlanePixels, &fadedPlanePixels));
    auto fadedWeight = 0.0;
    auto fadedCentroidY = 0.0;
    for (auto index = 0; index < fadedPlanePixels.Num(); ++index)
    {
        const auto alpha = fadedPlanePixels[index].A;
        if (alpha <= 0.001f) continue;
        fadedWeight += alpha;
        fadedCentroidY += (index / 32) * alpha;
    }
    AddInfo(FString::Printf(TEXT("Fluid raster centroid Y: injected=%.3f faded=%.3f; alpha sums %.3f/%.3f"),
        planeCentroidY / FMath::Max(planeAlpha, 1e-9), fadedCentroidY / FMath::Max(fadedWeight, 1e-9),
        planeAlpha, fadedWeight));
    TestTrue(TEXT("Positive logical Y velocity advects the displayed plume upward"),
        fadedWeight > 0 && fadedCentroidY / fadedWeight < planeCentroidY / planeAlpha);
    TestTrue(TEXT("Excess long-frame delta is discarded and counted"),
        oddState->FluidDiscardedDelta > 0.1);
    for (auto fieldIndex = 0; fieldIndex < 7; ++fieldIndex)
    {
        auto values = TArray<FVector4f>{};
        if (!TestTrue(FString::Printf(TEXT("Fluid field %d actual GPU readback"), fieldIndex),
            ReadFluid2DField(oddState, fieldIndex, values)))
            continue;
        TestEqual(FString::Printf(TEXT("Fluid field %d retains exact non-square grid count"), fieldIndex),
            values.Num(), 24 * 40);
        TestFalse(FString::Printf(TEXT("Fluid field %d has no nonfinite values"), fieldIndex),
            values.ContainsByPredicate([](const auto& value) {
                return !FMath::IsFinite(value.X) || !FMath::IsFinite(value.Y) ||
                    !FMath::IsFinite(value.Z) || !FMath::IsFinite(value.W);
            }));
        if (fieldIndex == static_cast<int32>(liberafx::gpu::Fluid2DField::Velocity))
        {
            auto boundaryFinite = true;
            for (auto y = 0; y < 40; ++y)
                for (auto x = 0; x < 24; ++x)
                {
                    const auto& velocity = values[y * 24 + x];
                    if ((x == 0 || x == 23) && FMath::Abs(velocity.X) > 0.001f) boundaryFinite = false;
                    if ((y == 0 || y == 39) && FMath::Abs(velocity.Y) > 0.001f) boundaryFinite = false;
                }
            TestTrue(TEXT("Velocity boundary condition clamps outward normal components"), boundaryFinite);
        }
        if (fieldIndex == static_cast<int32>(liberafx::gpu::Fluid2DField::PressureScratch))
            TestTrue(TEXT("Odd Jacobi count publishes the final pressure from PressureScratch"),
                values.ContainsByPredicate([](const auto& value) { return FMath::Abs(value.X) > 1e-7f; }));
    }

    auto evenSettings = settings;
    evenSettings.pressureIterations = 40;
    evenSettings.sourceEnabled = true;
    evenSettings.sourceDensity = 0;
    evenSettings.sourceVelocityX = 0;
    evenSettings.sourceVelocityY = 2;
    evenSettings.buoyancy = 0;
    auto secondActor = world->SpawnActor<AActor>();
    auto second = NewObject<ULiberaGpuEffectRuntime>(secondActor, NAME_None, RF_Transient);
    second->Initialize(secondActor);
    TestTrue(TEXT("Even pressure runtime accepts its own settings"),
        second->SetFluid2D(evenSettings, 100, FMatrix44f::Identity, false));
    TestTrue(TEXT("Second fluid effect starts independently"), second->Play());
    second->Tick(settings.maximumStep);
    auto evenState = second->State;
    TestFalse(TEXT("Two effects own distinct pressure and dye buffers"), oddState == evenState);
    auto evenPressure = TArray<FVector4f>{};
    TestTrue(TEXT("Even Jacobi count leaves pressure in Pressure"),
        ReadFluid2DField(evenState, static_cast<int32>(liberafx::gpu::Fluid2DField::Pressure), evenPressure));
    TestEqual(TEXT("Even-pressure readback uses the non-square grid"), evenPressure.Num(), 24 * 40);
    TestTrue(TEXT("Velocity-only source produces a finite nonzero even-iteration pressure field"),
        !evenPressure.IsEmpty() && evenPressure.ContainsByPredicate([](const auto& value) {
            return FMath::IsFinite(value.X) && FMath::Abs(value.X) > 1e-7f;
        }));

    runtime->Stop();
    FlushRenderingCommands();
    TestFalse(TEXT("Stop detaches active fluid state"), runtime->HasRuntimeState());
    TestFalse(TEXT("Stop hides/releases the fluid output resource"), oddState->bFluidVisible || oddState->FluidOutput);
    TestTrue(TEXT("Stop clears the production fluid plane framebuffer"),
        RenderFluidPlaneProof(oddState, litPlanePixels));
    TestEqual(TEXT("No unrelated primitives can keep a stopped fluid plane visible"), litPlanePixels, 0);
    TestTrue(TEXT("Stopped fluid can reset from its saved validated configuration"), runtime->Play());
    runtime->Tick(0);
    TestTrue(TEXT("Reset output starts blank"), runtime->VerifyFluid2DReadback(pixels, readbackReport));
    TestTrue(TEXT("Reset clears every dye texel"), pixels.ContainsByPredicate(
        [](const auto& pixel) { return pixel.R != 0 || pixel.G != 0 || pixel.B != 0 || pixel.A != 0; }) == false);
    runtime->Stop();
    second->Stop();
    FlushRenderingCommands();
    world->DestroyWorld(false);
    AddInfo(TEXT("Fluid2D tested with 24x40 RGBA16F, odd/even Jacobi pressure buffers, source disable, capped delta, live field readback and native plane raster."));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFluid2DVorticityTest,
    "Libera.GPU.Fluid2D.VorticityConfinement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFluid2DVorticityTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Vorticity verification requires a real SM5 GPU."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LiberaFluidVorticityWorld")), nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated vorticity world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto baseline = NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient);
    auto confined = NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient);
    baseline->Initialize(actor);
    confined->Initialize(actor);
    auto settings = liberafx::gpu::Fluid2DSettings{};
    settings.width = 24;
    settings.height = 40;
    settings.domainWidth = 2;
    settings.pressureIterations = 39;
    settings.sourceRadius = 0.18f;
    TestTrue(TEXT("Zero-strength baseline accepted"), baseline->SetFluid2D(settings, 1, FMatrix44f::Identity, false));
    settings.vorticity = 12.5f;
    TestTrue(TEXT("Confinement settings accepted"), confined->SetFluid2D(settings, 1, FMatrix44f::Identity, false));
    TestTrue(TEXT("Baseline starts"), baseline->Play());
    TestTrue(TEXT("Confined fluid starts"), confined->Play());
    for (auto step = 0; step < 30; ++step)
    {
        baseline->Tick(1.0f / 60);
        confined->Tick(1.0f / 60);
    }
    auto original = TArray<FVector4f>{};
    auto actual = TArray<FVector4f>{};
    const auto read = ReadFluid2DField(baseline->State, 0, original) && ReadFluid2DField(confined->State, 0, actual);
    if (TestTrue(TEXT("Both velocity fields remain GPU-resident until diagnostic readback"), read) &&
        TestEqual(TEXT("Non-square field counts match"), actual.Num(), original.Num()))
    {
        auto maximumDifference = 0.0f;
        for (auto index = 0; index < actual.Num(); ++index)
        {
            const auto& value = actual[index];
            TestTrue(TEXT("Confined velocities are finite"), FMath::IsFinite(value.X) && FMath::IsFinite(value.Y));
            maximumDifference = FMath::Max(maximumDifference,
                FMath::Max(FMath::Abs(value.X - original[index].X), FMath::Abs(value.Y - original[index].Y)));
            const auto x = index % settings.width;
            const auto y = index / settings.width;
            if (x == 0 || x == settings.width - 1) TestTrue(TEXT("Closed X boundary"), FMath::Abs(value.X) < 1e-6f);
            if (y == 0 || y == settings.height - 1) TestTrue(TEXT("Closed Y boundary"), FMath::Abs(value.Y) < 1e-6f);
        }
        TestTrue(TEXT("Confinement changes the projected velocity relative to the disabled control"), maximumDifference > 1e-6f);
        AddInfo(FString::Printf(TEXT("Vorticity 24x40 after 30 substeps: maximum velocity difference=%g"), maximumDifference));
    }
    baseline->Stop();
    confined->Stop();
    FlushRenderingCommands();
    world->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFluid2DModelsTest,
    "Libera.GPU.Fluid2D.ModelsAndSceneFramebuffer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFluid2DModelsTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Real SM5 GPU required for fluid model acceptance."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaFluidModelsWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Model scene world"), world))
    {
        return false;
    }
    if (GEngine)
    {
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    }
    auto* actor = world->SpawnActor<AActor>();
    auto* captureActor = world->SpawnActor<ASceneCapture2D>();
    auto* capture = captureActor->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(captureActor);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(256, 256, PF_B8G8R8A8, false);
    target->UpdateResourceImmediate(true);
    capture->TextureTarget = target;
    capture->bCaptureEveryFrame = false;
    capture->bCaptureOnMovement = false;
    capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
    capture->ProjectionType = ECameraProjectionMode::Orthographic;
    capture->ShowFlags.SetAtmosphere(false);
    capture->ShowFlags.SetFog(false);
    capture->ShowFlags.SetPostProcessing(true);
    capture->ShowFlags.SetLighting(false);
    captureActor->SetActorLocationAndRotation(FVector(0, 0, 1000), FRotator(-90, 0, 0));
    auto* runtime = NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient);
    runtime->Initialize(actor);
    const auto sum = [](const TArray<FVector4f>& values, int32 lane)
    {
        auto result = 0.0;
        for (const auto& value : values)
        {
            result += value[lane];
        }
        return result;
    };
    const auto capturePixels = [&]()
    {
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        capture->CaptureScene();
        FlushRenderingCommands();
        auto pixels = TArray<FColor>{};
        target->GameThread_GetRenderTargetResource()->ReadPixels(pixels);
        LiberaTestCapture::Save(TEXT("capture"), target, pixels);
        return pixels;
    };
    for (auto scenario = 0; scenario < 6; ++scenario)
    {
        auto settings = liberafx::gpu::Fluid2DSettings{};
        settings.width = 24;
        settings.height = 40;
        settings.pressureIterations = 128;
        settings.maximumSubsteps = 32;
        settings.model = scenario < 2 ? 1 : scenario < 4 ? 2 : 3;
        settings.sourceEnabled = scenario != 0 && scenario != 2;
        settings.domainWidth = settings.domainHeight = settings.model == 2 ? 10 : 1;
        settings.initialWaterDepth = settings.model == 2 ? .25f : .35f;
        settings.sourceX = .5f;
        settings.sourceY = settings.model == 2 ? .5f : settings.model == 1 ? .75f : .12f;
        settings.sourceRadius = settings.model == 2 ? 1 : .12f;
        settings.sourceDensity = settings.model == 2 ? .2f : settings.model == 1 ? 2 : 10;
        settings.sourceVelocityX = settings.sourceVelocityY = settings.buoyancy = 0;
        settings.velocityDissipation = settings.densityDissipation = settings.coolingRate = 0;
        settings.sourceTemperature = scenario == 5 ? 0 : 2;
        settings.colorR = .1f;
        settings.colorG = .4f;
        settings.colorB = 1;
        capture->OrthoWidth = settings.model == 2 ? 1600 : 160;
        if (!TestTrue(TEXT("Model settings accepted"), runtime->SetFluid2D(settings, 100, FMatrix44f::Identity, true)) ||
            !TestTrue(TEXT("Model plays"), runtime->Play()))
        {
            break;
        }
        auto initial = TArray<FVector4f>{};
        TestTrue(TEXT("Initialized model storage"), ReadFluid2DField(runtime->State, 2, initial));
        const auto lane = settings.model == 2 ? 0 : 3;
        const auto initialMass = sum(initial, lane);
        for (auto frame = 0; frame < 120; ++frame)
        {
            runtime->Tick(1.0f / 60);
        }
        for (auto field = 0; field < 7; ++field)
        {
            auto values = TArray<FVector4f>{};
            TestTrue(TEXT("GPU field readback"), ReadFluid2DField(runtime->State, field, values));
            for (const auto& value : values)
            {
                if (!FMath::IsFinite(value.X) || !FMath::IsFinite(value.Y) || !FMath::IsFinite(value.Z) || !FMath::IsFinite(value.W))
                {
                    AddError(TEXT("Nonfinite model field."));
                    break;
                }
            }
        }
        auto dye = TArray<FVector4f>{};
        auto velocity = TArray<FVector4f>{};
        ReadFluid2DField(runtime->State, 2, dye);
        ReadFluid2DField(runtime->State, 0, velocity);
        if (settings.model == 1 || settings.model == 2)
        {
            const auto mass = sum(dye, lane);
            TestTrue(TEXT("Closed-domain water mass/source accounting"), settings.sourceEnabled
                ? mass > initialMass + .01 : FMath::Abs(mass - initialMass) < FMath::Max(.0001, initialMass * .0001));
            if (settings.model == 2)
            {
                TestEqual(TEXT("Depth numerical guard remains inactive"), sum(dye, 3), 0.0);
            }
            if (!settings.sourceEnabled)
            {
                auto maximum = 0.0f;
                for (const auto& value : velocity)
                {
                    maximum = FMath::Max(maximum, FMath::Max(FMath::Abs(value.X), FMath::Abs(value.Y)));
                }
                TestTrue(TEXT("Water remains at hydrostatic rest"), maximum < (settings.model == 2 ? .000001f : .15f));
            }
        }
        if (settings.model == 3)
        {
            TestTrue(TEXT("Fuel is present"), sum(dye, 0) > 0);
            TestTrue(TEXT("Temperature gates fuel combustion"), scenario == 5
                ? sum(dye, 2) == 0 && sum(dye, 3) == 0 : sum(dye, 1) > 0 && sum(dye, 2) > 0 && sum(dye, 3) > 0);
        }
        auto* color = runtime->GetFluidOutputTexture(liberafx::gpu_payload::GeneratedOutput::Color);
        auto* fields = runtime->GetFluidOutputTexture(liberafx::gpu_payload::GeneratedOutput::Field);
        FlushRenderingCommands();
        TestNotNull(TEXT("Borrowed straight color engine texture"), color);
        TestNotNull(TEXT("Borrowed float field engine texture"), fields);
        if (color && fields)
        {
            TestEqual(TEXT("Borrowed color aliases producer RHI allocation"), color->GetResource()->TextureRHI.GetReference(), runtime->State->FluidColorOutput->GetRHI());
            TestEqual(TEXT("Borrowed fields alias producer RHI allocation"), fields->GetResource()->TextureRHI.GetReference(), runtime->State->FluidFieldOutput->GetRHI());
        }
        const auto pixels = capturePixels();
        auto bright = 0;
        for (const auto& pixel : pixels)
        {
            if (pixel.R > 35 || pixel.G > 35 || pixel.B > 35)
            {
                ++bright;
            }
        }
        if (scenario != 5)
        {
            TestTrue(TEXT("Actual scene view extension renders dedicated fluid surface"), bright > 10);
        }
        else
        {
            TestEqual(TEXT("Cold unreacted fuel is invisible"), bright, 0);
        }
        AddInfo(FString::Printf(TEXT("Model %d scenario %d actual scene colored pixels=%d"), settings.model, scenario, bright));
        runtime->Stop();
        const auto stopped = capturePixels();
        TestFalse(TEXT("Stop removes scene renderer"), stopped.ContainsByPredicate([](const auto& pixel)
        {
            return pixel.R > 35 || pixel.G > 35 || pixel.B > 35;
        }));
    }
    runtime->Stop();
    world->DestroyWorld(false);
    if (GEngine)
    {
        GEngine->DestroyWorldContext(world);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFluid2DFieldConsumersTest,
    "Libera.GPU.Fluid2D.GeneratedFieldConsumers",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFluid2DFieldConsumersTest::RunTest(const FString& parameters)
{
    auto fixtureDirectory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidFixtures="), fixtureDirectory) || fixtureDirectory.IsEmpty())
    {
        // Opt-in like Libera.Runtime.Spawnable.Fluid2DCompilerFixtures: needs compiler-produced fixtures.
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFluidFixtures"));
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("Fluid2D field consumers require a real GPU RHI."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaFluidFieldsWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Field world"), world))
    {
        return false;
    }
    auto* actor = world->SpawnActor<AActor>();
    auto* producer = NewObject<ULiberaGpuEffectRuntime>(actor);
    auto* consumer = NewObject<ULiberaGpuEffectRuntime>(actor);
    producer->Initialize(actor);
    consumer->Initialize(actor);
    auto settings = liberafx::gpu::Fluid2DSettings{};
    settings.width = 24;
    settings.height = 40;
    settings.pressureIterations = 39;
    const auto sample = [&](const TArray<FVector4f>& values, float u, float v)
    {
        const auto x = FMath::Clamp(u * settings.width - .5f, 0.0f, float(settings.width - 1));
        const auto y = FMath::Clamp(v * settings.height - .5f, 0.0f, float(settings.height - 1));
        const auto x0 = FMath::FloorToInt(x), y0 = FMath::FloorToInt(y);
        const auto x1 = FMath::Min(x0 + 1, int32(settings.width - 1));
        const auto y1 = FMath::Min(y0 + 1, int32(settings.height - 1));
        return FMath::Lerp(FMath::Lerp(values[y0 * settings.width + x0], values[y0 * settings.width + x1], x - x0),
            FMath::Lerp(values[y1 * settings.width + x0], values[y1 * settings.width + x1], x - x0), y - y0);
    };
    for (const auto* mode : {TEXT("generated-fields"), TEXT("generated-mask")})
    {
        auto json = FString{};
        auto root = TSharedPtr<FJsonObject>{};
        if (!TestTrue(TEXT("Compiler field fixture loads"), FFileHelper::LoadFileToString(json,
            *FPaths::Combine(fixtureDirectory, FString(mode) + TEXT(".json")))) ||
            !TestTrue(TEXT("Compiler field fixture parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json), root)))
        {
            break;
        }
        const auto delivery = root->GetArrayField(TEXT("programs"))[0]->AsObject()->GetObjectField(TEXT("delivery"));
        auto bundle = FString{};
        FJsonSerializer::Serialize(delivery.ToSharedRef(), TJsonWriterFactory<>::Create(&bundle));
        auto error = FString{};
        auto* asset = ULiberaGpuEffectAsset::CreateInMemory(actor, bundle, error);
        if (!TestNotNull(*error, asset))
        {
            break;
        }
        const auto mask = FString(mode) == TEXT("generated-mask");
        TestTrue(TEXT("Producer settings"), producer->SetFluid2D(settings, 100, FMatrix44f::Identity, false));
        TestTrue(TEXT("Producer plays"), producer->Play());
        FlushRenderingCommands();
        TestTrue(TEXT("Consumer program"), consumer->SetEffect(asset));
        TestTrue(TEXT("Field binding"), consumer->BindGeneratedTexture(TEXT("generatedField"), producer,
            liberafx::gpu_payload::GeneratedOutput::Field));
        consumer->SpawnPerSecond = 1;
        TestTrue(TEXT("Consumer plays"), consumer->Play());
        const auto started = FPlatformTime::Seconds();
        for (auto frame = 0; frame < 120; ++frame)
        {
            producer->Tick(1.0f / 60);
            consumer->Tick(1.0f / 60);
        }
        // Keep the single slot stable while inspecting transformed sampling.
        consumer->SpawnPerSecond = 0;
        for (auto transformed = 0; transformed < 2; ++transformed)
        {
            const auto matrix = transformed == 0 ? FMatrix44f::Identity : FMatrix44f(FTransform(
                FQuat(FVector::UpVector, PI / 6), FVector(5, -2, 0), FVector(1.2, .8, 1)).ToMatrixWithScale().GetTransposed());
            TestTrue(TEXT("Producer presentation"), producer->SetFluidPresentation(matrix, false));
            producer->Tick(1.0f / 60);
            consumer->Tick(1.0f / 60);
            auto velocity = TArray<FVector4f>{};
            auto dye = TArray<FVector4f>{};
            TestTrue(TEXT("Velocity diagnostic"), ReadFluid2DField(producer->State, 0, velocity));
            TestTrue(TEXT("Density diagnostic"), ReadFluid2DField(producer->State, 2, dye));
            auto bytes = TArray<uint8>{};
            bytes.SetNumZeroed(FTestParticle::GpuBytes);
            auto copied = false;
            const auto state = consumer->State;
            ENQUEUE_RENDER_COMMAND(LiberaGpuFieldConsumerReadback)([state, &bytes, &copied](FRHICommandListImmediate& commands)
            {
                if (!state || !state->ParticleResources->ParticleBuffer())
                {
                    return;
                }
                FRHIGPUBufferReadback readback(TEXT("LiberaGpu.FieldConsumer"));
                FRDGBuilder graph(commands);
                const auto resourceOwner = state->ParticleResources;
                AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer()), bytes.Num());
                graph.Execute();
                if (WaitForLiberaGpuReadback(commands, readback))
                {
                    if (const auto* data = readback.Lock(bytes.Num()))
                    {
                        FMemory::Memcpy(bytes.GetData(), data, bytes.Num());
                        copied = true;
                        readback.Unlock();
                    }
                }
            });
            FlushRenderingCommands();
            if (!TestTrue(TEXT("Consumer particle readback"), copied) || velocity.Num() == 0 || dye.Num() == 0)
            {
                break;
            }
            const auto particle = FTestParticle::Read(bytes.GetData());
            const auto position = particle.PositionAge, actual = particle.VelocityLifetime;
            const auto alive = particle.SeedAlive.Y;
            const auto local = matrix.GetTransposed().Inverse().TransformPosition(FVector3f(position.X, position.Y, position.Z));
            const auto u = local.X / 100 + .5f, v = local.Y / 100 + .5f;
            if (mask)
            {
                TestEqual(TEXT("Same-frame density Alive mask"), alive != 0, sample(dye, u, v).W > .01f);
            }
            else
            {
                TestTrue(TEXT("Velocity particle is alive"), alive != 0);
                const auto field = sample(velocity, u, v);
                const auto expected = matrix.GetTransposed().TransformVector(FVector3f(field.X * 100, field.Y * 100, 0));
                const auto difference = (FVector3f(actual.X, actual.Y, actual.Z) - FVector3f(expected)).Size();
                TestTrue(TEXT("Same-frame transformed velocity matches CPU bilinear oracle"), difference < .02f);
                // Color x, y: Field Inside at the particle and 1000 m beside it. Rotation: the F-Curve table at y -30.
                auto color = FVector4f{};
                auto rotation = 0.0f;
                FMemory::Memcpy(&color, bytes.GetData() + 32, 16);
                FMemory::Memcpy(&rotation, bytes.GetData() + 56, 4);
                TestTrue(TEXT("Field Inside is true in the plane and false beside it"), color.X == 1 && color.Y == 0);
                TestTrue(TEXT("The F-Curve table gives 0.5 at the particle"), FMath::Abs(rotation - .5f) < .001f);
                AddInfo(FString::Printf(TEXT("Raw velocity transformed=%d error=%g"), transformed, difference));
            }
        }
        AddInfo(FString::Printf(TEXT("%s 24x40, 120 frames plus diagnostic reads: %.3f ms; fluid allocation=%llu bytes"),
            mode, (FPlatformTime::Seconds() - started) * 1000, uint64(settings.width) * settings.height * 144));
        consumer->Stop();
        producer->Stop();
        FlushRenderingCommands();
    }
    consumer->Stop();
    producer->Stop();
    FlushRenderingCommands();
    world->DestroyWorld(false);
    return !HasAnyErrors();
}

#include "LiberaGpuParticleSpriteTests.inl"

#endif
