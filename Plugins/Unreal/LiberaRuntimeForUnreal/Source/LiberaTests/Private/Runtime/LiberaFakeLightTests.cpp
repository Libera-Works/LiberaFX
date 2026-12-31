#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CanvasTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineModule.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "LegacyScreenPercentageDriver.h"
#include "LiberaEffectComponent.h"
#include "LiberaFakeLights.h"
#include "LiberaQualityLibrary.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestRenderer.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderGraphResources.h"
#include "RendererInterface.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "SceneManagement.h"
#include "UObject/Package.h"

#include <atomic>
#include <limits>

// #150 the fake lights (lights-fake.lfxp, Tests/LightsFixture.cs), the same scene and numbers as Unity's LiberaFakeLightsVerification and
// Godot's fake_lights_smoke: five white particles 1 m apart along x, each a light of brightness 2 and radius 3 m, 1 m above a floor
// of one colour. Every 16th pixel of the floor is compared with the formula of docs/design/light-renderer.md (sections 3 and 7.2), from above
// without perspective and at a slant with it, for each size of the sum, inside a light, with a near plane that cuts one, under another pre-exposure
// and in split screen. A view that sees no light has no pass. With the Forward renderer also with MSAA, where the edge of a lit
// bar must be as smooth as without the light. The same lights from GPU particles (lights-gpu-fake.lfxp), alone and with those of the CPU, and two effects with
// different units in one view.
// Then engine lights (lights.lfxp, lights-gpu.lfxp) on a matte floor. -LiberaVisualCheckFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFakeLightTest, "Libera.Runtime.FakeLights",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaFakeLightTest
{
constexpr int32 Size = 512;
constexpr double Metre = 100;

struct FLook
{
    FVector From, To, Up;
    double Near = 5;
    double OrthoHalf = 0; // 0: perspective
    static constexpr double HalfAngle = UE_DOUBLE_PI * 75 / 360;

    FMatrix Turn() const // world directions -> x right, y up, z forward
    {
        const auto forward = (To - From).GetSafeNormal();
        const auto right = FVector::CrossProduct(Up, forward).GetSafeNormal();
        const auto up = FVector::CrossProduct(forward, right);
        return FMatrix(FPlane(right.X, up.X, forward.X, 0), FPlane(right.Y, up.Y, forward.Y, 0), FPlane(right.Z, up.Z, forward.Z, 0), FPlane(0, 0, 0, 1));
    }
    FMatrix Projection() const
    {
        return OrthoHalf > 0 ? FMatrix(FReversedZOrthoMatrix(OrthoHalf, OrthoHalf, 1.0 / 20000, 0))
            : FMatrix(FReversedZPerspectiveMatrix(HalfAngle, HalfAngle, 1, 1, Near, Near));
    }
    // The ray through the middle of a pixel, y downwards.
    void Ray(int32 x, int32 y, FVector& start, FVector& direction) const
    {
        const auto across = (x + .5) / Size * 2 - 1, high = 1 - (y + .5) / Size * 2;
        const auto turn = Turn();
        const auto right = turn.GetColumn(0), up = turn.GetColumn(1), forward = turn.GetColumn(2);
        const auto wide = OrthoHalf > 0 ? OrthoHalf : FMath::Tan(HalfAngle);
        const auto aside = right * across * wide + up * high * wide;
        start = OrthoHalf > 0 ? From + aside : From;
        direction = OrthoHalf > 0 ? forward : (forward + aside).GetSafeNormal();
    }
};

UMaterial* Unlit(const FLinearColor& colour)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage());
    material->SetShadingModel(MSM_Unlit);
    auto* light = NewObject<UMaterialExpressionConstant3Vector>(material);
    light->Constant = colour;
    light->Material = material;
    material->GetExpressionCollection().AddExpression(light);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, light);
    material->PostEditChange();
    return material;
}

// Matte, without shine: the engine's own lights light it. Roughness 0: a rough surface gets another diffuse formula from Unreal,
// which depends on the view (at a slant 0.77 to 1.42 of the plain one).
UMaterial* Matte(const FLinearColor& colour)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage());
    const auto constant = [material](const FLinearColor& value)
    {
        auto* made = NewObject<UMaterialExpressionConstant3Vector>(material);
        made->Constant = value;
        made->Material = material;
        material->GetExpressionCollection().AddExpression(made);
        return made;
    };
    material->GetEditorOnlyData()->BaseColor.Connect(0, constant(colour));
    material->GetEditorOnlyData()->Specular.Connect(1, constant(FLinearColor::Black));
    material->GetEditorOnlyData()->Roughness.Connect(1, constant(FLinearColor::Black));
    material->PostEditChange();
    return material;
}

