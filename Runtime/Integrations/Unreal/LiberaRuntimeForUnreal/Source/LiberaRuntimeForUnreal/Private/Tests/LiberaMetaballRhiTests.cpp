#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "LiberaNativeRenderRhiTestSupport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMetaballRealRhiTest,
    "Libera.Runtime.Spawnable.MetaballRealRhi", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMetaballRealRhiTest::RunTest(const FString&)
{
    using namespace LiberaNativeRenderRhiTests;
    auto fixtures = FString{}, output = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMetaballFixtures="), fixtures) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaMetaballOutput="), output) || GUsingNullRHI)
    {
        AddError(TEXT("Real RHI, -LiberaMetaballFixtures and -LiberaMetaballOutput are required."));
        return false;
    }
    auto error = FString{};
    if (!LiberaProceduralMaterial::Resolve(liberafx::procedural_adapter::Blend::Alpha, true, error, false) ||
        !WaitForShaderCompilation(*this, TEXT("Metaball surface"), 600.0))
    {
        AddError(error);
        return false;
    }
    auto* world = CreateWorld(*this, TEXT("MetaballRhiWorld"));
    ON_SCOPE_EXIT { DestroyWorld(world); };
    if (!world) return false;
    const auto coverage = [](const TArray<FColor>& pixels)
    {
        auto count = 0;
        for (const auto& color : pixels) if (int32(color.R) + color.G + color.B > 30) ++count;
        return count;
    };
    for (const auto* name : { TEXT("cpu-metaball"), TEXT("gpu-metaball"), TEXT("direct-metaball") })
    {
        auto* component = static_cast<ULiberaEffectComponent*>(nullptr);
        auto* root = static_cast<USceneComponent*>(nullptr);
        auto* actor = CreateEffectActor(*world, component, root);
        if (!actor) return false;
        auto bytes = TArray<uint8>{};
        if (!FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, FString(name) + TEXT(".lfxp"))))
        {
            AddError(TEXT("Missing fixture: ") + FString(name)); return false;
        }
        auto* package = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestEqual(TEXT("Package imports"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        component->Package = package;
        component->bUseSharedSimulation = false;
        auto capture = CreateCapture(*world, FVector::ZeroVector, 300);
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->SetupAttachment(root); camera->RegisterComponent();
        camera->SetWorldLocationAndRotation(capture.Actor->GetActorLocation(), capture.Actor->GetActorRotation());
        component->EffectCameraOverride = camera;
        if (!TestEqual(TEXT("Effect starts"), component->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(component->LastError); return false;
        }
        for (auto frame = 0; frame < 45; ++frame) StepFrame(*world, *component, 1.f / 60.f);
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::IncludeNestedObjects);
        for (auto* object : objects)
        {
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object))
                if (auto extension = runtime->GetSceneViewExtension()) capture.Component->SceneViewExtensions.Add(extension);
        }
        auto first = TArray<FColor>{};
        if (!TestTrue(TEXT("Surface capture"), CapturePixels(*world, capture, first))) return false;
        SavePixels(output, *(FString(name) + TEXT(".png")), first);
        AddInfo(FString::Printf(TEXT("%s coverage=%d"), name, coverage(first)));
        TestTrue(FString(name) + TEXT(" produces visible surface pixels"), coverage(first) > 50);
        TestEqual(TEXT("No renderer error"), component->LastResult, ELiberaRuntimeResult::Ok);
        component->Stop();
        FlushRenderingCommands();
        auto stopped = TArray<FColor>{};
        if (!TestTrue(TEXT("Stopped capture"), CapturePixels(*world, capture, stopped))) return false;
        TestTrue(TEXT("Stop removes the surface"), coverage(stopped) < 10);
        component->DestroyComponent(); actor->Destroy(); capture.Actor->Destroy();
    }
    return !HasAnyErrors();
}
#endif
