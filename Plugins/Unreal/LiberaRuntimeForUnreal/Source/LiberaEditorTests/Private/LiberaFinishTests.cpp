#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaFinishTestListener.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuVerification.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectHash.h"
#include "TextureResource.h"

// #290 Finish (docs/design/game-api.md §6), the same checks as Godot's finish_smoke and Unity's LiberaFinishVerification.
// Fixtures: `LiberaFx.Tests --finish-fixtures <dir>` (Tests/FinishFixtures.cs): finish.lfxp (a CPU and a GPU system at the
// root, 2 s particles, a 10 s Spawnable instance), finish-forever.lfxp (a GPU burst that never dies) and finish-auto.lfxp
// (a GPU burst of 0.5 s, End automatically when idle on); finish-delayed.lfxp is that burst behind On Start
// and a Delay of 0.5 s. Every particle writes what it reads from Finish State into its position, (side + Is Finishing, Time
// Since Finish, Progress), and its Render Graph shows white x (1 - Progress).
// finish-gpu-rockets(-auto).lfxp and finish-cpu-rockets.lfxp: 8 rockets whose deaths make 24 (GPU) or 40 (CPU) sparks each.
// finish-launch.lfxp: a launch of 0.5 s whose own end starts a flight without an end; the Signal "hit" ends that and starts
// an explosion of 0.5 s.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFinishTest, "Libera.Runtime.Finish",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaFinishTest
{
constexpr auto kLbSide = 3.0;
constexpr auto kLbImage = 128;

struct FScene
{
    FAutomationTestBase& Test;
    FString Directory;
    TMap<FString, FGuid> Ids;
    UWorld* World = nullptr;
    USceneCaptureComponent2D* View = nullptr;
    UTextureRenderTarget2D* Target = nullptr;
    UCameraComponent* Camera = nullptr;
    AActor* Actor = nullptr;
    ULiberaEffectComponent* Effect = nullptr;
    ULiberaFinishTestListener* Listener = nullptr;

    bool Load(const TCHAR* name, bool automatic = false)
    {
        TArray<uint8> bytes;
        if (!Test.TestTrue(*FString::Printf(TEXT("Read %s"), name),
                FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(Directory, FString(name) + TEXT(".lfxp"))))) return false;
        if (automatic) bytes[28] = 1; // the package of finish-auto, with particles that live forever
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!Test.TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        Actor = World->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(Actor);
        Actor->SetRootComponent(root);
        root->RegisterComponent();
        Effect = NewObject<ULiberaEffectComponent>(Actor);
        Effect->bAutoPlay = false;
        Effect->Package = package;
        Effect->EffectCameraOverride = Camera;
        Listener = NewObject<ULiberaFinishTestListener>(Actor);
        Effect->OnSignal.AddDynamic(Listener, &ULiberaFinishTestListener::Hear);
        Actor->AddInstanceComponent(Effect);
        Effect->RegisterComponent();
        return true;
    }

    bool Play(const TCHAR* name)
    {
        return Load(name) && Test.TestEqual(*FString::Printf(TEXT("Play %s: %s"), name, *Effect->LastError), Effect->Play(),
            ELiberaRuntimeResult::Ok);
    }

    void Step(int32 count = 1)
    {
        for (auto index = 0; index < count; ++index)
        {
            World->TimeSeconds += 1.0 / 60;
            Effect->TickComponent(1.0f / 60, LEVELTICK_All, &Effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60);
            World->SendAllEndOfFrameUpdates();
            View->CaptureScene(); // every frame is drawn, as in a game: what no view sees is not brought up to date
            FlushRenderingCommands();
        }
    }

    void Done()
    {
        Effect->Stop();
        Actor->Destroy();
        Effect = nullptr;
    }

    TArray<FVector> GpuParticles()
    {
        TArray<FVector> result;
        TArray<UObject*> objects;
        GetObjectsWithOuter(Actor, objects, EGetObjectsFlags::None);
        for (auto* object : objects)
        {
            auto* runtime = Cast<ULiberaGpuEffectRuntime>(object);
            if (!runtime || !runtime->HasRuntimeState()) continue;
            TArray<uint8> state;
            FString report;
            constexpr auto capacity = 256;
            if (!FLiberaGpuVerification::ReadParticles(*runtime, capacity, state, report))
            {
                Test.AddError(report);
                continue;
            }
            for (auto index = 0; index < capacity; ++index)
            {
                const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), index);
                if (particle.alive) result.Add(FVector(particle.position[0], particle.position[1], particle.position[2]));
            }
        }
        return result;
    }

    // Sparks born so far; -1 without a GPU system of 512 slots.
    int32 SparkBirths()
    {
        TArray<UObject*> objects;
        GetObjectsWithOuter(Actor, objects, EGetObjectsFlags::None);
        for (auto* object : objects)
        {
            auto* runtime = Cast<ULiberaGpuEffectRuntime>(object);
            TArray<uint32> state;
            FString report;
            if (runtime && runtime->HasRuntimeState() && runtime->GetParticleCapacity() == 512 && FLiberaGpuVerification::ReadSpawnState(*runtime, state, report))
                return int32(state[3]);
        }
        return -1;
    }

    // Every CPU and GPU particle read (finishing, time, progress).
    bool Particles(bool finishing, double time, double progress, const TCHAR* when, bool cpu = true)
    {
        const auto offset = FVector(finishing ? 1 : 0, time, progress);
        const auto gpu = GpuParticles();
        auto worst = 0.0;
        for (const auto& position : gpu) worst = FMath::Max(worst, FVector::Dist(position, FVector(kLbSide, 0, 0) + offset));
        auto count = uint32{};
        if (cpu)
        {
            Effect->GetPlay()->ReadCpuParticleCount(Ids[TEXT("finish.cpu")], count);
            for (auto index = 0u; index < count; ++index)
            {
                uint64 particle = 0;
                double x, y, z, r, g, b, a, sx, sy;
                if (Effect->GetPlay()->ReadCpuParticleAt(Ids[TEXT("finish.cpu")], index, particle, x, y, z, r, g, b, a, sx, sy) == ELiberaRuntimeResult::Ok)
                    worst = FMath::Max(worst, FVector::Dist(FVector(x, y, z), FVector(-kLbSide, 0, 0) + offset));
            }
        }
        Test.AddInfo(FString::Printf(TEXT("%s: CPU %u, GPU %d particles, worst distance from (finishing, time, progress) = %s: %f"), when,
            count, gpu.Num(), *offset.ToString(), worst));
        return Test.TestTrue(*FString::Printf(TEXT("%s: CPU and GPU particles read the same Finish State"), when),
            !gpu.IsEmpty() && (!cpu || count > 0) && worst < 1e-3);
    }

    // The brightest pixel of the left half (CPU) and of the right half (GPU).
    FVector2D Brightness()
    {
        // #493: a pass that is drawn for the first time asks for its shaders then, and shows nothing until they are there.
        for (auto round = 0; round < 4 && GShaderCompilingManager && GShaderCompilingManager->IsCompiling(); ++round)
        {
            GShaderCompilingManager->FinishAllCompilation();
            World->SendAllEndOfFrameUpdates();
            View->CaptureScene();
            FlushRenderingCommands();
        }
        TArray<FFloat16Color> pixels;
        auto result = FVector2D::ZeroVector;
        if (!Target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) || pixels.Num() != kLbImage * kLbImage) return result;
        for (auto index = 0; index < pixels.Num(); ++index)
        {
            auto& side = index % kLbImage < kLbImage / 2 ? result.X : result.Y;
            side = FMath::Max(side, double(FLinearColor(pixels[index]).R));
        }
        return result;
    }

    bool Heard(const TArray<FString>& expected, const TCHAR* what)
    {
        return Test.TestTrue(*FString::Printf(TEXT("%s: the game hears [%s], not [%s]"), what, *FString::Join(expected, TEXT(", ")),
            *FString::Join(Listener->Heard, TEXT(", "))), Listener->Heard == expected);
    }
};

