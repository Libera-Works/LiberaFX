// #553: a write of GPU instances waits in the engine's scene until a view draws that scene, with all that it holds (the packed
// particles of a CPU sprite draw). A primitive that is removed takes its last write back, so nothing stays in a world that no view
// draws: a minimized game, a loading screen. Fixture: CpuFountain-100.lfxp (-LiberaThreadFixture=<dir>).
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "GPUSceneWriter.h"
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaTestSkip.h"
#include "MaterialDomain.h"
#include "PrimitiveSceneDesc.h"
#include "SceneInterface.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaRemovedWritesTest, "Libera.Render.RemovedWrites",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaRemovedWritesTest::RunTest(const FString&)
{
    using namespace LiberaNativeRenderRhiTests;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaThreadFixture"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU-written instances need a real RHI."));
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read CpuFountain-100.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("CpuFountain-100.lfxp")))))
        return false;
    auto package = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
    if (!TestEqual(TEXT("Accept CpuFountain-100.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto* world = CreateWorld(*this, TEXT("LiberaRemovedWritesWorld"));
    auto* cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!world || !TestNotNull(TEXT("The engine's cube"), cube)) return false;
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> primitive;
    ON_SCOPE_EXIT
    {
        primitive.Reset();
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    const auto newEffect = [&]
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package.Get();
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        return effect;
    };
    auto capture = CreateCapture(*world, FVector::ZeroVector, 600.0);
    auto pixels = TArray<FColor>{};
    const auto shown = [&]
    {
        if (!TestTrue(TEXT("Draw the world"), CapturePixels(*world, capture, pixels))) return 0;
        LiberaTestFrame::End();
        auto count = 0;
        for (const auto& pixel : pixels) count += pixel.R + pixel.G + pixel.B > 30;
        return count;
    };

    // What a write holds, without the particles: a token.
    auto* owner = newEffect();
    using FToken = TSharedPtr<int32, ESPMode::ThreadSafe>;
    using FWeakToken = TWeakPtr<int32, ESPMode::ThreadSafe>;
    const auto create = [&]
    {
        auto materials = TArray<TObjectPtr<UMaterialInterface>>{UMaterial::GetDefaultMaterial(MD_Surface)};
        primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        return primitive->CreateForCompute(*owner->GetPlay(), cube, materials, 4);
    };
    const auto write = [&]
    {
        const auto token = FToken(MakeShared<int32, ESPMode::ThreadSafe>(0));
        PRAGMA_DISABLE_DEPRECATION_WARNINGS // as FLiberaGpuCpuSprites::Write
        primitive->GetScene()->UpdatePrimitiveInstancesFromCompute(primitive->GetSceneDesc(),
            FGPUSceneWriteDelegate::CreateLambda([token](FRDGBuilder&, const FGPUSceneWriteDelegateParams&) { ++*token; }));
        PRAGMA_ENABLE_DEPRECATION_WARNINGS
        return FWeakToken(token);
    };
    const auto flushed = [](const FWeakToken& token)
    {
        FlushRenderingCommands();
        return token.IsValid();
    };
    if (!TestTrue(TEXT("Create the primitive"), create())) return false;
    const auto first = write(), second = write();
    TestTrue(TEXT("Not drawn: the last write waits"), flushed(second));
    TestFalse(TEXT("Not drawn: it took the place of the one before"), flushed(first));
    primitive.Reset();
    TestFalse(TEXT("Not drawn: a removed primitive leaves no write behind"), flushed(second));

    if (!TestTrue(TEXT("Create it again"), create())) return false;
    shown();
    const auto drawn = write();
    shown();
    TestFalse(TEXT("Drawn: the write is done"), flushed(drawn));
    const auto last = write();
    primitive.Reset(); // in the frame of its write
    shown();
    TestFalse(TEXT("Drawn: a primitive removed in the frame of its write leaves none behind"), flushed(last));

    // Effects that start and end while they are drawn, each stopped in the frame of a write.
    for (auto round = 0; round < 4; ++round)
    {
        auto* effect = newEffect();
        if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        for (auto frame = 0; frame < 40; ++frame)
        {
            StepFrame(*world, *effect, 1.0f / 60);
            if (frame % 4 == 3) shown();
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) GShaderCompilingManager->FinishAllCompilation();
        }
        const auto before = shown();
        TestTrue(*FString::Printf(TEXT("Round %d: the fountain is there (%d pixels)"), round, before), before > 0);
        StepFrame(*world, *effect, 1.0f / 60);
        effect->Stop();
        TestEqual(*FString::Printf(TEXT("Round %d: stopped, nothing is left"), round), shown(), 0);
        effect->GetOwner()->Destroy();
    }
    return !HasAnyErrors();
}
#endif