UStaticMeshComponent* Box(UWorld& world, const FVector& centre, const FRotator& turn, const FVector& metres, const FLinearColor& colour)
{
    auto* actor = world.SpawnActor<AActor>();
    auto* cube = NewObject<UStaticMeshComponent>(actor);
    actor->SetRootComponent(cube);
    cube->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))); // 1 m
    cube->SetMaterial(0, Unlit(colour));
    cube->RegisterComponent();
    cube->SetWorldLocationAndRotation(centre, turn);
    cube->SetWorldScale3D(metres);
    return cube;
}

// What a scene colour of 11, 11 and 10 bits (PF_FloatR11G11B10, Mobile's usual one) can lose of a value: its floats have 6, 6 and 5 bits
// behind the leading one, so one step is 1/64 or 1/32 of the power of two at or below the value. 0 for every other format.
double FormatStep(EPixelFormat format, double value, int32 channel)
{
    return format == PF_FloatR11G11B10 && value > 0 ? FMath::Pow(2., FMath::FloorToDouble(FMath::Log2(value))) / (channel == 2 ? 32 : 64) : 0;
}

struct FLamp
{
    FVector At;
    double Metre = LiberaFakeLightTest::Metre; // Unreal units in a metre of its effect
};

// Core's falloff and the wrap of a quarter, in metres of the effect; 0 on a surface that the light does not reach.
double LightAt(const FLamp& light, const FVector& place, const FVector& normal)
{
    const auto way = (light.At - place) / light.Metre;
    const auto d = way.Size();
    if (d >= 3) return 0;
    const auto edge = 1 - FMath::Pow(d / 3, 4);
    const auto least = FMath::Max(d, .2);
    return edge * edge / (least * least) * FMath::Clamp((FVector::DotProduct(way, normal) / d + .25) / 1.25, 0., 1.);
}
}

