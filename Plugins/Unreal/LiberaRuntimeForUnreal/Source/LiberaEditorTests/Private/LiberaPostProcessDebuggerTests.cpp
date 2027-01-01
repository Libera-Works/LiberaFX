#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "LiberaScopeTestScene.h"
#include "LiberaEffectPlay.h"

#include "Camera/CameraComponent.h"
#include "Components/LiberaHostAccess.h"
#include "LiberaTestDebugger.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Render/LiberaCameraProjection.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "liberafx/engine/Renderer/LbRadialBlur.h"

#include <vector>

// #574: while the step debugger's worker has the host, the post process and the places of the radial blur stay as the last picture had them:
// a halt does not take them out of the picture. A second camera shows which answer it is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPostProcessDebuggerTest, "Libera.Runtime.Debugger.PostProcessStays",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPostProcessDebuggerTest::RunTest(const FString&)
{
    using namespace liberafx::post_process;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPostProcessFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPostProcessFixtures"));
    // Right, Up and Forward are the columns: Y, Z and X of the engine. The second camera stands 8 m to the side: the flash is full up to 5 m, and gone from 15 m on.
    const double camera[16]{0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1};
    const double aside[16]{0, 0, 1, 0, 1, 0, 0, 800, 0, 1, 0, 0, 0, 0, 0, 1};
    const auto view = LiberaDefaultHostProjection();
    const double projection[4]{view.X, view.Y, view.Z, view.W};

    const auto run = [&](const TCHAR* file, const FVector& place, auto collect)
    {
        LiberaScopeTest::FScopeScene scene(*this);
        if (!scene.Load(directory, file)) return;
        scene.Actor->SetActorLocation(place);
        auto* eye = NewObject<UCameraComponent>(scene.Actor);
        eye->SetUsingAbsoluteLocation(true);
        eye->SetUsingAbsoluteRotation(true);
        eye->RegisterComponent();
        eye->SetWorldLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
        scene.Effect->EffectCameraOverride = eye;
        scene.Register();
        if (!scene.Play()) return;
        for (auto step = 0; step < 5; ++step) scene.Step();

        const auto fromAside = collect(*scene.Effect, aside), before = collect(*scene.Effect, camera);
        TestTrue(FString::Printf(TEXT("%s: it has a post process"), file), before.Num() > 0);
        TestTrue(FString::Printf(TEXT("%s: the second camera gets another answer"), file), before != fromAside);

        TArray<uint8> bytes;
        FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file));
        auto controller = LiberaTestDebugger::FController(bytes);
        if (!TestEqual(FString::Printf(TEXT("%s: attach to the effect"), file),
                scene.Effect->AttachPackageDebugger(scene.Effect->GetPackageDebuggerGeneration(), FGuid(), 0, controller.Invitation), ELiberaRuntimeResult::Ok)
            || !TestTrue(FString::Printf(TEXT("%s: the debugger connects"), file), controller.Connect() && controller.Exchange(1)))
            return;
        scene.Effect->TickComponent(1.0f / 60, LEVELTICK_All, &scene.Effect->PrimaryComponentTick); // the worker has the step until the next tick
        TestTrue(FString::Printf(TEXT("%s: the worker has the host"), file), scene.Effect->GetPlay()->AccessHost().Result == ELiberaRuntimeResult::Busy);
        TestTrue(FString::Printf(TEXT("%s: the last answer stays"), file), collect(*scene.Effect, aside) == before);
        TestTrue(FString::Printf(TEXT("%s: and it stays again"), file), collect(*scene.Effect, camera) == before);
        scene.Effect->DetachExecutionDebugger();
        TestTrue(FString::Printf(TEXT("%s: without the debugger each camera gets its own answer again"), file), collect(*scene.Effect, aside) != before);
        scene.Effect->Stop();
        TestEqual(FString::Printf(TEXT("%s: a stopped effect has none"), file), collect(*scene.Effect, camera).Num(), 0);
    };

    // Each answer as numbers that can be compared.
    run(TEXT("post-process.lfxp"), FVector(300, 60, 40), [&](const ULiberaEffectComponent& effect, const double (&from)[16])
    {
        TArray<ModuleEntry> entries;
        TArray<float> numbers;
        const auto any = effect.GetPlay()->CollectPostProcessModules(from, projection, entries);
        TestEqual(TEXT("It says whether there is one"), any, !entries.IsEmpty());
        for (const auto& entry : entries)
        {
            numbers.Append({static_cast<float>(entry.module), static_cast<float>(entry.priority), entry.weight});
            numbers.Append(entry.values.data(), static_cast<int32>(entry.values.size()));
        }
        return numbers;
    });
    run(TEXT("radial-blur-cards.lfxp"), FVector(500, 100, 0), [&](const ULiberaEffectComponent& effect, const double (&from)[16])
    {
        std::vector<RadialBlurPoint> points;
        TArray<float> numbers;
        effect.GetPlay()->CollectRadialBlur(from, projection, points);
        for (const auto& point : points) numbers.Append({point.u, point.v, point.reach, point.strength, point.depth});
        return numbers;
    });
    return true;
}
#endif