// Without a time Finish waits for the GPU particles (2 s). A second one with a time shortens that, and Progress with it.
static void ValuesAndFade(FScene& scene)
{
    auto& test = scene.Test;
    if (!scene.Play(TEXT("finish"))) return;
    scene.Step(30);
    scene.Particles(false, 0, 0, TEXT("Before Finish"));
    const auto bright = scene.Brightness();
    test.TestEqual(TEXT("Finish"), scene.Effect->Finish(), ELiberaRuntimeResult::Ok);
    scene.Step(30);
    test.TestTrue(TEXT("Finish waits for the GPU particles"), scene.Effect->GetPlay()->bIsPlaying && scene.Effect->GetState() != ELiberaEffectState::Finished);
    scene.Particles(true, 0.5, 0.25, TEXT("0.5 s after Finish"));
    test.TestEqual(TEXT("A second Finish with a time"), scene.Effect->Finish(1), ELiberaRuntimeResult::Ok);
    scene.Step(12);
    scene.Particles(true, 0.7, 0.7 / 1.5, TEXT("After a second, shorter Finish"));
    const auto middle = scene.Brightness();
    scene.Step(46);
    const auto late = scene.Brightness();
    test.AddInfo(FString::Printf(TEXT("CPU / GPU sprite brightness before %s, at progress 0.47 %s, at 0.98 %s"), *bright.ToString(),
        *middle.ToString(), *late.ToString()));
    test.TestTrue(TEXT("CPU and GPU sprites fade alike by Progress"), bright.GetMin() > 0.5 && middle.X < bright.X * 0.95 &&
        middle.Y < bright.Y * 0.95 && late.GetMax() < 0.2 && FMath::Abs(middle.X - middle.Y) < 0.05 && FMath::Abs(late.X - late.Y) < 0.05);
    test.TestFalse(TEXT("The effect lives until the time runs out"), scene.Effect->GetState() == ELiberaEffectState::Finished);
    scene.Step(3);
    test.TestTrue(TEXT("The time runs out"), scene.Effect->GetState() == ELiberaEffectState::Finished);
    scene.Heard({TEXT("ownerEnded"), TEXT("finished")}, TEXT("A time that runs out"));
    scene.Done();
}