bool FLiberaFakeLightTest::RunTest(const FString&)
{
    using namespace LiberaFakeLightTest;
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The views need a GPU."));
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVisualCheckFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVisualCheckFixtures"));
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    const auto was = ULiberaQualityLibrary::GetFakeLightResolution();
    ON_SCOPE_EXIT
    {
        ULiberaQualityLibrary::SetFakeLightResolution(was);
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };

    auto* target = NewObject<UTextureRenderTarget2D>();
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(2 * Size, Size, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    FSceneViewStateReference states[2];
    for (auto& state : states) state.Allocate(world->GetFeatureLevel());
    auto smoothEdges = false; // MSAA in the Forward renderer
    std::atomic<int32> sceneFormat{PF_Unknown}, sceneSamples{0}; // of the picture that the lights are added to, as the renderer gives it
    const auto looksAtPicture = GetRendererModule().RegisterPostOpaqueRenderDelegate(FPostOpaqueRenderDelegate::CreateLambda([&](FPostOpaqueRenderParameters& scene)
    {
        if (!scene.ColorTexture) return;
        sceneFormat = scene.ColorTexture->Desc.Format;
        sceneSamples = scene.ColorTexture->Desc.NumSamples;
    }));
    ON_SCOPE_EXIT
    {
        FlushRenderingCommands();
        GetRendererModule().RemovePostOpaqueRenderDelegate(looksAtPicture);
    };

    // One frame of one family: one view, or two side by side. The light of the scene, before any exposure.
    const auto draw = [&](const FString& name, TArrayView<const FLook> looks)
    {
        world->SendAllEndOfFrameUpdates();
        TArray<FFloat16Color> all;
        for (auto take = 0; take < 2; ++take) // the first take asks for the shaders
        {
            auto* resource = target->GameThread_GetRenderTargetResource();
            auto flags = FEngineShowFlags(ESFIM_Game);
            flags.SetPostProcessing(false);
            flags.SetAtmosphere(false);
            flags.SetFog(false);
            flags.SetMotionBlur(false);
            flags.SetTemporalAA(false);
            flags.SetAntiAliasing(smoothEdges);
            FSceneViewFamilyContext family(FSceneViewFamily::ConstructionValues(resource, world->Scene, flags).SetTime(FGameTime::GetTimeSinceAppStart()));
            family.SceneCaptureSource = SCS_SceneColorHDRNoAlpha;
            family.ViewExtensions = GEngine->ViewExtensions->GatherActiveExtensions(FSceneViewExtensionContext(world->Scene));
            for (auto& extension : family.ViewExtensions) extension->SetupViewFamily(family);
            for (auto index = 0; index < looks.Num(); ++index)
            {
                FSceneViewInitOptions options;
                options.ViewFamily = &family;
                options.SetViewRectangle(FIntRect(index * Size, 0, (index + 1) * Size, Size));
                options.ViewOrigin = looks[index].From;
                options.ViewRotationMatrix = looks[index].Turn();
                options.ProjectionMatrix = looks[index].Projection();
                options.BackgroundColor = FLinearColor::Black;
                options.SceneViewStateInterface = states[index].GetReference();
                auto* view = new FSceneView(options);
                family.Views.Add(view);
                view->StartFinalPostprocessSettings(looks[index].From);
                view->EndFinalPostprocessSettings(options);
                for (auto& extension : family.ViewExtensions) extension->SetupView(family, *view);
            }
            family.EngineShowFlags.ScreenPercentage = false;
            family.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(family, 1.0f));
            FCanvas canvas(resource, nullptr, world, world->GetFeatureLevel());
            canvas.Clear(FLinearColor::Black);
            GetRendererModule().BeginRenderingViewFamily(&canvas, &family);
            canvas.Flush_GameThread();
            FlushRenderingCommands();
            if (take == 0 && GShaderCompilingManager)
            {
                GShaderCompilingManager->FinishAllCompilation();
                GShaderCompilingManager->ProcessAsyncResults(false, true);
            }
            if (take == 1) resource->ReadFloat16Pixels(all);
        }
        LiberaTestCapture::Save(TEXT("fake-lights-") + name.Replace(TEXT(" "), TEXT("-")).Replace(TEXT(","), TEXT("")), target, all);
        TArray<TArray<FLinearColor>> pictures;
        for (auto index = 0; index < looks.Num() && all.Num() == 2 * Size * Size; ++index)
        {
            auto& picture = pictures.AddDefaulted_GetRef();
            picture.Reserve(Size * Size);
            for (auto y = 0; y < Size; ++y)
                for (auto x = 0; x < Size; ++x) picture.Add(all[y * 2 * Size + index * Size + x].GetFloats());
        }
        return pictures;
    };
    // passes: of one frame, of all views; a frame is drawn twice.
    const auto counted = [&](const FString& name, TArrayView<const FLook> looks, int32 passes)
    {
        FlushRenderingCommands();
        const auto before = LiberaFakeLights::DrawnPasses();
        auto pictures = draw(name, looks);
        TestEqual(name + TEXT(": passes"), static_cast<int32>(LiberaFakeLights::DrawnPasses() - before), 2 * passes);
        return pictures;
    };

    AActor* actor = nullptr;
    USceneComponent* root = nullptr;
    ULiberaEffectComponent* effect = nullptr;
    const auto run = [&](int32 frames)
    {
        for (auto frame = 0; frame < frames; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            LiberaTestFrame::EndAndWaitForGpu();
        }
    };
    const auto play = [&](const TCHAR* file, double units = Metre, const FVector& place = FVector::ZeroVector)
    {
        TArray<uint8> bytes;
        if (!TestTrue(FString::Printf(TEXT("Read %s"), file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file)))) return false;
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(*FString::Printf(TEXT("Accept %s"), file), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        actor = world->SpawnActor<AActor>();
        root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        root->SetWorldLocation(place);
        effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = asset;
        effect->HostUnitsPerMetre = units;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto played = effect->Play();
        if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), file, *effect->LastError), played, ELiberaRuntimeResult::Ok)) return false;
        run(6);
        auto statistics = FLiberaEffectStatistics{};
        TestTrue(FString::Printf(TEXT("%s: statistics"), file), effect->GetStatistics(statistics));
        return TestEqual(*FString::Printf(TEXT("%s: missing renderers"), file), statistics.MissingRenderers.Num(), 0);
    };
    const auto end = [&]
    {
        effect->Stop();
        actor->Destroy();
        LiberaTestFrame::EndAndWaitForGpu();
    };
    if (!play(TEXT("lights-fake.lfxp"))) return false;

    // The first effect's own space, x right, y up in metres; the later effects may stand elsewhere.
    const auto own = [&](double x, double y, double z) { return effect->EffectLocationToWorld(FVector(x, y, z)); };
    const auto zero = own(0, 0, 0), alongX = own(1, 0, 0) - zero, alongY = own(0, 1, 0) - zero, alongZ = own(0, 0, 1) - zero;
    const auto at = [=](double x, double y, double z) { return zero + alongX * x + alongY * y + alongZ * z; };
    const auto up = (at(0, 1, 0) - at(0, 0, 0)).GetSafeNormal();
    const auto ahead = (at(0, 0, 1) - at(0, 0, 0)).GetSafeNormal();
    const auto turned = FRotationMatrix::MakeFromXZ(at(1, 0, 0) - at(0, 0, 0), up).Rotator();
    FVector lights[5];
    TArray<FLamp> lamps;
    for (auto index = 0; index < 5; ++index)
    {
        lights[index] = at(index - 3, 0, 0);
        lamps.Add({lights[index]});
    }
    const auto grey = FLinearColor(.315f, .28f, .245f);
    auto* floor = Box(*world, at(0, -1.05, 0), turned, FVector(40, 40, .1), grey);

    const auto above = FLook{at(0, 10, 0), at(0, -1, 0), ahead, 5, 5 * Metre};
    const auto slant = FLook{at(1, 3, 5), at(-1, -1, 0), up};
    const FLook both[]{above, slant};
    const auto show = [&](bool shown)
    {
        root->SetVisibility(shown);
        run(1);
    };
    auto effects = 1; // that light the floor at once
    // Every 16th pixel that shows the floor, against the formula.
    const auto lit = [&](const TArray<FLinearColor>& seen, const TArray<FLinearColor>& dark, const FLook& look, const FString& name)
    {
        auto worst = 0., strongest = 0.;
        auto where = FString{};
        for (auto y = 8; y < Size; y += 16)
            for (auto x = 8; x < Size; x += 16)
            {
                FVector start, direction;
                look.Ray(x, y, start, direction);
                const auto down = FVector::DotProduct(direction, up);
                if (down > -.05) continue;
                const auto place = start + direction * (FVector::DotProduct(at(0, -1, 0) - start, up) / down);
                if ((place - at(0, -1, 0)).Size() > 19 * Metre) continue;
                const auto before = dark[y * Size + x], after = seen[y * Size + x];
                auto arrives = 0.;
                for (const auto& light : lamps) arrives += 2 * effects * LightAt(light, place, up);
                const auto top = FMath::Max3(before.R, before.G, before.B); // GetMax takes the alpha too
                const auto weight = .4 / (top + .004) * (.2 + .8 * top / (top + .006)) * arrives;
                for (auto channel = 0; channel < 3; ++channel)
                {
                    const auto expected = before.Component(channel) + (before.Component(channel) + .004) * weight;
                    strongest = FMath::Max(strongest, expected);
                    const auto off = FMath::Abs(after.Component(channel) - expected) - .02 * expected - FormatStep(static_cast<EPixelFormat>(sceneFormat.load()), expected, channel);
                    if (off <= worst) continue;
                    worst = off;
                    where = FString::Printf(TEXT("%d, %d: %s, expected %.4f in channel %d, before %s"), x, y, *after.ToString(), expected, channel, *before.ToString());
                }
            }
        AddInfo(FString::Printf(TEXT("%s: brightest %.3f, worst %.4f; scene colour %s, %d samples"), *name, strongest, worst, GetPixelFormatString(static_cast<EPixelFormat>(sceneFormat.load())), sceneSamples.load()));
        TestTrue(name + TEXT(": the light is bright enough to compare"), strongest > .4);
        TestTrue(FString::Printf(TEXT("%s: the floor is %.4f off at %s"), *name, worst, *where), worst < .01);
    };
    const auto compare = [&](const FString& name, TArrayView<const FLook> looks, int32 passesPerView)
    {
        show(false);
        const auto dark = counted(name + TEXT(" dark"), looks, 0);
        show(true);
        const auto seen = counted(name, looks, passesPerView * looks.Num());
        if (!TestEqual(name + TEXT(": pictures"), dark.Num() + seen.Num(), 2 * looks.Num())) return;
        for (auto index = 0; index < looks.Num(); ++index)
            lit(seen[index], dark[index], looks[index], looks.Num() > 1 ? FString::Printf(TEXT("%s, view %d"), *name, index) : name);
    };

    TestEqual(TEXT("Automatic is the default"), was, 0.0);
    constexpr auto kPasses = 4;
    compare(TEXT("from above"), MakeArrayView(&above, 1), kPasses);
    for (const auto& [wanted, used] : {TPair<double, double>(0., 1.), {1., 1.}, {.5, .5}, {.33, 1. / 3}, {.25, .25}})
    {
        ULiberaQualityLibrary::SetFakeLightResolution(wanted);
        compare(FString::Printf(TEXT("split screen, resolution %.2f"), wanted), both, kPasses);
        for (auto& state : states)
            if (wanted != 0) TestEqual(TEXT("The resolution of the sum"), LiberaFakeLights::UsedResolution(state.GetReference()->GetViewKey()), used, .001);
    }
    for (const auto wrong : {-1., std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
        ULiberaQualityLibrary::SetFakeLightResolution(wrong);
    TestEqual(TEXT("A wrong resolution changes nothing"), ULiberaQualityLibrary::GetFakeLightResolution(), .25);
    ULiberaQualityLibrary::SetFakeLightResolution(0);

    const FLook away[]{above, FLook{at(0, 0, 20), at(0, 0, 40), up}};
    counted(TEXT("one view looks away"), away, kPasses);
    TestEqual(TEXT("A view that looks away has no sum"), LiberaFakeLights::UsedResolution(states[1].GetReference()->GetViewKey()), 0.0);

    // The lights stand at x -3 to 1, y 0 and reach 3 m.
    for (const auto& [name, from, nearPlane] : {TTuple<const TCHAR*, FVector, double>(TEXT("outside"), at(-1, 2, 7), 5.),
        {TEXT("at the border of the middle light"), at(-1, .5, FMath::Sqrt(8.75)), 5.}, {TEXT("inside"), at(-1, .6, 1.2), 5.},
        {TEXT("in a light"), at(-1, .3, .1), 5.}, {TEXT("cut by the near plane"), at(-1, 1, 3.5), 150.},
        {TEXT("inside, cut by the near plane"), at(-1, 1.5, 1), 150.}})
    {
        const auto look = FLook{from, at(-.7, -1, -1), up, nearPlane};
        compare(name, MakeArrayView(&look, 1), kPasses);
    }

    if (auto* exposure = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.PreExposureOverride")))
    {
        const auto kept = exposure->GetFloat();
        exposure->Set(6.0f, ECVF_SetByCode);
        compare(TEXT("another pre-exposure"), both, kPasses);
        exposure->Set(kept, ECVF_SetByCode);
    }

    if (LiberaTestRenderer::Wanted() == TEXT("forward"))
    {
        auto* method = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
        auto* count = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MSAACount"));
        if (!TestTrue(TEXT("The MSAA variables"), method && count)) return false;
        const auto keptMethod = method->GetInt(), keptCount = count->GetInt();
        method->Set(3, ECVF_SetByCode);
        count->Set(4, ECVF_SetByCode);
        smoothEdges = true;
        // The renderer's depth cannot be read then: the card gives engine lights, and its fake ones again afterwards.
        AddExpectedMessage(TEXT("fake lights are engine lights here"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
        auto* unlit = floor->GetMaterial(0);
        floor->SetMaterial(0, Matte(grey));
        show(false);
        const auto dark = counted(TEXT("MSAA dark"), MakeArrayView(&slant, 1), 0);
        show(true);
        const auto seen = counted(TEXT("MSAA, engine lights"), MakeArrayView(&slant, 1), 0);
        TestEqual(TEXT("MSAA: samples of the scene colour"), sceneSamples.load(), 4);
        if (dark.Num() == 1 && seen.Num() == 1)
        {
            auto brighter = 0.f;
            for (auto index = 0; index < seen[0].Num(); ++index) brighter = FMath::Max(brighter, seen[0][index].G - dark[0][index].G);
            AddInfo(FString::Printf(TEXT("MSAA 4: engine lights are at most %.3f brighter"), brighter));
            TestTrue(TEXT("MSAA: the engine lights light the floor"), brighter > .2f);
        }
        floor->SetMaterial(0, unlit);
        smoothEdges = false;
        method->Set(keptMethod, ECVF_SetByCode);
        count->Set(keptCount, ECVF_SetByCode);
        run(1);
        compare(TEXT("MSAA is off again"), both, kPasses);
    }

    // GPU particles: two compute passes more in each view, which draw behind the lights of the CPU. In Mobile they do not play, and the log says so.
    const auto gpuPlays = LiberaTestRenderer::GpuParts();
    if (!gpuPlays) AddExpectedMessage(TEXT("its GPU particles do not play"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
    floor->SetVisibility(true);
    auto* cpuActor = actor;
    auto* cpuRoot = root;
    auto* cpuEffect = effect;
    show(false);
    const auto none = counted(TEXT("no light"), both, 0);
    if (!play(TEXT("lights-gpu-fake.lfxp"))) return false;
    constexpr auto kGpuPasses = kPasses + 2;
    if (gpuPlays) compare(TEXT("GPU particles"), both, kGpuPasses);
    counted(TEXT("GPU particles, one view looks away"), away, gpuPlays ? kGpuPasses : 0);
    cpuRoot->SetVisibility(true);
    cpuEffect->TickComponent(1.0f / 60, LEVELTICK_All, &cpuEffect->PrimaryComponentTick);
    run(1);
    effects = gpuPlays ? 2 : 1;
    const auto two = counted(TEXT("GPU and CPU particles"), both, 2 * (gpuPlays ? kGpuPasses : kPasses));
    for (auto view = 0; view < 2 && none.Num() == 2 && two.Num() == 2; ++view)
        lit(two[view], none[view], both[view], FString::Printf(TEXT("GPU and CPU particles, view %d"), view));
    effects = 1;
    end();
    actor = cpuActor;
    effect = cpuEffect;
    end();
    counted(TEXT("the effects are gone"), both, 0);

    // Two effects whose metre has 100 and 500 units, each in turn from CPU and from GPU particles. Both stand nearer to the floor than the distance
    // below which their own lights get no brighter (20 and 100 units), so the distance of the other one would show, whichever card comes last.
    // The sum has the size of the picture here: so near to a light the brightness changes by a tenth per centimetre, and the smaller sum that is
    // automatic for this picture is 3 % off between its pixels.
    ULiberaQualityLibrary::SetFakeLightResolution(1);
    struct FPlaced
    {
        double Units;
        FVector Place;
    };
    const FPlaced small{100, at(0, -.9, -2)}, large{500, at(10, -.5, 2.5)};
    for (const auto largeOnGpu : {true, false})
    {
        const auto& onCpu = largeOnGpu ? small : large;
        const auto& onGpu = largeOnGpu ? large : small;
        lamps.Reset();
        const auto shine = [&](const FPlaced& placed)
        {
            for (auto index = 0; index < 5; ++index) lamps.Add({placed.Place + alongX.GetSafeNormal() * ((index - 3) * placed.Units), placed.Units});
        };
        if (!play(TEXT("lights-fake.lfxp"), onCpu.Units, onCpu.Place)) return false;
        shine(onCpu);
        cpuActor = actor;
        cpuEffect = effect;
        if (!play(TEXT("lights-gpu-fake.lfxp"), onGpu.Units, onGpu.Place)) return false;
        if (gpuPlays) shine(onGpu);
        const auto name = FString::Printf(TEXT("two units, %.0f on the GPU"), onGpu.Units);
        const auto seen = counted(name, MakeArrayView(&above, 1), gpuPlays ? kGpuPasses : kPasses);
        if (seen.Num() == 1 && none.Num() == 2) lit(seen[0], none[0], above, name);
        end();
        actor = cpuActor;
        effect = cpuEffect;
        end();
    }
    counted(TEXT("the effects with two units are gone"), both, 0);
    ULiberaQualityLibrary::SetFakeLightResolution(0);

    // lights.lfxp asks for engine lights, three at once: the particles with the lowest ids, at x = -3, -2 and -1. The matte floor shows its
    // colour times Core's falloff. lights-gpu.lfxp has the same from GPU particles, a few frames later.
    // The Forward renderer (5.9) draws no engine light without perspective, a point light of the scene neither: its base pass finds the
    // cell of the light grid by SvPosition.w, which is then 1 (BasePassPixelShader.usf). There the view from above has perspective.
    FLook shoneFrom[]{above, slant};
    if (LiberaTestRenderer::Wanted() == TEXT("forward")) shoneFrom[0].OrthoHalf = 0;
    floor->SetMaterial(0, Matte(grey));
    for (const auto* file : {TEXT("lights.lfxp"), TEXT("lights-gpu.lfxp")})
    {
        const auto title = FString(file).LeftChop(5);
        if (!play(file)) return false;
        show(false);
        const auto unlit = counted(title + TEXT(" dark"), shoneFrom, 0);
        show(true);
        run(6);
        const auto shone = counted(title, shoneFrom, 0);
        // The mobile forward renderer has no list of lights unless the project asks for it; then the log says so.
        const auto platform = world->Scene->GetShaderPlatform();
        const auto listed = LiberaTestRenderer::Wanted() != TEXT("mobile") || IsMobileDeferredShadingEnabled(platform) || MobileForwardEnableParticleLights(platform);
        const auto shines = listed && (gpuPlays || FCString::Strcmp(file, TEXT("lights-gpu.lfxp")) != 0);
        AddInfo(listed ? TEXT("The renderer takes a list of lights") : TEXT("The renderer takes no list of lights"));
        for (auto view = 0; view < 2 && unlit.Num() == 2 && shone.Num() == 2; ++view)
        {
            auto worst = 0., strongest = 0., most = 0., least = 10., stored = 0.;
            for (auto y = 8; y < Size; y += 16)
                for (auto x = 8; x < Size; x += 16)
                {
                    FVector start, direction;
                    shoneFrom[view].Ray(x, y, start, direction);
                    const auto down = FVector::DotProduct(direction, up);
                    if (down > -.05) continue;
                    const auto place = start + direction * (FVector::DotProduct(at(0, -1, 0) - start, up) / down);
                    if ((place - at(0, -1, 0)).Size() > 19 * Metre) continue;
                    auto expected = 0.;
                    for (auto index = 0; index < 3 && shines; ++index)
                    {
                        const auto way = (lights[index] - place) / Metre;
                        const auto d = way.Size();
                        if (d < 3) expected += 2 * grey.G * FMath::Square(1 - FMath::Pow(d / 3, 4)) / (d * d) * FVector::DotProduct(way, up) / d;
                    }
                    const auto arrives = shone[view][y * Size + x].G - unlit[view][y * Size + x].G;
                    strongest = FMath::Max(strongest, FMath::Max<double>(expected, arrives));
                    worst = FMath::Max(worst, FMath::Abs(arrives - expected) - .05 * expected);
                    if (expected < .1) continue;
                    most = FMath::Max(most, arrives / expected);
                    if (arrives / expected >= least) continue;
                    least = arrives / expected;
                    stored = FormatStep(static_cast<EPixelFormat>(sceneFormat.load()), shone[view][y * Size + x].G, 1) / expected;
                }
            AddInfo(FString::Printf(TEXT("%s, view %d: brightest %.3f, %.3f to %.3f of the formula where it is above 0.1, worst %.4f; at the lowest one step of the scene colour is %.3f of it"), *title, view, strongest, least, most, worst, stored));
            TestTrue(FString::Printf(TEXT("%s, view %d: the floor is as bright as the formula says"), *title, view), worst < .01);
            TestTrue(FString::Printf(TEXT("%s, view %d: bright enough to compare"), *title, view), !shines || strongest > .4);
        }
        end();
        const auto after = counted(title + TEXT(" gone"), shoneFrom, 0);
        for (auto view = 0; view < 2 && unlit.Num() == 2 && after.Num() == 2; ++view)
        {
            auto left = 0.;
            for (auto index = 0; index < after[view].Num(); index += 7) left = FMath::Max<double>(left, FMath::Abs(after[view][index].G - unlit[view][index].G));
            TestTrue(FString::Printf(TEXT("%s, view %d: no engine light is left"), *title, view), left < .005);
        }
    }
    for (auto& state : states) state.Destroy();
    return !HasAnyErrors();
}
#endif
