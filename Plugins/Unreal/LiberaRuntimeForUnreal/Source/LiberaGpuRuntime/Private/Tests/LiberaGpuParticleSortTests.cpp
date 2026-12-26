// #168/#175 GPU per-particle sort (docs/design/particle-sort.md): every case of gpu-particle-sort.json (View depth,
// Distance, Oldest and Youngest first; dead slots, ties and a capacity that is not a power of two) goes through the
// production sort passes (AddLiberaGpuParticleSort), and the slots in draw order must equal the fixture's, which the CPU
// twin (LiberaFx.Converter.Gpu.GpuParticleSort) computed. Same cases as Godot's gpu_particle_sort_smoke.gd and Unity's
// LiberaGpuParticleSortVerification, so the three engines draw the same order.
// Fixture: CommentImageSmokeTests --gpu-particle-sort-fixture PATH; pass -LiberaGpuParticleSortFixture=<absolute PATH>.
#include "../LiberaGpuState.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderGraphUtils.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuParticleSortTest, "Libera.GPU.Compute.ParticleSort",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuParticleSortTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for this test."));
        return false;
    }
    auto source = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaGpuParticleSortFixture="), source) || FPaths::IsRelative(source))
    {
        AddError(TEXT("Supply -LiberaGpuParticleSortFixture=<absolute gpu-particle-sort.json>."));
        return false;
    }
    auto text = FString{};
    TSharedPtr<FJsonObject> fixture;
    if (!TestTrue(TEXT("Fixture loads"), FFileHelper::LoadFileToString(text, *source) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), fixture) && fixture.IsValid()))
        return false;
    const TArray<TSharedPtr<FJsonValue>>* cases = nullptr;
    if (!TestTrue(TEXT("Fixture has cases"), fixture->TryGetArrayField(TEXT("cases"), cases) && cases && cases->Num() > 0))
        return false;
    const auto numbers = [](const FJsonObject& item, const TCHAR* name)
    {
        auto values = TArray<double>{};
        for (const auto& value : item.GetArrayField(name)) values.Add(value->AsNumber());
        return values;
    };
    for (const auto& value : *cases)
    {
        const auto& item = *value->AsObject();
        const auto name = item.GetStringField(TEXT("name"));
        const auto capacity = int32(item.GetNumberField(TEXT("capacity")));
        auto step = FLiberaGpuFlowStep{};
        step.SortMode = int32(item.GetNumberField(TEXT("mode")));
        step.RenderStride = int32(item.GetNumberField(TEXT("stride")));
        step.RenderPositionSlot = int32(item.GetNumberField(TEXT("positionSlot")));
        const auto particleValues = numbers(item, TEXT("particles"));
        const auto alive = numbers(item, TEXT("alive"));
        const auto outputValues = numbers(item, TEXT("outputs"));
        const auto camera = numbers(item, TEXT("camera"));
        const auto expected = numbers(item, TEXT("expected"));
        // #226 Cells / Buckets cases carry their method and the Core plan.
        auto plan = TArray<uint32>{};
        if (item.HasTypedField<EJson::Array>(TEXT("plan")))
            for (const auto word : numbers(item, TEXT("plan"))) plan.Add(uint32(word));
        step.SortMethod = item.HasField(TEXT("method")) ? int32(item.GetNumberField(TEXT("method"))) : 0;
        // A fixture particle: Position, Age, Velocity, Lifetime, Color, Size, Rotation, Custom0; alive is a list of its own.
        auto particles = TArray<uint8>{};
        particles.SetNumZeroed(capacity * liberafx::gpu::kLbGpuParticleStrideBytes);
        for (auto slot = 0; slot < capacity; ++slot)
        {
            const auto number = [&](int32 lane) { return float(particleValues[slot * 16 + lane]); };
            auto p = liberafx::gpu::LbGpuParticleValues{};
            for (auto lane = 0; lane < 3; ++lane)
            {
                p.position[lane] = number(lane);
                p.velocity[lane] = number(4 + lane);
            }
            for (auto lane = 0; lane < 4; ++lane) p.color[lane] = number(8 + lane);
            p.age = number(3);
            p.lifetime = number(7);
            p.size[0] = number(12);
            p.size[1] = number(13);
            p.rotation = number(14);
            p.custom0 = number(15);
            p.alive = alive[slot] != 0;
            liberafx::gpu::writeGpuParticle(particles.GetData(), slot, p);
        }
        auto outputs = TArray<float>{};
        for (const auto output : outputValues) outputs.Add(float(output));
        // The Render View: columns Right, Up, Forward, Position (only Forward and Position are read).
        auto view = FMatrix44f::Identity;
        for (auto row = 0; row < 3; ++row)
        {
            view.M[row][3] = float(camera[row]);
            view.M[row][2] = float(camera[4 + row]);
        }
        auto order = TArray<uint32>{};
        auto size = uint32{};
        ENQUEUE_RENDER_COMMAND(LiberaGpuParticleSortTest)([&](FRHICommandListImmediate& commandList)
        {
            FRHIGPUBufferReadback readback(TEXT("LiberaGpu.ParticleSortReadback"));
            FRDGBuilder graph(commandList);
            const auto particleBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.SortTestParticles"), liberafx::gpu::kLbGpuParticleRowBytes,
                capacity * liberafx::gpu::kLbGpuParticleRows, particles.GetData(), particles.Num());
            const auto outputBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.SortTestOutputs"), 4, outputs.Num(),
                outputs.GetData(), outputs.Num() * 4);
            auto sorted = false;
            const auto table = AddLiberaGpuParticleSort(graph, graph.CreateSRV(particleBuffer), outputBuffer, capacity, step, view, sorted,
                plan.Num() == 528 ? plan.GetData() : nullptr);
            size = sorted ? FMath::RoundUpToPowerOfTwo(uint32(capacity)) : 0u;
            if (size == 0) return;
            AddEnqueueCopyPass(graph, &readback, table->GetParent(), size * 8);
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback)) return;
            if (const auto* data = static_cast<const uint32*>(readback.Lock(size * 8)))
            {
                for (auto rank = 0u; rank < size; ++rank)
                    if (data[rank * 2 + 1] < uint32(capacity)) order.Add(data[rank * 2 + 1]);
                readback.Unlock();
            }
        });
        FlushRenderingCommands();
        auto same = order.Num() == expected.Num();
        for (auto rank = 0; same && rank < order.Num(); ++rank) same = order[rank] == uint32(expected[rank]);
        AddInfo(FString::Printf(TEXT("%s: capacity %d, table %u, %d slots read back"), *name, capacity, size, order.Num()));
        TestTrue(*FString::Printf(TEXT("GPU sort %s matches the CPU twin"), *name), same);
    }
    return true;
}
#endif