// No longest lifetime: without a time the effect ends at once, with one the particles live until then. With End
// automatically when idle on it does not play, and the error says why.
static void Forever(FScene& scene)
{
    auto& test = scene.Test;
    for (const auto seconds : {-1.0f, 0.5f})
    {
        if (!scene.Play(TEXT("finish-forever"))) return;
        scene.Step(5);
        test.TestEqual(TEXT("Finish"), scene.Effect->Finish(seconds), ELiberaRuntimeResult::Ok);
        auto frames = 0;
        for (; scene.Effect->GetState() != ELiberaEffectState::Finished && frames < 120; ++frames)
        {
            if (frames == 15) scene.Particles(true, 0.25, 0.5, TEXT("Forever, with a time"), false);
            scene.Step();
        }
        test.TestTrue(*FString::Printf(TEXT("Finish(%g) ends particles that live forever (%d frames)"), seconds, frames),
            FMath::Abs(frames - (seconds < 0 ? 0 : 30)) <= 1);
        scene.Heard({TEXT("finished")}, TEXT("Forever"));
        scene.Done();
    }
    if (!scene.Load(TEXT("finish-forever"), true)) return;
    test.TestEqual(TEXT("End automatically when idle needs a longest lifetime"), scene.Effect->Play(), ELiberaRuntimeResult::UnsupportedBinary);
    test.TestTrue(*FString::Printf(TEXT("The refusal is actionable: %s"), *scene.Effect->LastError),
        scene.Effect->LastError.Contains(TEXT("no known longest lifetime")));
    scene.Done();
}

// End automatically when idle plays with GPU particles at the root, waits for them and sets Finish State.
static void Automatic(FScene& scene)
{
    auto& test = scene.Test;
    if (!scene.Play(TEXT("finish-auto"))) return;
    auto frames = 0;
    for (; scene.Effect->GetState() != ELiberaEffectState::Finished && frames < 120; ++frames)
    {
        if (frames == 20)
        {
            const auto particles = scene.GpuParticles();
            test.TestTrue(TEXT("The GPU particles live and read Finish State while the effect ends by itself"), particles.Num() == 16 &&
                particles[0].X > kLbSide + 0.5 && particles[0].Y > 0.2 && particles[0].Z > 0.4);
        }
        scene.Step();
    }
    test.TestTrue(*FString::Printf(TEXT("The automatic end waits for 0.5 s particles (%d frames)"), frames), frames >= 30 && frames <= 33);
    scene.Heard({TEXT("finished")}, TEXT("The automatic end"));
    scene.Done();
}

