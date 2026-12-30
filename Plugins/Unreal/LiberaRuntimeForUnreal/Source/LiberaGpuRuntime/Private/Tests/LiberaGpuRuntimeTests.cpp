#include "../LiberaGpuState.h"
#include "../LiberaGpuWork.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "TextureResource.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "LiberaGpuBundleRows.h"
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
    TestTrue(TEXT("Rejected reset preserves the old scope for the playback that follows"),
        liberafx::gpu::captureGeneration(runtime->State->ScopeEpoch).isCurrent());
    const auto stoppedPhysical = runtime->State->ParticleResources;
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
        frame.SpawnCount = 0; // else the same birth again: the step of 0 of a new particle, and no age
        first->Dispatch(commandList, frame);
        read(first, result[2]);
        frame.Delta = 2; // the Lifetime
        first->Dispatch(commandList, frame);
        read(first, result[3]);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Spawn and update produced a live particle"), result[0].SeedAlive.Y == 1);
    TestTrue(TEXT("GPU position changed"), FMath::IsNearlyEqual(result[0].PositionAge.X, 1.0f));
    TestEqual(TEXT("The first Update of a new particle has a step of 0 (#562)"), result[0].PositionAge.W, 0.0f);
    TestTrue(TEXT("GPU age advanced"), result[2].SeedAlive.Y == 1 && FMath::IsNearlyEqual(result[2].PositionAge.W, 0.5f));
    TestTrue(TEXT("GPU color initialized"), FMath::IsNearlyEqual(result[0].Color.X, 1.0f));
    TestTrue(TEXT("Different IR produced different GPU position"), FMath::IsNearlyEqual(result[1].PositionAge.X, 3.0f));
    TestTrue(TEXT("Lifetime killed the particle"), result[3].SeedAlive.Y == 0);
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
                LiberaGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 1, 0), 1, drawTransform));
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
        frame.SpawnCount = 0;
        frame.Delta = 3; // longer than the Lifetime
        state->Dispatch(commandList, frame);
        render(state, litPixels[2], nullptr, nullptr, FMatrix44f::Identity);
    });
    FlushRenderingCommands();
    // A sprite 1 wide in a view 2 wide and 32 pixels across: 16 x 16. Moved by 0.75 (12 pixels), 4 columns leave the view.
    TestEqual(TEXT("GPU billboard vertex/pixel pipeline produced framebuffer pixels"), litPixels[0], 16 * 16);
    TestEqual(TEXT("Connected draw Matrix rebases world-space particles and transforms the draw"), litPixels[1], 12 * 16);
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
    auto bundle = TArray<uint8>{};
    if (!FFileHelper::LoadFileToArray(bundle, *LiberaGpuFixturePath(name + TEXT(".lfxgpu"))))
    {
        error = TEXT("Missing generated canonical UE GPU fixture.");
        return nullptr;
    }
    auto asset = NewObject<ULiberaGpuEffectAsset>();
    return asset->ImportBundle(bundle, error) ? asset : nullptr;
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

