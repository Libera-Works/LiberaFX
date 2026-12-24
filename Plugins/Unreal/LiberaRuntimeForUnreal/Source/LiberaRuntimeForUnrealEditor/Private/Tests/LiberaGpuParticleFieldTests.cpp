#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaScopeTestScene.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHIGlobals.h"
#include "liberafx/engine/Fields/LbParticleField.h"

// Particle Field (#120, docs/design/field-kinds.md §10.6): Core reads the GPU program's particleFields entries
// (liberafx::gpu_payload, Core/tests/Gpu/GpuPayloadTests.cpp); here the grid rows map a Draw Matrix the way the CPU
// gather does. Fixture-free.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuParticleFieldReadTest, "Libera.Runtime.GpuParticleFieldRead",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuParticleFieldReadTest::RunTest(const FString &)
{
    // Grid rows: a Draw Matrix translating by (1, 2, 3) over a box at (-2, -2, -1) with 0.5 m cells.
    const double draw[16] = {1, 0, 0, 1, 0, 1, 0, 2, 0, 0, 1, 3, 0, 0, 0, 1};
    const double boxMin[3] = {-2, -2, -1};
    float rows[12];
    if (!TestTrue(TEXT("Grid rows"), liberafx::particle_field::gridFromSimulation(draw, boxMin, 0.5, rows))) return false;
    TestEqual(TEXT("Scale"), rows[0], 2.0f);
    TestEqual(TEXT("X offset"), rows[3], 6.0f);
    TestEqual(TEXT("Y offset"), rows[7], 8.0f);
    TestEqual(TEXT("Z offset"), rows[11], 8.0f);
    return true;
}

// #404 the GPU gather itself, same expectations as Unity's LiberaParticleFieldVerification and Godot's particle_field_smoke: a GPU
// and a CPU system hold the same three particles; Unreal gathers the GPU's in a compute pass and reads the grid back, Core
// gathers the CPU's. CPU particles read both at the same places (Color = force, influence): density, velocity and a custom
// attribute must agree. The owner is moved and turned: the velocity turns with it, a custom attribute does not.
// Fixtures: `CommentImageSmokeTests --world-field-fixtures <dir>` (particle-field.lfxp and particle-field.txt).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuParticleFieldValuesTest, "Libera.Runtime.GpuParticleFieldValues",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuParticleFieldValuesTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaWorldFieldFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The GPU gather needs a real RHI."));
    // "gpu <GPU Particle>", then "pair <reader of the GPU's> <reader of the CPU's>".
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read particle-field.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("particle-field.txt")))))
        return false;
    TArray<TPair<FGuid, FGuid>> pairs;
    for (const auto &line : lines)
    {
        TArray<FString> words;
        line.ParseIntoArray(words, TEXT(" "));
        auto pair = TPair<FGuid, FGuid>();
        if (words.Num() == 3 && words[0] == TEXT("pair") && FGuid::Parse(words[1], pair.Key) && FGuid::Parse(words[2], pair.Value)) pairs.Add(pair);
    }
    if (!TestEqual(TEXT("Three pairs of readers"), pairs.Num(), 3)) return false;

    auto scene = LiberaScopeTest::FScopeScene(*this);
    if (!scene.Load(directory, TEXT("particle-field.lfxp"), true)) return false;
    auto *effect = scene.Effect;
    // Effect axes = host axes, 1 host unit per metre.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    scene.Actor->SetActorTransform(FTransform(FRotator(0, 23, 0), FVector(.3, -.2, -.25)));
    scene.Register();
    if (!scene.Play()) return false;
    const auto read = [effect](const FGuid &system, uint32 index)
    {
        uint64 particle = 0;
        double x, y, z, r, g, b, a, sx, sy;
        return effect->ReadCpuParticleAt(system, index, particle, x, y, z, r, g, b, a, sx, sy) == ELiberaRuntimeResult::Ok ? FVector4(r, g, b, a) : FVector4(0, 0, 0, 0);
    };
    // The CPU's fields are there after a frame or two, the GPU's when its first grid with the particles has come back; then ten
    // frames more, for every field and all of the particles.
    auto seen = -1;
    for (auto frame = 0; frame < 120 && (seen < 0 || frame < seen + 10); ++frame)
    {
        scene.Step();
        LiberaTestFrame::EndAndWaitForGpu();
        if (seen < 0 && read(pairs[0].Key, 0).W > 0 && read(pairs[0].Value, 0).W > 0) seen = frame;
    }
    TestTrue(*FString::Printf(TEXT("The effect runs without an error: %s"), *effect->LastError), effect->LastError.IsEmpty());
    if (!TestTrue(TEXT("The GPU's grid comes back"), seen >= 0)) return false;
    for (auto field = 0; field < pairs.Num(); ++field)
        for (auto particle = 0u; particle < 2; ++particle)
        {
            const auto gpu = read(pairs[field].Key, particle), cpu = read(pairs[field].Value, particle);
            auto same = cpu.W > .01;
            for (auto lane = 0; lane < 4; ++lane) same = same && FMath::Abs(gpu[lane] - cpu[lane]) < 1e-3 * (1 + FMath::Abs(cpu[lane]));
            const auto text = FString::Printf(TEXT("Field %d, particle %u: GPU %s, CPU %s"), field, particle, *gpu.ToString(), *cpu.ToString());
            AddInfo(text);
            TestTrue(*text, same);
        }
    return !HasAnyErrors();
}
#endif