// A Delay at the root holds the effect: the burst after it is drawn, and the effect ends with its last particle.
static void Delayed(FScene& scene)
{
    auto& test = scene.Test;
    if (!scene.Play(TEXT("finish-delayed"))) return;
    auto frames = 0;
    auto before = -1;
    auto burst = 0;
    auto drawn = 0.0;
    for (; scene.Effect->GetState() != ELiberaEffectState::Finished && frames < 180; ++frames)
    {
        if (frames == 25) before = scene.GpuParticles().Num();
        if (frames == 36)
        {
            burst = scene.GpuParticles().Num();
            drawn = scene.Brightness().Y;
        }
        scene.Step();
    }
    test.TestTrue(*FString::Printf(TEXT("The GPU burst behind a Delay is born and drawn: %d particles before it, %d after it, brightness %f"),
        before, burst, drawn), before == 0 && burst == 16 && drawn > 0.3);
    test.TestTrue(*FString::Printf(TEXT("The effect ends with the last particle (%d frames)"), frames), frames >= 60 && frames <= 64);
    scene.Heard({TEXT("finished")}, TEXT("The delayed burst"));
    scene.Done();
}

// After Finish no spark is born from the next step on, counted on the GPU or on the CPU; the effect that ends by itself
// still bursts. GPU rockets die every third step from 0.3 s on, so one of three steps in a row has deaths waiting.
static void Rockets(FScene& scene)
{
    auto& test = scene.Test;
    for (const auto at : {10, 26, 27, 28})
    {
        if (!scene.Play(TEXT("finish-gpu-rockets"))) return;
        scene.Step(at);
        const auto before = scene.SparkBirths();
        scene.Effect->Finish();
        scene.Step(40);
        const auto after = scene.SparkBirths();
        test.TestTrue(*FString::Printf(TEXT("GPU rockets in the air at Finish do not burst: after step %d %d sparks were born, 40 steps later %d"),
            at, before, after), before == after && (before == 0) == (at == 10) && before >= 0 && before < 192 && scene.Effect->GetState() != ELiberaEffectState::Finished);
        scene.Done();
    }
    if (!scene.Play(TEXT("finish-gpu-rockets-auto"))) return;
    auto births = 0;
    auto frames = 0;
    for (; scene.Effect->GetState() != ELiberaEffectState::Finished && frames < 400; ++frames)
    {
        if (frames == 60) births = scene.SparkBirths();
        scene.Step();
    }
    test.TestTrue(*FString::Printf(TEXT("An effect that ends by itself still bursts, and waits for the sparks: %d born, %d frames"), births, frames),
        births == 192 && frames >= 242 && frames <= 246);
    scene.Done();
    for (const auto finishing : {false, true})
    {
        if (!scene.Play(TEXT("finish-cpu-rockets"))) return;
        scene.Step(20);
        if (finishing) scene.Effect->Finish();
        auto sparks = uint32{};
        for (auto frame = 0; frame < 20; ++frame)
        {
            scene.Step();
            auto now = uint32{};
            if (scene.Effect->GetState() != ELiberaEffectState::Finished && scene.Effect->GetPlay()->ReadCpuParticleCount(scene.Ids[TEXT("finish-cpu-rockets.sparks")], now) == ELiberaRuntimeResult::Ok)
                sparks = FMath::Max(sparks, now);
        }
        test.TestTrue(*FString::Printf(TEXT("CPU rockets burst, and not after Finish: Finish called %d, %u sparks"), finishing, sparks),
            sparks == (finishing ? 0u : 320u));
        scene.Done();
    }
}

