#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "LiberaNativeRenderRhiTestSupport.h"

// Particle materials on a real RHI: named per-particle values in one batch (CPU and GPU), and a Procedural
// Material that reads the sprite flipbook (sprite-materials.md, -LiberaParticleMaterialSprite).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaParticleMaterialRealRhiTest,
    "Libera.Runtime.ParticleMaterial.RealRhi", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaParticleMaterialRealRhiTest::RunTest(const FString& testCase)
{
    using namespace LiberaNativeRenderRhiTests;
    const auto suite = FParse::Param(FCommandLine::Get(), TEXT("LiberaParticleMaterialSuite"));
    if (suite && testCase.IsEmpty())
        return RunTest(TEXT("cpu")) && RunTest(TEXT("gpu")) && RunTest(TEXT("typed")) && RunTest(TEXT("sprite"));
    // Without the suite, the given fixture directory plays its main case and then the sprite flipbook case.
    if (!suite && testCase.IsEmpty() && !FParse::Param(FCommandLine::Get(), TEXT("LiberaParticleMaterialSprite")))
        return RunTest(TEXT("main")) && RunTest(TEXT("sprite"));
    auto fixtures = FString{}, output = FString{};
    // The sprite case reads SpriteFlipbook.lfxp, written next to the CPU fixtures (ParticleMaterialTests).
    const auto sprite = testCase == TEXT("sprite") || FParse::Param(FCommandLine::Get(), TEXT("LiberaParticleMaterialSprite"));
    const auto gpuMaterial = !sprite && (suite ? testCase != TEXT("cpu") : FParse::Param(FCommandLine::Get(), TEXT("LiberaParticleMaterialGpu")));
    const auto gpuPair = suite || FParse::Param(FCommandLine::Get(), TEXT("LiberaParticleMaterialGpuPair"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaParticleMaterialFixtures="), fixtures) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaParticleMaterialOutput="), output))
    {
        AddError(TEXT("Absolute particle material fixture/output paths are required.")); return false;
    }
    if (suite)
    {
        fixtures = FPaths::Combine(fixtures, (sprite ? FString(TEXT("cpu")) : testCase) + TEXT("-fixtures"));
        output = FPaths::Combine(output, testCase);
        AddInfo(TEXT("Particle material case: ") + testCase);
    }
    for (auto particle : {false, true})
    for (auto blend : {liberafx::procedural_adapter::Blend::Alpha, liberafx::procedural_adapter::Blend::Additive})
    for (auto doubleSided : {false, true})
    {
        auto error = FString{};
        if (!TestNotNull(TEXT("Procedural material master"), LiberaProceduralMaterial::Resolve(blend, doubleSided, error, particle)))
        {
            AddError(error); return false;
        }
    }
    if (!WaitForShaderCompilation(*this, TEXT("Particle material masters"), 600.0)) return false;
    auto* world = CreateWorld(*this, TEXT("LiberaParticleMaterialVerification"));
    ON_SCOPE_EXIT { DestroyWorld(world); };
    if (!world || !GDynamicRHI) return false;
    auto* component = static_cast<ULiberaEffectComponent*>(nullptr); auto* root = static_cast<USceneComponent*>(nullptr);
    auto* actor = CreateEffectActor(*world, component, root);
    if (!actor) return false;
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Particle material fixture loads"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, sprite ? TEXT("SpriteFlipbook.lfxp") : TEXT("TwoParticles.lfxp"))))) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Particle package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    component->Package = package;
    auto capture = CreateCapture(*world, FVector::ZeroVector, 250);
    if (gpuMaterial) component->bUseSharedSimulation = false;
    capture.Actor->SetActorLocationAndRotation(FVector(-250, 0, 0), FRotator::ZeroRotator);
    if (gpuMaterial)
    {
        capture.Component->ShowFlags.SetPostProcessing(true);
        capture.Component->UnlitViewmode = ESceneCaptureUnlitViewmode::Disabled;
    }
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(capture.Actor->GetActorLocation(), capture.Actor->GetActorRotation());
    component->EffectCameraOverride = camera;
    if (!TestEqual(TEXT("Particle effect starts"), component->Play(), ELiberaRuntimeResult::Ok))
    {
        AddError(component->LastError); return false;
    }
    StepFrame(*world, *component, .1f);
    if (sprite)
    {
        // color = (current cell u, frame count * 0.25, 0.25, 1): the left cell plays for 1 s, then the right one.
        StepFrame(*world, *component, .4f);
        auto first = TArray<FColor>{};
        if (!TestTrue(TEXT("Sprite flipbook capture"), CapturePixels(*world, capture, first))) return false;
        StepFrame(*world, *component, 1.f);
        auto second = TArray<FColor>{};
        if (!TestTrue(TEXT("Sprite flipbook capture"), CapturePixels(*world, capture, second))) return false;
        SavePixels(output, TEXT("sprite-flipbook-material.png"), second);
        const auto a = first[128 * 256 + 128], b = second[128 * 256 + 128];
        AddInfo(FString::Printf(TEXT("Sprite flipbook material centre: %s then %s"), *a.ToString(), *b.ToString()));
        // The scene capture tone-maps: linear 0.25 and 0.75 come back near 194 and 241.
        TestTrue(TEXT("The material follows the flipbook cell"), a.R > 10 && b.R > a.R + 30);
        TestTrue(TEXT("Sprite Time frame count reaches the material"), a.G > 25 && FMath::Abs(int32(a.G) - int32(b.G)) <= 12);
        component->Stop();
        return !HasAnyErrors();
    }
    if (gpuMaterial)
    {
        AddInfo(FString::Printf(TEXT("GPU package time=%.3f playing=%d error=%s"), component->TimeSeconds, component->bIsPlaying, *component->LastError));
        TestEqual(TEXT("GPU package advance succeeds"), component->LastResult, ELiberaRuntimeResult::Ok);
        TArray<UObject*> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::IncludeNestedObjects);
        for (auto* object : objects)
        {
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object))
            {
                auto report = FString{};
                TestTrue(TEXT("GPU package produces live particles"), runtime->VerifyGpuSmoke(report));
                AddInfo(report);
                if (auto extension = runtime->GetSceneViewExtension())
                    capture.Component->SceneViewExtensions.Add(extension);
            }
        }
        // Scene captures opt in to view extensions; normal game viewports
        // gather these automatically. Include the package's billboard pass.
    }
    auto pixels = TArray<FColor>{};
    if (!TestTrue(TEXT("Particle framebuffer capture"), CapturePixels(*world, capture, pixels))) return false;
    SavePixels(output, TEXT("particle-material.png"), pixels);
    auto left = uint64{}, right = uint64{};
    for (auto y = 0; y < 256; ++y)
    for (auto x = 0; x < 256; ++x)
    {
        (x < 128 ? left : right) += static_cast<uint64>(FLinearColor::FromSRGBColor(pixels[y * 256 + x]).R * 65535);
    }
    AddInfo(FString::Printf(TEXT("Particle material red sums: left=%llu right=%llu"), left, right));
    if (gpuMaterial && !gpuPair)
    {
        const auto center = pixels[128 * 256 + 128].R;
        TestTrue(TEXT("GPU Custom2 reaches fragment"), center > 20 && center < 240);
    }
    else TestTrue(TEXT("Distinct named values in one batch"), FMath::Min(left, right) > 100 && FMath::Max(left, right) > FMath::Min(left, right) * 2);
    auto logical = 0, primitives = 0, batches = 0, cpuBatches = 0, live = 0, capacity = 0;
    auto bytesSubmitted = uint64{};
    component->GetNativeRenderSubmissionStats(logical, primitives, batches, cpuBatches, live, capacity, bytesSubmitted);
    if (!gpuMaterial)
    {
        TestEqual(TEXT("One CPU particle primitive"), cpuBatches, 1);
        TestEqual(TEXT("Two live particles"), live, 2);
    }
    else TestEqual(TEXT("GPU render instance exists"), component->GetGpuInstanceCount(), 1);
    component->Stop(); auto stopped = TArray<FColor>{}; CapturePixels(*world, capture, stopped);
    TestFalse(TEXT("Stop removes particle pixels"), HasAnyBrightPixels(stopped));
    return !HasAnyErrors();
}

#endif