// Runs one kernel over the inputs.
bool LiberaGpuEvaluateReferences(const TArray<FLiberaGpuKernelPacket>& kernels, const FString& kernelId,
    const TArray<FTestParticle>& inputs, TArray<FTestParticle>& outputs)
{
    auto kernel = kernels.FindByPredicate([&kernelId](const FLiberaGpuKernelPacket& packet) { return packet.Id == kernelId; });
    if (!kernel || inputs.IsEmpty()) return false;
    auto state = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    state->Capacity = inputs.Num();
    state->Kernels.Add(*kernel);
    state->MaximumRegisters = ComponentPacketWord(kernel->Bytes, 16);
    state->ParticleLayout = ComponentPacketWord(kernel->Bytes, 52) & 0xffffu;
    FLiberaGpuFlowStep step;
    step.Kind = kernel->bUpdate ? TEXT("Update") : TEXT("Spawn");
    step.Index = 0;
    state->Flow.Add(step);
    state->TestInitialParticles.SetNumZeroed(inputs.Num() * state->ParticleBytes());
    for (auto index = 0; index < inputs.Num(); ++index) inputs[index].Write(state->TestInitialParticles.GetData(), index, state->ParticleLayout);
    outputs.SetNum(inputs.Num());
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuReferenceReadback)([state, &outputs, &copied](FRHICommandListImmediate& commandList)
    {
        FLiberaGpuFrame frame;
        state->Dispatch(commandList, frame);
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
    if (!actor) { LiberaTestWorld::Destroy(world); return false; }
    auto runtime = NewObject<ULiberaGpuEffectRuntime>(actor);
    runtime->Initialize(actor);
    TestTrue(TEXT("Actual GPU runtime accepts the canonical default starter"), runtime->SetEffect(asset));
    TestTrue(TEXT("Actual GPU runtime starts playback"), runtime->Play());
    for (auto step = 0; step < 2; ++step) runtime->Tick(0.2f); // the first Update of a new particle has a step of 0
    auto state = runtime->State;
    if (!state)
    {
        AddError(runtime->LastError);
        runtime->Stop();
        LiberaTestWorld::Destroy(world);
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
            AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer()), state->ParticleBytes());
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback))
            {
                return;
            }
            if (auto data = readback.Lock(state->ParticleBytes()))
            {
                first = FTestParticle::Read(data, 0, state->ParticleLayout);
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
    int32 litPixels[2]{};
    ENQUEUE_RENDER_COMMAND(LiberaGpuStarterFramebuffer)([state, &litPixels](FRHICommandListImmediate& commandList)
    {
        auto render = [&commandList, state](int32& lit, float sizeScale)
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
            auto sprite = LiberaGpuDiagnosticSpriteStep(); // of particles in the rows of this program
            sprite.ParticleLayout = state->ParticleLayout;
            draw->PS.TextureFlags = 0;
            draw->PS.BillboardSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
            draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
            AddLiberaGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 128, 128), state->Capacity,
                GMaxRHIFeatureLevel, TEXT("LiberaGpu.TestStarter"),
                LiberaGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 0, 1), sizeScale, FMatrix44f::Identity, &sprite));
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
            }
            readback.Unlock();
        };
        render(litPixels[0], state->Flow.Last().SizeScale);
        render(litPixels[1], 1);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Explicit white/default Size0.1 renders visible pixels at a realistic camera distance"), litPixels[0] >= 16);
    TestTrue(TEXT("Explicit renderer sizeScale fixes the centimeter subpixel starter"), litPixels[0] > litPixels[1]);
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
    auto editedBundle = TArray<uint8>{};
    if (FFileHelper::LoadFileToArray(editedBundle, *LiberaGpuFixturePath(TEXT("white-emitter.lfxgpu"))))
    {
        if (auto* renderer = LiberaGpuBundle::Row<liberafx::blocks::GpuRendererRecord>(editedBundle)) renderer->sizeScale = 50;
        auto smallerAsset = ULiberaGpuEffectAsset::CreateInMemory(actor, editedBundle, error);
        TestTrue(TEXT("Accepted renderer edit can replace the GPU runtime effect"), smallerAsset && runtime->SetEffect(smallerAsset));
        TestTrue(TEXT("Renderer edit starts a fresh renderer snapshot"), runtime->Play() && runtime->State != state);
        TestEqual(TEXT("Effect replacement closes the old scope independently of retained physical resources"),
            consumerResources->ScopeEpoch->value(), std::uint64_t{0});
        TestTrue(TEXT("Effect replacement allocates a different scope token"),
            runtime->State && runtime->State->ScopeEpoch != consumerResources->ScopeEpoch);
        TestTrue(TEXT("Replacement owns a separate particle payload"),
            runtime->State && &runtime->State->ParticleResources.Get() != consumerResources.Get());
        if (runtime->State)
            TestEqual(TEXT("The replacement's own size scale is used"), runtime->State->Flow.Last().SizeScale, 50.f);
    }
    else AddError(TEXT("Missing starter fixture for the replacement test."));
    state.Reset();
    FlushRenderingCommands();
    TestFalse(TEXT("Replacing the effect releases the previous render state"), previousState.IsValid());
    TestTrue(TEXT("An acquired consumer retains its payload without retaining the old effect state"),
        previousResources.IsValid() && consumerResources->ParticleBuffer());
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
    auto finalState = TWeakPtr<FLiberaGpuState, ESPMode::ThreadSafe>(runtime->State);
    TestTrue(TEXT("A live renderer exists before Stop"), finalState.IsValid());
    runtime->Tick(0.1f);
    runtime->Stop();
    TestFalse(TEXT("Stop detaches the render state on the game thread"), runtime->HasRuntimeState());
    FlushRenderingCommands();
    TestFalse(TEXT("Stopped render state is released after queued rendering drains"), finalState.IsValid());
    LiberaTestWorld::Destroy(world);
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
                draw->Shader.LiberaFluid2DSurfaceModelToWorld = state->FluidDomainToHost().GetTransposed();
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
        LiberaTestWorld::Destroy(world);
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
        LiberaTestWorld::Destroy(world);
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
    translated.M[0][3] = 25; // 0.25 of the clip space, 4 of the 32 pixels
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
        FMath::IsNearlyEqual(translatedCentroidX / translatedWeight - planeCentroidX / planeAlpha, 4.0, 0.5));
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
        oddState->FluidWork.discarded > 0.1);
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
    LiberaTestWorld::Destroy(world);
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
    LiberaTestWorld::Destroy(world);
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
        // Top-down water lies in the x-z plane of the effect: y up for a camera that looks down.
        auto place = FMatrix44f::Identity;
        if (settings.model == 2) for (auto row = 0; row < 3; ++row) Swap(place.M[row][1], place.M[row][2]);
        if (!TestTrue(TEXT("Model settings accepted"), runtime->SetFluid2D(settings, 100, place, true)) ||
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
    LiberaTestWorld::Destroy(world);
    if (GEngine)
    {
        GEngine->DestroyWorldContext(world);
    }
    return !HasAnyErrors();
}

#include "LiberaGpuParticleSpriteTests.inl"

#endif