// End automatically when idle: the launch's own end starts the flight, the game's Signal ends that, and the effect is over
// with the explosion. It neither ends nor refuses the Signal before.
static void Launch(FScene& scene)
{
    auto& test = scene.Test;
    if (!scene.Play(TEXT("finish-launch"))) return;
    scene.Step(90);
    test.TestTrue(TEXT("The flight goes on until the Signal"), scene.Effect->GetPlay()->bIsPlaying && scene.Effect->GetState() != ELiberaEffectState::Finished);
    scene.Heard({}, TEXT("The flight"));
    test.TestEqual(TEXT("The effect takes the game's Signal"), scene.Effect->SendSignal(TEXT("hit")), ELiberaRuntimeResult::Ok);
    auto frames = 0;
    for (; scene.Effect->GetState() != ELiberaEffectState::Finished && frames < 120; ++frames) scene.Step();
    test.TestTrue(*FString::Printf(TEXT("The explosion plays, then the effect ends (%d frames)"), frames), frames >= 29 && frames <= 32);
    scene.Heard({TEXT("finished")}, TEXT("The launched loop"));
    scene.Done();
}

// The same effect ended by Finish(0), by Stop, and by Stop while it finishes.
static void FinishAndStop(FScene& scene)
{
    if (!scene.Play(TEXT("finish"))) return;
    scene.Step(5);
    scene.Effect->Finish(0);
    scene.Step();
    scene.Test.TestTrue(TEXT("Finish(0) finishes the effect"), scene.Effect->GetState() == ELiberaEffectState::Finished);
    scene.Heard({TEXT("ownerEnded"), TEXT("finished")}, TEXT("Finish(0)"));
    scene.Done();
    if (!scene.Play(TEXT("finish"))) return;
    scene.Step(5);
    scene.Effect->Stop();
    scene.Step();
    scene.Heard({}, TEXT("Stop"));
    scene.Done();
    if (!scene.Play(TEXT("finish"))) return;
    scene.Step(5);
    scene.Effect->Finish(1);
    scene.Step(5);
    scene.Effect->Stop();
    scene.Step();
    scene.Heard({TEXT("ownerEnded")}, TEXT("Stop during a Finish"));
    scene.Done();
}
} // namespace LiberaFinishTest

bool FLiberaFinishTest::RunTest(const FString&)
{
    auto scene = LiberaFinishTest::FScene{*this};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFinishFixtures="), scene.Directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFinishFixtures"));
    if (GUsingNullRHI)
    {
        AddError(TEXT("Finish waits for GPU particles: a real GPU is required."));
        return false;
    }
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read finish.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(scene.Directory, TEXT("finish.txt")))))
        return false;
    for (const auto& line : lines)
    {
        FString role, id;
        FGuid guid;
        if (line.Split(TEXT(" "), &role, &id) && FGuid::Parse(id.TrimStartAndEnd(), guid)) scene.Ids.Add(role, guid);
    }
    if (!TestTrue(TEXT("finish.txt names the CPU system"), scene.Ids.Contains(TEXT("finish.cpu")))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    scene.World = world;
    // Effect space is x right, y up, z away from the viewer; the host looks along its X.
    const auto eye = FVector(-1000, 0, 0);
    auto* cameraActor = world->SpawnActor<AActor>();
    scene.Camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(scene.Camera);
    scene.Camera->RegisterComponent();
    scene.Camera->SetWorldLocationAndRotation(eye, FRotator::ZeroRotator);
    auto* capture = world->SpawnActor<ASceneCapture2D>(eye, FRotator::ZeroRotator);
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(LiberaFinishTest::kLbImage, LiberaFinishTest::kLbImage, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->FOVAngle = 60;
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetEyeAdaptation(false);
    view->ShowFlags.SetMotionBlur(false);
    view->ShowFlags.SetBloom(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    scene.View = view;
    scene.Target = target;
    LiberaFinishTest::ValuesAndFade(scene);
    LiberaFinishTest::Forever(scene);
    LiberaFinishTest::Automatic(scene);
    LiberaFinishTest::Delayed(scene);
    LiberaFinishTest::Rockets(scene);
    LiberaFinishTest::Launch(scene);
    LiberaFinishTest::FinishAndStop(scene);
    LiberaTestWorld::Destroy(world);
    GEngine->DestroyWorldContext(world);
    return !HasAnyErrors();
}
#endif
